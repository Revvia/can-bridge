// Runs the firmware's own CAN code against the imitated hardware in fake/.

#include <unity.h>

// PlatformIO doesn't build src/ for tests.
#include "../../src/can_bus.cpp"
#include "../recorded.h"

namespace {

constexpr uint64_t kSecond = 1000000;

using Kind = CommandKind;

void answer(const uint8_t (&data)[8]) {
    twai_message_t message = {false, false, false, 0x3fe, 8, {}};
    memcpy(message.data, data, 8);
    hardware.waiting.push_back(message);
}

// The controller of a Metacycle, as far as it was recorded
void controllerHears(const twai_message_t &message) {
    static int blockFrames = 0;

    if (blockFrames > 0) {
        blockFrames -= 1;

        if (blockFrames == 0) {
            answer(kRecordedWriteAnswer);
        }

        return;
    }

    switch (message.data[0]) {
        case 0x07:
            blockFrames = 16;
            return;
        case 0x0a:
            for (const auto &frame : kRecordedRead) {
                answer(frame);
            }

            return;
        case 0x00:
            for (const auto &frame : kRecordedLiveAnswer) {
                answer(frame);
            }

            return;
        case 0x02:
            answer(kRecordedRestartAnswer);
    }
}

ControllerRequest requestFor(Kind kind) {
    ControllerRequest request;
    request.kind = kind;
    request.client = 1;
    memcpy(request.settings, kRecordedRead[0] + kBlockStart, kSettingsSize);

    return request;
}

struct Fixture {
    CanFrame storage[64];
    FrameRing ring{storage, 64};
    CanBus can{ring};
    // Whether it ever could have sent something since the last look
    bool drove = false;

