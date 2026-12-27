// Runs the firmware's own CAN code against the imitated hardware in fake/.

#include <unity.h>

// PlatformIO doesn't build src/ for tests.
#include "../../src/can_bus.cpp"

namespace {

constexpr uint64_t kSecond = 1000000;
constexpr AllowedFrame kAllowed[] = {{0x3ff, false, 0, {}, {}}};

struct Fixture {
    CanFrame storage[64];
    FrameRing ring{storage, 64};
    CanBus can{ring};
    // Whether it ever could have sent something since the last look
    bool drove = false;

    Fixture() {
        hardware = FakeHardware();
        can.begin();
    }

    void run(uint64_t us) {
        const uint64_t end = hardware.nowUs + us;

        while (hardware.nowUs < end) {
            can.step();
            drove = drove || hardware.controllerDrivesBus ||
                    (hardware.installed &&
                     hardware.mode != TWAI_MODE_LISTEN_ONLY);
        }
    }

    void allow(uint64_t us = 60 * kSecond) {
        can.allowSendingUntil(hardware.nowUs + us);
    }
};

}  // namespace

void setUp() {}
void tearDown() {}

void listens_silently_from_the_start() {
    Fixture f;
    f.run(kSecond);
    const CanStats stats = f.can.stats();
    TEST_ASSERT_FALSE(f.drove);
    TEST_ASSERT_EQUAL(GPIO_NUM_8, hardware.outputPin);
    TEST_ASSERT_TRUE(stats.silent);
    TEST_ASSERT_FALSE(stats.normalMode);
    TEST_ASSERT_TRUE(stats.state == BusState::Running);
    TEST_ASSERT_GREATER_THAN(900, stats.received);
    TEST_ASSERT_TRUE(stats.rateProven);
}

void never_runs_when_the_chip_does_not_become_silent() {
    Fixture f;
    hardware.ignoresListenOnly = true;
    f.run(3 * kSecond);
    TEST_ASSERT_TRUE(f.can.stats().state == BusState::Closed);
    TEST_ASSERT_FALSE(hardware.installed);
    TEST_ASSERT_FALSE(hardware.controllerDrivesBus);
}

void nothing_a_client_does_ends_the_silence() {
    Fixture f;

    for (const uint16_t rate : {125, 500, 1000, 250}) {
        f.can.setBitrate(rate);
        f.run(100000);
        TEST_ASSERT_EQUAL(rate, hardware.kbit);
    }

    f.can.detectBitrate();
    IdFilter filter(false);
    filter.add({1, 2, false});
    f.can.setFilter(filter);
    f.can.clear();
    f.run(5 * kSecond);
    TEST_ASSERT_FALSE(f.drove);
}

void opens_for_sending_only_with_a_proven_rate() {
    Fixture f;
    // Wrong rate: only errors
    hardware.busKbit = 500;
    f.allow();
    f.run(2 * kSecond);
    TEST_ASSERT_FALSE(f.drove);
    // Quiet bus
    hardware.busKbit = 250;
    hardware.traffic = false;
    f.run(2 * kSecond);
    TEST_ASSERT_FALSE(f.drove);
    hardware.traffic = true;
    f.run(kSecond);
    TEST_ASSERT_TRUE(hardware.controllerDrivesBus);
    TEST_ASSERT_TRUE(f.can.stats().normalMode);
    TEST_ASSERT_FALSE(f.can.stats().silent);
}

void changing_the_rate_ends_sending() {
    for (const bool detect : {false, true}) {
        Fixture f;
        f.run(kSecond);
        f.allow();
        f.run(100000);
        TEST_ASSERT_TRUE(hardware.controllerDrivesBus);
        TEST_ASSERT_TRUE(detect ? f.can.detectBitrate()
                                : f.can.setBitrate(250));
        f.run(1000);
        f.drove = false;
        // Also when this rate is proven again
        f.run(5 * kSecond);
        TEST_ASSERT_TRUE(f.can.stats().rateProven);
        TEST_ASSERT_FALSE(f.drove);
    }
}

void a_search_never_sends() {
    Fixture f;
    hardware.busKbit = 1000;
    f.can.detectBitrate();
    f.run(20000);
    TEST_ASSERT_TRUE(f.can.stats().detecting);
    // It is found within this time, but the first rates are wrong.
    f.allow(1500000);
    f.run(1500000);
    TEST_ASSERT_TRUE(f.can.stats().detecting);
    TEST_ASSERT_FALSE(f.drove);
}

void sending_ends_by_itself_and_at_once() {
    Fixture f;
    f.run(kSecond);
    f.allow(500000);
    f.run(499000);
    TEST_ASSERT_TRUE(hardware.controllerDrivesBus);
    f.run(3000);
    TEST_ASSERT_FALSE(hardware.controllerDrivesBus);
    f.run(kSecond);
    f.allow();
    f.run(100000);
    TEST_ASSERT_TRUE(hardware.controllerDrivesBus);
    f.can.allowSendingUntil(0);
    f.run(2000);
    TEST_ASSERT_FALSE(hardware.controllerDrivesBus);
}

