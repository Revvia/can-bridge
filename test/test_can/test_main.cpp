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

    // Frames with the IDs 1, 2, 3 and so on
    CommandResult sendAll(std::vector<uint8_t> pauses) {
        std::vector<FrameToSend> frames(pauses.size());

        for (size_t i = 0; i < frames.size(); i++) {
            frames[i].frame.id = i + 1;
            frames[i].pauseMs = pauses[i];
        }

        return can.sendAll(frames.data(), frames.size());
    }

    void expectSent(CommandResult result, int sent) {
        SendResult found;
        TEST_ASSERT_TRUE(can.takeSendResult(found));
        TEST_ASSERT_EQUAL(static_cast<int>(result), static_cast<int>(found.result));
        TEST_ASSERT_EQUAL(sent, found.sent);
        TEST_ASSERT_FALSE(can.takeSendResult(found));
    }

    void expectRefused(CommandResult expected) {
        const size_t sent = hardware.sent.size();
        TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(sendAll({0})));
        SendResult found;
        TEST_ASSERT_FALSE(can.takeSendResult(found));
        run(20000);
        TEST_ASSERT_EQUAL(sent, hardware.sent.size());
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

void sends_any_frame_when_that_is_allowed() {
    Fixture f;
    hardware.traffic = false;
    CanFrame frame;
    frame.id = 0x12345;
    frame.extended = true;
    frame.fromSlcan = true;
    TEST_ASSERT_FALSE(f.can.send(frame));
    f.can.allowSending(true);

    for (uint8_t i = 0; i < 60; i++) {
        frame.data[0] = i;
        frame.dlc = 1;
        TEST_ASSERT_TRUE(f.can.send(frame));
    }

    f.run(20000);
    TEST_ASSERT_TRUE(f.can.stats().normalMode);
    TEST_ASSERT_EQUAL(60, hardware.sent.size());
    TEST_ASSERT_EQUAL(60, f.can.stats().sent);

    for (uint8_t i = 0; i < 60; i++) {
        TEST_ASSERT_EQUAL_UINT8(i, hardware.sent[i].data[0]);
        const CanFrame &recorded = f.ring.at(f.ring.oldest() + i);
        TEST_ASSERT_EQUAL_UINT8(i, recorded.data[0]);
        TEST_ASSERT_TRUE(recorded.sent && recorded.fromSlcan);
    }

    f.can.allowSending(false);
    f.run(2000);
    f.drove = false;
    f.run(kSecond);
    TEST_ASSERT_FALSE(f.drove);
}

void sends_length_codes_above_8() {
    Fixture f;
    hardware.traffic = false;
    f.can.allowSending(true);

    for (const uint8_t dlc : {8, 9, 15, 1}) {
        CanFrame frame;
        frame.dlc = dlc;
        TEST_ASSERT_TRUE(f.can.send(frame));
    }

    f.run(20000);
    TEST_ASSERT_EQUAL(4, hardware.sent.size());
    TEST_ASSERT_EQUAL(9, hardware.sent[1].data_length_code);
    TEST_ASSERT_EQUAL(15, hardware.sent[2].data_length_code);
    TEST_ASSERT_EQUAL(1, hardware.sent[3].data_length_code);
}

// Frames that nobody confirms are only recorded once somebody does.
void records_only_what_was_sent() {
    Fixture f;
    hardware.traffic = false;
    hardware.confirms = false;
    f.can.allowSending(true);

    for (uint8_t i = 0; i < 3; i++) {
        CanFrame frame;
        frame.id = i;
        TEST_ASSERT_TRUE(f.can.send(frame));
    }

    f.run(kSecond);
    TEST_ASSERT_EQUAL(3, hardware.unconfirmed);
    TEST_ASSERT_EQUAL(0, f.can.stats().sent);
    hardware.unconfirmed = 1;
    f.run(10000);
    TEST_ASSERT_EQUAL(2, f.can.stats().sent);
    TEST_ASSERT_EQUAL_HEX32(1, f.ring.at(f.ring.oldest() + 1).id);
    // What was never sent isn't recorded when it closes.
    f.can.allowSending(false);
    f.run(50000);
    TEST_ASSERT_TRUE(f.can.stats().normalMode);
    f.run(100000);
    TEST_ASSERT_TRUE(f.can.stats().silent);
    TEST_ASSERT_EQUAL(2, f.can.stats().sent);
}