    Fixture() {
        hardware = FakeHardware();
        hardware.onSent = controllerHears;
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

    void allow(uint64_t writingUs = 60 * kSecond) {
        can.allow(true, hardware.nowUs + writingUs);
    }

    ControllerAnswer expect(CommandResult result) {
        ControllerAnswer found;
        TEST_ASSERT_TRUE(can.takeAnswer(found));
        TEST_ASSERT_EQUAL(static_cast<int>(result),
                          static_cast<int>(found.result));

        return found;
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
    f.allow();
    f.run(1500000);
    TEST_ASSERT_TRUE(f.can.stats().detecting);
    TEST_ASSERT_FALSE(f.drove);
}

void sends_any_frame_when_that_is_allowed() {
    Fixture f;
    hardware.traffic = false;
    hardware.onSent = nullptr;
    CanFrame frame;
    frame.id = 0x12345;
    frame.extended = true;
    frame.fromSlcan = true;
    TEST_ASSERT_FALSE(f.can.send(frame));
    f.can.allowAnyFrame(true);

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

    // The controller's rules still hold after it.
    f.can.allowAnyFrame(false);
    f.drove = false;
    f.allow();
    f.run(2000);
    f.drove = false;
    f.run(kSecond);
    TEST_ASSERT_FALSE(f.drove);
}

// Frames that nobody confirms are only recorded once somebody does.
void records_only_what_was_sent() {
    Fixture f;
    hardware.traffic = false;
    hardware.confirms = false;
    f.can.allowAnyFrame(true);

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
    f.can.allowAnyFrame(false);
    f.run(50000);
    TEST_ASSERT_TRUE(f.can.stats().normalMode);
    f.run(100000);
    TEST_ASSERT_TRUE(f.can.stats().silent);
    TEST_ASSERT_EQUAL(2, f.can.stats().sent);
}

void any_frame_goes_on_after_a_bus_off() {
    Fixture f;
    hardware.traffic = false;
    f.can.allowAnyFrame(true);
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
    f.can.allowAnyFrame(true);

    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_TRUE(f.can.send(CanFrame()));
    }

    f.run(10000);
    f.can.allowAnyFrame(false);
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
    f.can.allowAnyFrame(true);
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
    f.can.allowAnyFrame(true);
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

void sending_ends_at_once() {
    Fixture f;
    f.run(kSecond);
    f.allow();
    f.run(100000);
    TEST_ASSERT_TRUE(hardware.controllerDrivesBus);
    f.can.allow(false, 0);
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
    // The permission must end, even when somebody clears the numbers at the same time.
    f.can.clear();
    TEST_ASSERT_EQUAL(0, f.can.stats().busOffCount);
    TEST_ASSERT_EQUAL(1, f.can.stats().busOffTotal);
    f.drove = false;
    f.run(5 * kSecond);
    TEST_ASSERT_FALSE(f.drove);
    TEST_ASSERT_TRUE(f.can.stats().silent);
}

void does_not_send_while_the_bus_is_not_open_for_it() {
    Fixture f;
    f.run(kSecond);
    TEST_ASSERT_TRUE(f.can.ask(requestFor(Kind::ReadSettings)));
    // One at a time
    TEST_ASSERT_FALSE(f.can.ask(requestFor(Kind::ReadSettings)));
    f.run(ControllerTalk::kOpenUs + 10000);
    TEST_ASSERT_FALSE(f.drove);
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    f.expect(CommandResult::NotSent);
    TEST_ASSERT_TRUE(f.can.ask(requestFor(Kind::ReadSettings)));
}

void talks_to_a_controller() {
    Fixture f;
    f.run(kSecond);
    // Recorded although the filter doesn't want it
    IdFilter filter(false);
    filter.add({1, 1, false});
    f.can.setFilter(filter);
    f.allow();
    // Right after it was allowed, when the bus isn't open yet
    f.can.ask(requestFor(Kind::ReadSettings));
    f.run(100000);
    ControllerAnswer answer = f.expect(CommandResult::Ok);
    TEST_ASSERT_EQUAL(kSettingsSize, answer.size);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kRecordedRead[0] + kBlockStart, answer.data,
                                 kSettingsSize);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    TEST_ASSERT_EQUAL(1, f.can.stats().sent);
    TEST_ASSERT_EQUAL(0, f.can.stats().sentChanges);
    const twai_message_t &message = hardware.sent[0];
    TEST_ASSERT_EQUAL_HEX32(0x3ff, message.identifier);
    TEST_ASSERT_FALSE(message.extd);
    TEST_ASSERT_FALSE(message.rtr);
    TEST_ASSERT_EQUAL(8, message.data_length_code);
    const CanFrame &recorded = f.ring.at(f.ring.next() - 1);
    TEST_ASSERT_TRUE(recorded.sent);
    TEST_ASSERT_EQUAL_HEX32(0x3ff, recorded.id);
    TEST_ASSERT_EQUAL(8, recorded.dlc);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(message.data, recorded.data, 8);

    f.can.ask(requestFor(Kind::ReadLive));
    f.run(100000);
    TEST_ASSERT_EQUAL(kLiveSize, f.expect(CommandResult::Ok).size);
    TEST_ASSERT_EQUAL(0, f.can.stats().sentChanges);

    f.can.ask(requestFor(Kind::WriteSettings));
    f.run(200000);
    f.expect(CommandResult::Ok);
    TEST_ASSERT_EQUAL(17, f.can.stats().sentChanges);
    TEST_ASSERT_EQUAL(1 + 2 + 17, hardware.sent.size());

    for (const twai_message_t &sent : hardware.sent) {
        TEST_ASSERT_EQUAL_HEX32(0x3ff, sent.identifier);
    }

    f.run(ControllerTalk::kStoringUs);
    f.can.ask(requestFor(Kind::Restart));
    f.run(100000);
    f.expect(CommandResult::Ok);
    TEST_ASSERT_EQUAL(18, f.can.stats().sentChanges);
    f.can.clear();
    TEST_ASSERT_EQUAL(0, f.can.stats().sentChanges);
}

void a_frame_that_nobody_confirms_does_not_stay_on_the_bus() {
    Fixture f;
    f.run(kSecond);
    f.allow();
    f.run(100000);
    hardware.confirms = false;
    const int installs = hardware.installs;
    f.can.ask(requestFor(Kind::ReadLive));
    f.run(1000);
    f.expect(CommandResult::ReadFirst);
    f.can.ask(requestFor(Kind::ReadSettings));
    f.run(ControllerTalk::kFrameUs - 10000);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    f.run(40000);
    f.expect(CommandResult::NotAnswered);
    // The hardware would repeat it forever otherwise.
    TEST_ASSERT_GREATER_THAN(installs, hardware.installs);
    TEST_ASSERT_EQUAL(0, f.can.stats().sent);
    // It can try again after proving the bit rate again.
    hardware.confirms = true;
    f.can.ask(requestFor(Kind::ReadSettings));
    f.run(200000);
    f.expect(CommandResult::Ok);
}

void losing_the_permission_ends_a_request() {
    Fixture f;
    f.run(kSecond);
    f.allow();
    f.can.ask(requestFor(Kind::ReadSettings));
    f.run(200000);
    f.expect(CommandResult::Ok);
    hardware.onSent = nullptr;
    f.can.ask(requestFor(Kind::WriteSettings));

    while (hardware.sent.size() < 6) {
        f.run(1000);
    }

    f.can.allow(false, 0);
    f.run(3000);
    TEST_ASSERT_FALSE(hardware.controllerDrivesBus);
    f.expect(CommandResult::NotSent);
    f.run(kSecond);
    TEST_ASSERT_LESS_THAN(8, hardware.sent.size());
}

// A write waits after one that was refused.
struct WaitingWrite : Fixture {
    WaitingWrite() {
        run(kSecond);
        allow();
        can.ask(requestFor(Kind::ReadSettings));
        run(200000);
        expect(CommandResult::Ok);
        hardware.onSent = [](const twai_message_t &) {
            if (hardware.sent.size() == 18) {
                answer({0xaa});
            }
        };
        can.ask(requestFor(Kind::WriteSettings));
        run(100000);
        expect(CommandResult::Refused);
        can.ask(requestFor(Kind::WriteSettings));
        run(1000);
        TEST_ASSERT_EQUAL(18, hardware.sent.size());
    }
};

void a_waiting_write_ends_with_its_permission() {
    {
        WaitingWrite f;
        // Both before the task notices anything
        f.can.allow(false, 0);
        f.allow();
        f.run(1000);
        f.expect(CommandResult::NotSent);
        f.run(3 * kSecond);
        TEST_ASSERT_EQUAL(18, hardware.sent.size());
    }
    {
        WaitingWrite f;
        f.allow(100000);
        f.run(3 * kSecond);
        f.expect(CommandResult::NotSent);
        TEST_ASSERT_EQUAL(18, hardware.sent.size());
    }
    {
        // Otherwise it goes on.
        WaitingWrite f;
        f.run(3 * kSecond);
        TEST_ASSERT_EQUAL(18 + 17, hardware.sent.size());
    }
}

void a_write_that_began_goes_on() {
    WaitingWrite f;

    while (hardware.sent.size() < 20) {
        f.run(1000);
    }

    f.allow(0);
    f.run(100000);
    TEST_ASSERT_EQUAL(18 + 17, hardware.sent.size());
}

void reading_needs_no_permission_to_write() {
    Fixture f;
    f.run(kSecond);
    f.can.allow(true, 0);
    f.can.ask(requestFor(Kind::ReadSettings));
    f.run(200000);
    f.expect(CommandResult::Ok);
    f.can.ask(requestFor(Kind::ReadLive));
    f.run(100000);
    f.expect(CommandResult::Ok);
    f.can.ask(requestFor(Kind::WriteSettings));
    f.run(100000);
    f.expect(CommandResult::NotSent);
    TEST_ASSERT_EQUAL(0, f.can.stats().sentChanges);
}

void only_opens_at_the_rate_of_the_controller() {
    Fixture f;
    hardware.busKbit = 500;
    f.can.setBitrate(500);
    f.run(kSecond);
    TEST_ASSERT_TRUE(f.can.stats().rateProven);
    f.allow();
    f.run(kSecond);
    TEST_ASSERT_FALSE(f.drove);
}

void an_answer_just_before_closing_counts() {
    Fixture f;
    f.run(kSecond);
    f.allow();
    hardware.onSent = nullptr;
    hardware.confirms = false;
    f.can.ask(requestFor(Kind::ReadSettings));

    while (hardware.sent.empty()) {
        f.can.step();
    }

    // It is in the driver, and the task didn't look yet.
    hardware.alerts |= TWAI_ALERT_TX_SUCCESS;
    controllerHears(hardware.sent[0]);
    f.can.allow(false, 0);
    f.run(20000);
    f.expect(CommandResult::Ok);
    TEST_ASSERT_EQUAL(1, f.can.stats().sent);
}

void a_frame_that_the_driver_refuses_is_reported() {
    Fixture f;
    f.run(kSecond);
    f.allow();
    f.run(100000);
    hardware.refusesFrames = true;
    f.can.ask(requestFor(Kind::ReadSettings));
    f.run(3000);
    f.expect(CommandResult::NotSent);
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
    RUN_TEST(sends_any_frame_when_that_is_allowed);
    RUN_TEST(records_only_what_was_sent);
    RUN_TEST(any_frame_goes_on_after_a_bus_off);
    RUN_TEST(sends_all_last_frames);
    RUN_TEST(refuses_frames_while_it_searches_the_bit_rate);
    RUN_TEST(opens_at_every_bit_rate);
    RUN_TEST(a_new_rate_drops_what_waits);
    RUN_TEST(sending_ends_at_once);
    RUN_TEST(bus_off_ends_sending);
    RUN_TEST(does_not_send_while_the_bus_is_not_open_for_it);
    RUN_TEST(talks_to_a_controller);
    RUN_TEST(a_frame_that_nobody_confirms_does_not_stay_on_the_bus);
    RUN_TEST(losing_the_permission_ends_a_request);
    RUN_TEST(a_waiting_write_ends_with_its_permission);
    RUN_TEST(a_write_that_began_goes_on);
    RUN_TEST(reading_needs_no_permission_to_write);
    RUN_TEST(only_opens_at_the_rate_of_the_controller);
    RUN_TEST(an_answer_just_before_closing_counts);
    RUN_TEST(a_frame_that_the_driver_refuses_is_reported);
    RUN_TEST(records_exactly_what_was_on_the_bus);
    RUN_TEST(counts_every_loss_once);
    RUN_TEST(filter_can_leave_out_what_is_listed);
    RUN_TEST(filter_chooses_what_is_kept_without_touching_the_bus);
    RUN_TEST(finding_the_rate_ignores_the_filter);
    return UNITY_END();
}
