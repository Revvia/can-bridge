#include <unity.h>

#include <initializer_list>
#include <vector>

#include "bitrate_detector.h"
#include "button.h"
#include "command.h"
#include "status.h"
#include "transmit_gate.h"
#include "votol_bridge.h"

namespace {

constexpr uint64_t kSecond = 1000000;

Command command;

void expectCommand(CommandResult expected, std::vector<uint8_t> bytes) {
    // An exact copy on the heap lets the sanitizer find reads past the end.
    TEST_ASSERT_EQUAL(static_cast<int>(expected),
                      static_cast<int>(
                          parseCommand(bytes.data(), bytes.size(), command)));
}

void expectArm(CommandResult expected, CommandResult actual) {
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

// Only for these tests. The firmware's list is empty.
constexpr AllowedFrame kAllowed[] = {
    {0x123, false, 2, {0xff, 0x0f}, {0x10, 0x05}},
};

CanFrame allowedFrame() {
    CanFrame frame;
    frame.id = 0x123;
    frame.dlc = 2;
    frame.data[0] = 0x10;
    frame.data[1] = 0xa5;

    return frame;
}

}  // namespace

void setUp() { command = Command(); }
void tearDown() {}

void valid_commands() {
    expectCommand(CommandResult::Ok, {1});
    TEST_ASSERT_TRUE(command.kind == CommandKind::Version);
    expectCommand(CommandResult::Ok, {2, 0xe8, 0x03});
    TEST_ASSERT_EQUAL_UINT16(1000, command.bitrateKbit);
    expectCommand(CommandResult::Ok, {2, 0, 0});
    TEST_ASSERT_EQUAL_UINT16(0, command.bitrateKbit);
    expectCommand(CommandResult::Ok, {3, 1});
    TEST_ASSERT_TRUE(command.history);
    expectCommand(CommandResult::Ok, {3, 0});
    TEST_ASSERT_FALSE(command.history);
    expectCommand(CommandResult::Ok, {4});
    expectCommand(CommandResult::Ok, {5});
    TEST_ASSERT_TRUE(command.kind == CommandKind::Clear);
    expectCommand(CommandResult::Ok, {6, 1, 60});
    TEST_ASSERT_TRUE(command.transmit);
    TEST_ASSERT_EQUAL_UINT8(60, command.seconds);
    expectCommand(CommandResult::Ok, {6, 0, 0});
    TEST_ASSERT_FALSE(command.transmit);
}

void commands_need_their_exact_length() {
    expectCommand(CommandResult::BadLength, {});

    const std::vector<std::vector<uint8_t>> valid = {
        {1}, {2, 250, 0}, {3, 0}, {4}, {5}, {6, 0, 0}};

    for (const auto &bytes : valid) {
        expectCommand(CommandResult::Ok, bytes);

        for (size_t length = 1; length <= 512; length++) {
            if (length != bytes.size()) {
                std::vector<uint8_t> wrong = bytes;
                wrong.resize(length);
                expectCommand(CommandResult::BadLength, wrong);
            }
        }
    }
}

void bad_commands_change_nothing() {
    command.seconds = 42;
    expectCommand(CommandResult::UnknownCommand, {0});
    expectCommand(CommandResult::UnknownCommand, {7});
    expectCommand(CommandResult::UnknownCommand, {0x81});
    expectCommand(CommandResult::UnknownCommand, {0xff, 1, 2});
    expectCommand(CommandResult::BadValue, {2, 0xfb, 0x00});
    expectCommand(CommandResult::BadValue, {2, 0x00, 0xfa});
    expectCommand(CommandResult::BadValue, {3, 2});
    expectCommand(CommandResult::BadValue, {6, 1, 0});
    expectCommand(CommandResult::BadValue, {6, 1, 61});
    expectCommand(CommandResult::BadValue, {6, 0, 1});
    expectCommand(CommandResult::BadValue, {6, 2, 1});
    TEST_ASSERT_EQUAL_UINT8(42, command.seconds);
}

void empty_allowlist_never_opens_the_gate() {
    TransmitGate gate(nullptr, 0);
    gate.buttonPressed(1);
    expectArm(CommandResult::NothingAllowed, gate.arm(1, 2));
    TEST_ASSERT_FALSE(gate.armed(2));
    TEST_ASSERT_FALSE(gate.permits(allowedFrame(), 2));
    TEST_ASSERT_FALSE(gate.permits(CanFrame(), 2));
}

void gate_needs_a_recent_press_for_every_opening() {
    TransmitGate gate(kAllowed, 1);
    TEST_ASSERT_FALSE(gate.armed(0));
    expectArm(CommandResult::NeedsButton, gate.arm(1, 0));
    gate.buttonPressed(kSecond);
    const uint64_t end = kSecond + TransmitGate::kButtonValidUs;
    expectArm(CommandResult::NeedsButton, gate.arm(1, end));
    gate.buttonPressed(kSecond);
    expectArm(CommandResult::BadValue, gate.arm(0, end - 1));
    expectArm(CommandResult::BadValue, gate.arm(61, end - 1));
    expectArm(CommandResult::Ok, gate.arm(1, end - 1));
    expectArm(CommandResult::NeedsButton, gate.arm(1, end - 1));
}

void gate_closes_by_itself() {
    TransmitGate gate(kAllowed, 1);
    gate.buttonPressed(0);
    expectArm(CommandResult::Ok, gate.arm(2, 5));
    TEST_ASSERT_TRUE(gate.permits(allowedFrame(), 5 + 2 * kSecond - 1));
    TEST_ASSERT_FALSE(gate.permits(allowedFrame(), 5 + 2 * kSecond));
    TEST_ASSERT_FALSE(gate.armed(5 + 2 * kSecond));
    // A 32-bit number of milliseconds would start again here.
    TEST_ASSERT_FALSE(gate.armed(5 + 4294967296ULL * 1000));
}

void press_or_disarm_closes_the_gate() {
    TransmitGate gate(kAllowed, 1);
    gate.buttonPressed(0);
    expectArm(CommandResult::Ok, gate.arm(60, 1));
    gate.buttonPressed(2);
    TEST_ASSERT_FALSE(gate.armed(2));
    // That press closed it and must not count for opening it again.
    expectArm(CommandResult::NeedsButton, gate.arm(60, 3));
    gate.buttonPressed(4);
    gate.disarm();
    expectArm(CommandResult::NeedsButton, gate.arm(60, 5));
}

void only_allowed_frames_pass() {
    TransmitGate gate(kAllowed, 1);
    gate.buttonPressed(0);
    gate.arm(60, 1);
    TEST_ASSERT_TRUE(gate.permits(allowedFrame(), 2));

    CanFrame frame = allowedFrame();
    frame.data[1] = 0xa6;
    TEST_ASSERT_FALSE(gate.permits(frame, 2));
    frame = allowedFrame();
    frame.data[0] = 0x11;
    TEST_ASSERT_FALSE(gate.permits(frame, 2));
    frame = allowedFrame();
    frame.id = 0x124;
    TEST_ASSERT_FALSE(gate.permits(frame, 2));
    frame = allowedFrame();
    frame.extended = true;
    TEST_ASSERT_FALSE(gate.permits(frame, 2));
    frame = allowedFrame();
    frame.remote = true;
    TEST_ASSERT_FALSE(gate.permits(frame, 2));
    frame = allowedFrame();
    frame.dlc = 3;
    TEST_ASSERT_FALSE(gate.permits(frame, 2));
}

void bridge_recognizes_messages_but_maps_nothing() {
    // The LDGET request from Metacyclopedia
    uint8_t message[24] = {0xc9, 0x14, 0x02, 0x4c, 0x44, 0x47, 0x45, 0x54};
    message[22] = 0x81;
    message[23] = 0x0d;
    CanFrame frames[VotolBridge::kMaxFrames];
    size_t count = 9;
    TEST_ASSERT_TRUE(VotolBridge::toFrames(message, 24, frames, count) ==
                     VotolBridge::Result::NotMapped);
    TEST_ASSERT_EQUAL(0, count);
    TEST_ASSERT_TRUE(VotolBridge::toFrames(message, 23, frames, count) ==
                     VotolBridge::Result::BadMessage);
    message[5] ^= 1;
    TEST_ASSERT_TRUE(VotolBridge::toFrames(message, 24, frames, count) ==
                     VotolBridge::Result::BadMessage);
    VotolBridge bridge;
    uint8_t answer[24];
    TEST_ASSERT_TRUE(bridge.fromFrame(frames[0], answer) ==
                     VotolBridge::Result::NotMapped);
}

void detector_finds_the_rate() {
    using Action = BitrateDetector::Action;
    BitrateDetector detector;
    TEST_ASSERT_TRUE(detector.update(100, 0, 0) == Action::Wait);
    detector.start(1000, 10);
    TEST_ASSERT_EQUAL_UINT16(250, detector.bitrate());
    TEST_ASSERT_TRUE(detector.update(2, 0, 20) == Action::Wait);
    // Too many errors
    TEST_ASSERT_TRUE(detector.update(3, 3, 20) == Action::Wait);
    const uint64_t next = 10 + BitrateDetector::kListenUs;
    TEST_ASSERT_TRUE(detector.update(0, 9, next) == Action::TryNext);
    TEST_ASSERT_EQUAL_UINT16(500, detector.bitrate());
    TEST_ASSERT_TRUE(detector.update(3, 2, next + 1) == Action::Found);
    TEST_ASSERT_EQUAL_UINT16(500, detector.bitrate());
    TEST_ASSERT_FALSE(detector.active());
}

void detector_gives_up_and_goes_back() {
    using Action = BitrateDetector::Action;
    BitrateDetector detector;
    detector.start(125, 0);
    int seen[1001] = {};
    uint64_t now = 0;
    Action action;

    do {
        seen[detector.bitrate()] += 1;
        now += BitrateDetector::kListenUs;
        action = detector.update(0, 0, now);
    } while (action == Action::TryNext);

    TEST_ASSERT_TRUE(action == Action::GaveUp);
    TEST_ASSERT_EQUAL_UINT16(125, detector.bitrate());

    for (int rate : {125, 250, 500, 1000}) {
        TEST_ASSERT_EQUAL(BitrateDetector::kRounds, seen[rate]);
    }
}

void button_reports_a_press_once() {
    Button button;
    // Held during the start
    TEST_ASSERT_FALSE(button.update(true, 0));
    TEST_ASSERT_FALSE(button.update(true, kSecond));
    button.update(false, 2 * kSecond);
    TEST_ASSERT_FALSE(button.update(false, 3 * kSecond));
    // Bouncing
    TEST_ASSERT_FALSE(button.update(true, 4 * kSecond));
    TEST_ASSERT_FALSE(button.update(false, 4 * kSecond + 20000));
    TEST_ASSERT_FALSE(button.update(true, 4 * kSecond + 25000));
    TEST_ASSERT_FALSE(button.update(true, 4 * kSecond + 54999));
    TEST_ASSERT_TRUE(button.update(true, 4 * kSecond + 55000));
    TEST_ASSERT_FALSE(button.update(true, 5 * kSecond));
}

void status_has_the_documented_bytes() {
    Status status;
    status.streaming = true;
    status.detecting = true;
    status.silent = true;
    status.bus = BusState::Running;
    status.bitrateKbit = 250;
    status.txErrors = 1;
    status.rxErrors = 2;
    status.busOffCount = 3;
    status.received = 0x01020304;
    status.sent = 4;
    status.busErrors = 5;
    status.lostInDriver = 6;
    status.lostInStream = 7;
    status.uptimeUs = 0x0102030405060708ULL;
    uint8_t out[kStatusSize];
    encodeStatus(status, out);
    const uint8_t expected[] = {1, 0x19, 1, 0, 250, 0, 1, 2, 3, 0,
                                4, 3,    2, 1, 4,   0, 0, 0, 5, 0,
                                0, 0,    6, 0, 0,   0, 7, 0, 0, 0,
                                8, 7,    6, 5, 4,   3, 2, 1};
    TEST_ASSERT_EQUAL(sizeof(expected), kStatusSize);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, out, kStatusSize);
    status = Status();
    status.armed = true;
    status.mtuTooSmall = true;
    status.normalMode = true;
    encodeStatus(status, out);
    TEST_ASSERT_EQUAL_HEX8(0x06, out[1]);
    TEST_ASSERT_EQUAL_UINT8(1, out[3]);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(valid_commands);
    RUN_TEST(commands_need_their_exact_length);
    RUN_TEST(bad_commands_change_nothing);
    RUN_TEST(empty_allowlist_never_opens_the_gate);
    RUN_TEST(gate_needs_a_recent_press_for_every_opening);
    RUN_TEST(gate_closes_by_itself);
    RUN_TEST(press_or_disarm_closes_the_gate);
    RUN_TEST(only_allowed_frames_pass);
    RUN_TEST(bridge_recognizes_messages_but_maps_nothing);
    RUN_TEST(detector_finds_the_rate);
    RUN_TEST(detector_gives_up_and_goes_back);
    RUN_TEST(button_reports_a_press_once);
    RUN_TEST(status_has_the_documented_bytes);
    return UNITY_END();
}