void any_frame_goes_on_after_a_bus_off() {
    Fixture f;
    hardware.traffic = false;
    f.can.allowSending(true);
    f.run(10000);
    hardware.confirms = false;

    // More than the driver takes
    for (int i = 0; i < 40; i++) {
        TEST_ASSERT_TRUE(f.can.send(CanFrame()));
    }

    f.run(10000);
    hardware.busOff = true;
    TEST_ASSERT_TRUE(f.can.send(CanFrame()));
    f.run(10000);
    TEST_ASSERT_EQUAL(1, f.can.stats().busOffCount);
    TEST_ASSERT_EQUAL(0, f.can.stats().sent);
    hardware.sent.clear();
    // It would go out after the pause.
    TEST_ASSERT_FALSE(f.can.send(CanFrame()));
    hardware.confirms = true;
    f.run(2 * kSecond);
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    TEST_ASSERT_TRUE(f.can.stats().normalMode);
    TEST_ASSERT_TRUE(f.can.send(CanFrame()));
    f.run(10000);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
}

// Slow ones take longer than the time for the last frames, but go on.
void sends_all_last_frames() {
    Fixture f;
    hardware.traffic = false;
    hardware.sendUs = 13000;
    f.can.allowSending(true);

    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_TRUE(f.can.send(CanFrame()));
    }

    f.run(10000);
    f.can.allowSending(false);
    TEST_ASSERT_FALSE(f.can.send(CanFrame()));
    f.run(1400000);
    TEST_ASSERT_EQUAL(100, hardware.sent.size());
    TEST_ASSERT_EQUAL(100, f.can.stats().sent);
    TEST_ASSERT_TRUE(f.can.stats().silent);
}

// It would go out seconds later.
void refuses_frames_while_it_searches_the_bit_rate() {
    Fixture f;
    hardware.traffic = false;
    f.can.detectBitrate();
    f.run(50000);
    f.can.allowSending(true);
    TEST_ASSERT_FALSE(f.can.send(CanFrame()));
    f.can.setBitrate(250);
    TEST_ASSERT_TRUE(f.can.send(CanFrame()));
}

void opens_at_every_bit_rate() {
    for (const int kbit : {10, 20, 50, 83, 100, 125, 250, 500, 1000}) {
        Fixture f;
        TEST_ASSERT_TRUE(f.can.setBitrate(kbit));
        f.run(50000);
        TEST_ASSERT_EQUAL(kbit, hardware.kbit);
        TEST_ASSERT_EQUAL(kbit, f.can.stats().bitrateKbit);
    }
}

// The frames before a new bit rate belong to the old one, and the ones after it don't.
void a_new_rate_drops_what_waits() {
    Fixture f;
    hardware.traffic = false;
    f.can.allowSending(true);
    CanFrame frame;
    frame.id = 1;
    TEST_ASSERT_TRUE(f.can.send(frame));
    TEST_ASSERT_TRUE(f.can.setBitrate(50));
    frame.id = 2;
    TEST_ASSERT_TRUE(f.can.send(frame));
    f.run(50000);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    TEST_ASSERT_EQUAL_HEX32(2, hardware.sent[0].identifier);
    TEST_ASSERT_EQUAL(50, hardware.kbit);
}

constexpr auto kOk = static_cast<int>(CommandResult::Ok);

void sends_several_frames_in_order() {
    Fixture f;
    f.expectRefused(CommandResult::NotAllowed);
    f.can.allowSending(true);
    // Right after it was allowed, when the bus isn't open yet
    TEST_ASSERT_EQUAL(kOk, static_cast<int>(f.sendAll(std::vector<uint8_t>(20, 0))));
    f.run(20000);
    TEST_ASSERT_EQUAL(20, hardware.sent.size());

    for (size_t i = 0; i < 20; i++) {
        TEST_ASSERT_EQUAL_HEX32(i + 1, hardware.sent[i].identifier);
    }

    // No others before somebody knows about these
    TEST_ASSERT_EQUAL(static_cast<int>(CommandResult::Busy), static_cast<int>(f.sendAll({0})));
    f.expectSent(CommandResult::Ok, 20);
    TEST_ASSERT_EQUAL(kOk, static_cast<int>(f.sendAll({0, 0})));
    f.run(5000);
    f.expectSent(CommandResult::Ok, 2);
    TEST_ASSERT_EQUAL(22, f.can.stats().sent);
}

std::vector<uint64_t> sentAtUs;

