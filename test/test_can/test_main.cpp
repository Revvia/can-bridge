// Runs the firmware's own CAN code against the imitated hardware in fake/.

#include <unity.h>

// PlatformIO doesn't build src/ for tests.
#include "../../src/can_bus.cpp"

namespace {

constexpr uint64_t kSecond = 1000000;

struct Fixture {
    CanFrame storage[64];
    FrameRing ring{storage, 64};
    CanBus can{ring};
    // Whether it ever could have sent something since the last look
    bool drove = false;

    Fixture() {
        hardware = FakeHardware();
        CanBus::parkTransmitPin();
        can.begin();
    }

    void run(uint64_t us) {
        const uint64_t end = hardware.nowUs + us;

        while (hardware.nowUs < end) {
            can.step();
            TEST_ASSERT_TRUE(hardware.controllerDrivesBus ||
                             (hardware.pinIsOutput && hardware.pinIsHigh()));
            TEST_ASSERT_FALSE(hardware.pulledLow);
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
    TEST_ASSERT_EQUAL(0, hardware.transmitQueue);
    TEST_ASSERT_EQUAL(0, TWAI.tec);
    TEST_ASSERT_EQUAL(128, TWAI.rec);
    TEST_ASSERT_TRUE(stats.silent);
    TEST_ASSERT_FALSE(stats.normalMode);
    TEST_ASSERT_TRUE(stats.state == BusState::Running);
    TEST_ASSERT_GREATER_THAN(900, stats.received);
    TEST_ASSERT_TRUE(stats.rateProven);
}

void never_runs_when_the_chip_does_not_become_silent() {
    for (bool FakeHardware::*problem :
         {&FakeHardware::ignoresListenOnly, &FakeHardware::ignoresErrorCount,
          &FakeHardware::startFails}) {
        Fixture f;
        f.run(100000);
        TEST_ASSERT_TRUE(f.can.stats().silent);
        hardware.*problem = true;
        const int installs = hardware.installs;
        f.can.setBitrate(250);
        f.run(3 * kSecond);
        TEST_ASSERT_TRUE(f.can.stats().state == BusState::Closed);
        TEST_ASSERT_FALSE(f.can.stats().silent);
        TEST_ASSERT_FALSE(hardware.installed);
        TEST_ASSERT_FALSE(f.drove);
        // It tries again, but only once per second.
        TEST_ASSERT_INT_WITHIN(1, installs + 3, hardware.installs);
    }
}

void says_that_a_change_is_still_to_come() {
    Fixture f;
    hardware.traffic = false;
    f.run(20000);
    TEST_ASSERT_FALSE(f.can.stats().changing);
    f.can.setBitrate(500);
    TEST_ASSERT_TRUE(f.can.stats().changing);
    f.can.step();
    TEST_ASSERT_FALSE(f.can.stats().changing);
    TEST_ASSERT_EQUAL(500, f.can.stats().bitrateKbit);
    f.can.detectBitrate();
    TEST_ASSERT_TRUE(f.can.stats().changing);
    f.can.step();
    TEST_ASSERT_FALSE(f.can.stats().changing);
    TEST_ASSERT_TRUE(f.can.stats().detecting);
    // Also when the CAN hardware doesn't start, or no status would come anymore.
    hardware.startFails = true;
    f.can.setBitrate(250);
    f.can.step();
    TEST_ASSERT_FALSE(f.can.stats().changing);
    // One that is refused changes nothing.
    while (f.can.setBitrate(250)) {
    }
    f.can.step();
    TEST_ASSERT_FALSE(f.can.stats().changing);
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
    // Every byte is marked as one that may differ, so that all of them can.
    constexpr AllowedFrame allowed[] = {
        {0x1ffffffe, true, 8, {}, {255, 255, 255, 255, 255, 255, 255, 255}}};
    TransmitGate gate(allowed, 1);
    CanFrame frame;
    frame.id = 0x1ffffffe;
    frame.extended = true;
    frame.dlc = 8;

    for (uint8_t i = 0; i < 8; i++) {
        frame.data[i] = 0xf0 + i;
    }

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
    const twai_message_t &message = hardware.sent[0];
    TEST_ASSERT_EQUAL_HEX32(0x1ffffffe, message.identifier);
    TEST_ASSERT_TRUE(message.extd);
    TEST_ASSERT_FALSE(message.rtr);
    // It must not repeat it by itself.
    TEST_ASSERT_TRUE(message.ss);
    TEST_ASSERT_EQUAL(8, message.data_length_code);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(frame.data, message.data, 8);
    const CanFrame &recorded = f.ring.at(f.ring.next() - 1);
    TEST_ASSERT_TRUE(recorded.sent);
    TEST_ASSERT_EQUAL_HEX32(0x1ffffffe, recorded.id);
    TEST_ASSERT_TRUE(recorded.extended);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(frame.data, recorded.data, 8);
    // Another one doesn't go out before the first one is done.
    f.can.send(frame, gate);
    f.can.send(frame, gate);
    f.can.step();
    TEST_ASSERT_EQUAL(2, hardware.sent.size());
    frame.dlc = 7;
    TEST_ASSERT_FALSE(f.can.send(frame, gate));
}

void records_exactly_what_was_on_the_bus() {
    Fixture f;
    hardware.traffic = false;
    f.run(20000);
    const uint32_t first = f.ring.next();
    const twai_message_t extended = {true, false, false, 0x12345678,
                                     8,    {1, 2, 3, 4, 5, 6, 7, 8}};
    // The hardware's buffer has old data, which isn't a part of these.
    const twai_message_t remote = {false, true, false, 0x7ff, 4, {9, 9, 9, 9}};
    const twai_message_t strange = {false, false, false, 1,
                                    15,    {8, 7, 6, 5, 4, 3, 2, 1}};
    const twai_message_t small = {false, false, false, 0, 1, {1, 2}};
    hardware.waiting = {extended, remote, strange, small};
    const uint64_t beforeUs = hardware.nowUs;
    f.run(1000);
    TEST_ASSERT_EQUAL(first + 4, f.ring.next());
    TEST_ASSERT_EQUAL(4, f.can.stats().received);

    const CanFrame *frame = &f.ring.at(first);
    TEST_ASSERT_EQUAL_HEX32(0x12345678, frame->id);
    TEST_ASSERT_TRUE(frame->extended);
    TEST_ASSERT_FALSE(frame->remote);
    TEST_ASSERT_FALSE(frame->sent);
    TEST_ASSERT_EQUAL(8, frame->dlc);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(extended.data, frame->data, 8);
    TEST_ASSERT_EQUAL_UINT64(beforeUs, frame->timeUs);
    frame = &f.ring.at(first + 1);
    const uint8_t nothing[8] = {};
    TEST_ASSERT_EQUAL_HEX32(0x7ff, frame->id);
    TEST_ASSERT_FALSE(frame->extended);
    TEST_ASSERT_TRUE(frame->remote);
    TEST_ASSERT_EQUAL(4, frame->dlc);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(nothing, frame->data, 8);
    frame = &f.ring.at(first + 2);
    TEST_ASSERT_EQUAL(15, frame->dlc);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(strange.data, frame->data, 8);
    frame = &f.ring.at(first + 3);
    TEST_ASSERT_EQUAL_HEX8(1, frame->data[0]);
    TEST_ASSERT_EQUAL_HEX8(0, frame->data[1]);
}

void counts_every_loss_once() {
    Fixture f;
    f.run(10000);
    hardware.missed = 2;
    f.run(10000);
    TEST_ASSERT_EQUAL(2, f.can.stats().lost);
    hardware.missed = 5;
    hardware.overrun = 1;
    f.run(10000);
    CanStats stats = f.can.stats();
    TEST_ASSERT_EQUAL(6, stats.lost);
    TEST_ASSERT_EQUAL(3, stats.txErrors);
    TEST_ASSERT_EQUAL(128, stats.rxErrors);
    // The driver begins again at 0. What was still in its queue is kept.
    hardware.missed = 6;
    hardware.waiting.push_back({false, false, false, 0x7fe, 0, {}});
    const uint32_t received = stats.received;
    f.can.setBitrate(500);
    f.can.step();
    stats = f.can.stats();
    TEST_ASSERT_EQUAL(7, stats.lost);
    TEST_ASSERT_EQUAL(received + 1, stats.received);
    TEST_ASSERT_EQUAL_HEX32(0x7fe, f.ring.at(f.ring.next() - 1).id);
    f.run(3000);
    stats = f.can.stats();
    const uint32_t errors = stats.busErrors;
    TEST_ASSERT_GREATER_THAN(1, errors);
    hardware.missed = 1;
    f.run(1000);
    stats = f.can.stats();
    TEST_ASSERT_EQUAL(8, stats.lost);
    TEST_ASSERT_EQUAL(errors + 1, stats.busErrors);
    f.can.clear();
    TEST_ASSERT_EQUAL(0, f.can.stats().lost);
    f.run(2000);
    TEST_ASSERT_EQUAL(0, f.can.stats().lost);
}

void filter_can_leave_out_what_is_listed() {
    Fixture f;
    IdFilter filter(true);
    filter.add({0x100, 0x103, false});
    filter.add({0x108, 0x108, false});
    f.can.setFilter(filter);
    f.run(16000);
    CanStats stats = f.can.stats();
    TEST_ASSERT_TRUE(stats.filterMode == FilterMode::AllExceptListed);
    TEST_ASSERT_EQUAL(2, stats.filterSize);
    TEST_ASSERT_EQUAL(stats.received, stats.leftOut + f.ring.next());
    TEST_ASSERT_EQUAL(5, stats.leftOut);

    for (uint32_t i = 0; i != f.ring.next(); i++) {
        TEST_ASSERT_TRUE(f.ring.at(i).filterMode == FilterMode::AllExceptListed);
        TEST_ASSERT_TRUE(filter.records(f.ring.at(i)));
    }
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
    TEST_ASSERT_TRUE(stats.filterMode == FilterMode::OnlyListed);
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
    RUN_TEST(says_that_a_change_is_still_to_come);
    RUN_TEST(nothing_a_client_does_ends_the_silence);
    RUN_TEST(opens_for_sending_only_with_a_proven_rate);
    RUN_TEST(changing_the_rate_ends_sending);
    RUN_TEST(a_search_never_sends);
    RUN_TEST(sending_ends_by_itself_and_at_once);
    RUN_TEST(bus_off_ends_sending);
    RUN_TEST(sends_only_through_the_gate_and_only_while_open);
    RUN_TEST(records_exactly_what_was_on_the_bus);
    RUN_TEST(counts_every_loss_once);
    RUN_TEST(filter_can_leave_out_what_is_listed);
    RUN_TEST(filter_chooses_what_is_kept_without_touching_the_bus);
    RUN_TEST(finding_the_rate_ignores_the_filter);
    return UNITY_END();
}