void bus_off_ends_sending() {
    Fixture f;
    f.run(kSecond);
    f.allow();
    f.run(100000);
    hardware.busOff = true;
    f.run(1000);
    TEST_ASSERT_EQUAL(1, f.can.stats().busOffCount);
    f.drove = false;
    f.run(5 * kSecond);
    TEST_ASSERT_FALSE(f.drove);
    TEST_ASSERT_TRUE(f.can.stats().silent);
}

void sends_only_through_the_gate_and_only_while_open() {
    Fixture f;
    TransmitGate gate(kAllowed, 1);
    CanFrame frame;
    frame.id = 0x3ff;
    f.run(kSecond);
    TEST_ASSERT_FALSE(f.can.send(frame, gate));
    gate.setClient(1);
    gate.buttonPressed(hardware.nowUs);
    gate.arm(1, 60, true, hardware.nowUs);
    // The bus isn't open for sending.
    TEST_ASSERT_TRUE(f.can.send(frame, gate));
    f.run(100000);
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    f.can.allowSendingUntil(gate.openUntilUs());
    f.run(100000);
    // Recorded although the filter doesn't want it
    IdFilter filter(false);
    filter.add({1, 1, false});
    f.can.setFilter(filter);
    TEST_ASSERT_TRUE(f.can.send(frame, gate));
    f.run(5000);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    TEST_ASSERT_EQUAL(1, f.can.stats().sent);
    TEST_ASSERT_TRUE(f.ring.at(f.ring.next() - 1).sent);
    frame.dlc = 1;
    TEST_ASSERT_FALSE(f.can.send(frame, gate));
}

void filter_chooses_what_is_kept_without_touching_the_bus() {
    Fixture f;
    f.run(16000);
    const int installs = hardware.installs;
    const uint32_t before = f.ring.next();
    TEST_ASSERT_TRUE(f.ring.at(before - 1).filterMode == FilterMode::Everything);
    const uint32_t received = f.can.stats().received;
    IdFilter filter(false);
    filter.add({0x104, 0x107, false});
    f.can.setFilter(filter);
    f.run(32000);
    CanStats stats = f.can.stats();
    TEST_ASSERT_EQUAL(installs, hardware.installs);
    TEST_ASSERT_EQUAL(1, stats.filterSize);
    TEST_ASSERT_EQUAL(received + 32, stats.received);
    TEST_ASSERT_EQUAL(24, stats.leftOut);
    TEST_ASSERT_EQUAL(0, stats.lost);
    TEST_ASSERT_EQUAL(before + 8, f.ring.next());

    for (uint32_t i = before; i != f.ring.next(); i++) {
        TEST_ASSERT_TRUE(f.ring.at(i).filterMode == FilterMode::OnlyListed);
        TEST_ASSERT_TRUE(filter.records(f.ring.at(i)));
    }

    // Everything again
    f.can.setFilter(IdFilter());
    f.run(16000);
    stats = f.can.stats();
    TEST_ASSERT_EQUAL(24, stats.leftOut);
    TEST_ASSERT_EQUAL(0, stats.filterSize);
    TEST_ASSERT_EQUAL(before + 24, f.ring.next());
    TEST_ASSERT_TRUE(f.ring.at(f.ring.next() - 1).filterMode ==
                     FilterMode::Everything);
    f.can.clear();
    TEST_ASSERT_EQUAL(0, f.can.stats().leftOut);
}

void finding_the_rate_ignores_the_filter() {
    Fixture f;
    hardware.busKbit = 500;
    IdFilter filter(false);
    filter.add({1, 1, false});
    f.can.setFilter(filter);
    f.can.detectBitrate();
    f.run(5 * kSecond);
    const CanStats stats = f.can.stats();
    TEST_ASSERT_FALSE(stats.detecting);
    TEST_ASSERT_EQUAL(500, stats.bitrateKbit);
    TEST_ASSERT_TRUE(stats.rateProven);
    TEST_ASSERT_EQUAL(stats.received, stats.leftOut);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(listens_silently_from_the_start);
    RUN_TEST(never_runs_when_the_chip_does_not_become_silent);
    RUN_TEST(nothing_a_client_does_ends_the_silence);
    RUN_TEST(opens_for_sending_only_with_a_proven_rate);
    RUN_TEST(changing_the_rate_ends_sending);
    RUN_TEST(a_search_never_sends);
    RUN_TEST(sending_ends_by_itself_and_at_once);
    RUN_TEST(bus_off_ends_sending);
    RUN_TEST(sends_only_through_the_gate_and_only_while_open);
    RUN_TEST(filter_chooses_what_is_kept_without_touching_the_bus);
    RUN_TEST(finding_the_rate_ignores_the_filter);
    return UNITY_END();
}