void waits_between_frames() {
    for (const uint64_t sendUs : {0, 3000}) {
        Fixture f;
        hardware.sendUs = sendUs;
        sentAtUs.clear();
        hardware.onSent = [](const twai_message_t &) { sentAtUs.push_back(hardware.nowUs); };
        f.can.allowSending(true);
        f.sendAll({0, 50, 0, 255, 255, 255, 3});
        // Longer than without pauses, and nobody is there anymore
        f.run(30000);
        f.can.allowSending(false);
        f.run(900000);
        TEST_ASSERT_EQUAL(7, sentAtUs.size());
        const uint64_t pauses[] = {0, 50, 0, 255, 255, 255, 3};

        for (size_t i = 1; i < 7; i++) {
            const uint64_t gap = sentAtUs[i] - sentAtUs[i - 1];
            TEST_ASSERT_GREATER_OR_EQUAL(pauses[i] * 1000, gap);
            TEST_ASSERT_LESS_THAN(pauses[i] * 1000 + sendUs + 3000, gap);
        }

        f.expectSent(CommandResult::Ok, 7);
        f.run(200000);
        TEST_ASSERT_TRUE(f.can.stats().silent);
    }
}

// Half of a message can be worse than none, so it doesn't end with the client.
void what_was_handed_over_goes_out() {
    Fixture f;
    hardware.sendUs = 2000;
    f.can.allowSending(true);
    f.sendAll(std::vector<uint8_t>(20, 1));
    f.run(10000);
    TEST_ASSERT_LESS_THAN(8, hardware.sent.size());
    f.can.allowSending(false);
    // It would be lost with another bit rate.
    TEST_ASSERT_FALSE(f.can.setBitrate(500));
    TEST_ASSERT_FALSE(f.can.detectBitrate());
    f.run(200000);
    TEST_ASSERT_EQUAL(20, hardware.sent.size());
    f.expectSent(CommandResult::Ok, 20);
    TEST_ASSERT_TRUE(f.can.stats().silent);
    TEST_ASSERT_TRUE(f.can.setBitrate(500));
}

void takes_all_of_them_or_none() {
    Fixture f;
    f.can.allowSending(true);
    f.run(10000);
    CanFrame other;
    other.fromSlcan = true;

    // 256 can wait.
    for (int i = 0; i < 250; i++) {
        TEST_ASSERT_TRUE(f.can.send(other));
    }

    TEST_ASSERT_EQUAL(static_cast<int>(CommandResult::Busy),
                      static_cast<int>(f.sendAll(std::vector<uint8_t>(7, 0))));
    TEST_ASSERT_EQUAL(static_cast<int>(CommandResult::Ok),
                      static_cast<int>(f.sendAll(std::vector<uint8_t>(6, 0))));
    f.run(50000);
    TEST_ASSERT_EQUAL(256, hardware.sent.size());
    f.expectSent(CommandResult::Ok, 6);
}

// Without a client, they have as much time as with one.
void a_stall_cuts_nothing_after_a_disconnect() {
    Fixture f;
    hardware.sendUs = 2000;
    f.can.allowSending(true);
    f.sendAll(std::vector<uint8_t>(17, 0));
    f.run(10000);
    f.can.allowSending(false);
    hardware.confirms = false;
    f.run(150000);
    TEST_ASSERT_LESS_THAN(17, hardware.sent.size());
    hardware.sendingSinceUs = hardware.nowUs;
    hardware.confirms = true;
    f.run(200000);
    TEST_ASSERT_EQUAL(17, hardware.sent.size());
    f.expectSent(CommandResult::Ok, 17);
    TEST_ASSERT_TRUE(f.can.stats().silent);

    // And when it goes on, that ends, too.
    f.can.allowSending(true);
    f.sendAll({0, 0});
    hardware.confirms = false;
    f.can.allowSending(false);
    f.run(250000);
    SendResult found;
    TEST_ASSERT_TRUE(f.can.takeSendResult(found));
    f.run(20000);
    TEST_ASSERT_TRUE(f.can.stats().silent);
}

void gives_up_when_nobody_confirms() {
    Fixture f;
    f.can.allowSending(true);
    f.sendAll({0, 0});
    f.run(5000);
    f.expectSent(CommandResult::Ok, 2);
    hardware.confirms = false;
    hardware.sent.clear();
    const int installs = hardware.installs;
    f.sendAll({0, 0, 100, 0});
    f.run(190000);
    SendResult found;
    TEST_ASSERT_FALSE(f.can.takeSendResult(found));
    f.run(20000);
    f.expectSent(CommandResult::NotSent, 0);
    // The hardware would repeat them forever otherwise.
    TEST_ASSERT_GREATER_THAN(installs, hardware.installs);
    hardware.confirms = true;
    f.run(kSecond);
    // The last two never got there.
    TEST_ASSERT_EQUAL(2, hardware.sent.size());
    TEST_ASSERT_TRUE(f.can.stats().normalMode);
    f.sendAll({0});
    f.run(5000);
    f.expectSent(CommandResult::Ok, 1);
}

// In the middle of them, in every way that a frame can get lost
void nothing_goes_out_after_a_lost_frame() {
    for (int way = 0; way < 4; way++) {
        Fixture f;
        f.can.allowSending(true);
        f.sendAll({0, 0, 50, 0, 50, 0});
        f.run(10000);
        TEST_ASSERT_EQUAL(2, hardware.sent.size());

        if (way == 0) {
            hardware.refusesNext = 1;
            f.run(45000);
        } else if (way == 1) {
            hardware.busOff = true;
        } else if (way == 2) {
            hardware.confirms = false;
            f.run(45000);
            TEST_ASSERT_EQUAL(4, hardware.sent.size());
            hardware.busOff = true;
        } else {
            hardware.confirms = false;
            f.run(260000);
            hardware.confirms = true;
        }

        f.run(20000);
        const bool isBusOff = way == 1 || way == 2;
        f.expectSent(isBusOff ? CommandResult::BusFailed : CommandResult::NotSent, 2);
        const size_t sent = hardware.sent.size();

        if (isBusOff) {
            f.expectRefused(CommandResult::BusFailed);
        }

        f.run(1500000);
        TEST_ASSERT_EQUAL(sent, hardware.sent.size());
        hardware.confirms = true;
        f.sendAll({0});
        f.run(10000);
        f.expectSent(CommandResult::Ok, 1);
    }
}

void sends_nothing_while_the_bit_rate_changes() {
    Fixture f;
    f.can.allowSending(true);
    f.run(10000);
    f.can.setBitrate(500);
    f.expectRefused(CommandResult::Busy);
    hardware.traffic = false;
    f.can.detectBitrate();
    f.run(50000);
    f.drove = false;
    f.expectRefused(CommandResult::Busy);
    TEST_ASSERT_FALSE(f.drove);
}

// Another program's frames can still be on their way.
void counts_only_its_own_frames() {
    Fixture f;
    hardware.sendUs = 2000;
    f.can.allowSending(true);
    CanFrame other;
    other.fromSlcan = true;

    for (int i = 0; i < 5; i++) {
        f.can.send(other);
    }

    f.sendAll({0, 0});
    f.run(8000);
    SendResult found;
    TEST_ASSERT_FALSE(f.can.takeSendResult(found));
    f.run(20000);
    f.expectSent(CommandResult::Ok, 2);
    TEST_ASSERT_EQUAL(7, hardware.sent.size());
}

void fails_when_the_bus_does_not_open() {
    Fixture f;
    f.run(10000);
    hardware.startFails = true;
    f.can.allowSending(true);
    f.sendAll({0, 0});
    f.run(250000);
    f.expectSent(CommandResult::NotSent, 0);
    hardware.startFails = false;
    f.run(2 * kSecond);
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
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
    TEST_ASSERT_EQUAL(stats.received, stats.leftOut);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(listens_silently_from_the_start);
    RUN_TEST(never_runs_when_the_chip_does_not_become_silent);
    RUN_TEST(says_that_a_change_is_still_to_come);
    RUN_TEST(nothing_a_client_does_ends_the_silence);
    RUN_TEST(sends_any_frame_when_that_is_allowed);
    RUN_TEST(sends_length_codes_above_8);
    RUN_TEST(records_only_what_was_sent);
    RUN_TEST(any_frame_goes_on_after_a_bus_off);
    RUN_TEST(sends_all_last_frames);
    RUN_TEST(refuses_frames_while_it_searches_the_bit_rate);
    RUN_TEST(opens_at_every_bit_rate);
    RUN_TEST(a_new_rate_drops_what_waits);
    RUN_TEST(sends_several_frames_in_order);
    RUN_TEST(waits_between_frames);
    RUN_TEST(what_was_handed_over_goes_out);
    RUN_TEST(takes_all_of_them_or_none);
    RUN_TEST(a_stall_cuts_nothing_after_a_disconnect);
    RUN_TEST(gives_up_when_nobody_confirms);
    RUN_TEST(nothing_goes_out_after_a_lost_frame);
    RUN_TEST(sends_nothing_while_the_bit_rate_changes);
    RUN_TEST(counts_only_its_own_frames);
    RUN_TEST(fails_when_the_bus_does_not_open);
    RUN_TEST(records_exactly_what_was_on_the_bus);
    RUN_TEST(counts_every_loss_once);
    RUN_TEST(filter_can_leave_out_what_is_listed);
    RUN_TEST(filter_chooses_what_is_kept_without_touching_the_bus);
    RUN_TEST(finding_the_rate_ignores_the_filter);
    return UNITY_END();
}
