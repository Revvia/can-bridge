#include <unity.h>

#include <initializer_list>
#include <vector>

#include "bitrate_detector.h"
#include "button.h"
#include "command.h"
#include "id_filter.h"
#include "loss_report.h"
#include "pairing.h"
#include "rate_proof.h"
#include "status.h"
#include "transmit_gate.h"
#include "version.h"

namespace {

constexpr uint64_t kSecond = 1000000;

Command command;

void expectCommand(CommandResult expected, std::vector<uint8_t> bytes) {
    // An exact copy on the heap lets the sanitizer find reads past the end.
    TEST_ASSERT_EQUAL(static_cast<int>(expected),
                      static_cast<int>(
                          parseCommand(bytes.data(), bytes.size(), command)));
}

std::vector<uint8_t> writeCommand() {
    std::vector<uint8_t> bytes = {0x12};

    for (size_t i = 0; i < kSettingsSize; i++) {
        bytes.push_back(static_cast<uint8_t>(i * 3 + 1));
    }

    const uint16_t crc = crc16(bytes.data() + 1, kSettingsSize);
    bytes.push_back(static_cast<uint8_t>(crc));
    bytes.push_back(static_cast<uint8_t>(crc >> 8));

    return bytes;
}

void expectAllowed(CommandResult expected, CommandResult actual) {
    TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(actual));
}

constexpr uint32_t kClient = 7;

const Pairing::Peer kPeer = {1, {1, 2, 3, 4, 5, 6}};

void expectPress(Button::Press expected, Button &button, bool down,
                 uint64_t nowUs) {
    TEST_ASSERT_EQUAL(static_cast<int>(expected),
                      static_cast<int>(button.update(down, nowUs)));
}

void expectAnswer(std::vector<uint8_t> expected, uint8_t firstByte,
                  CommandResult result, const Version &version) {
    uint8_t out[kVersionAnswerSize];
    ByteWriter writer(out);
    encodeAnswer(firstByte, result, version, writer);
    TEST_ASSERT_EQUAL(expected.size(), writer.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected.data(), out, writer.size());
}

CanFrame frameWithId(uint32_t id, bool extended) {
    CanFrame frame;
    frame.id = id;
    frame.extended = extended;

    return frame;
}

TransmitGate gateWithClient() {
    TransmitGate gate;
    gate.setClient(kClient);

    return gate;
}

}  // namespace

void setUp() { command = Command(); }
void tearDown() {}

void valid_commands() {
    expectCommand(CommandResult::Ok, {1});
    TEST_ASSERT_TRUE(command.kind == CommandKind::Version);

    for (int rate : {125, 250, 500, 1000}) {
        expectCommand(CommandResult::Ok, {2, static_cast<uint8_t>(rate & 0xff),
                                          static_cast<uint8_t>(rate >> 8)});
        TEST_ASSERT_EQUAL_UINT16(rate, command.bitrateKbit);
    }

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
    TEST_ASSERT_TRUE(command.permission == Permission::Write);
    TEST_ASSERT_EQUAL_UINT8(60, command.seconds);
    expectCommand(CommandResult::Ok, {6, 0, 0});
    TEST_ASSERT_TRUE(command.permission == Permission::None);
    expectCommand(CommandResult::Ok, {6, 2, 0});
    TEST_ASSERT_TRUE(command.permission == Permission::Read);
    expectCommand(CommandResult::Ok, {7});
    TEST_ASSERT_TRUE(command.kind == CommandKind::RecordAll);
    expectCommand(CommandResult::Ok, {8, 1});
    TEST_ASSERT_TRUE(command.kind == CommandKind::FilterBegin);
    TEST_ASSERT_TRUE(command.allExceptListed);
    expectCommand(CommandResult::Ok, {8, 0});
    TEST_ASSERT_FALSE(command.allExceptListed);
    expectCommand(CommandResult::Ok,
                  {9, 1, 0x04, 0x03, 0x02, 0x01, 0xff, 0xff, 0xff, 0x1f});
    TEST_ASSERT_TRUE(command.range.extended);
    TEST_ASSERT_EQUAL_HEX32(0x01020304, command.range.first);
    TEST_ASSERT_EQUAL_HEX32(0x1fffffff, command.range.last);
    expectCommand(CommandResult::Ok, {9, 0, 0, 0, 0, 0, 0xff, 7, 0, 0});
    TEST_ASSERT_FALSE(command.range.extended);
    TEST_ASSERT_EQUAL_HEX32(0x7ff, command.range.last);
    expectCommand(CommandResult::Ok, {10, 16});
    TEST_ASSERT_EQUAL_UINT8(16, command.count);
    expectCommand(CommandResult::Ok, {0x10});
    TEST_ASSERT_TRUE(command.kind == CommandKind::ReadSettings);

    for (const uint8_t kind : {0x00, 0x08, 0x10}) {
        expectCommand(CommandResult::Ok, {0x11, kind});
        TEST_ASSERT_TRUE(command.kind == CommandKind::ReadLive);
        TEST_ASSERT_EQUAL_HEX8(kind, command.liveKind);
    }

    expectCommand(CommandResult::Ok, {0x13});
    TEST_ASSERT_TRUE(command.kind == CommandKind::Restart);
    const std::vector<uint8_t> write = writeCommand();
    expectCommand(CommandResult::Ok, write);
    TEST_ASSERT_TRUE(command.kind == CommandKind::WriteSettings);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(write.data() + 1, command.settings,
                                 kSettingsSize);
}

void a_changed_bit_in_the_settings_is_found() {
    for (size_t i = 1; i < kMaxCommandSize; i++) {
        std::vector<uint8_t> wrong = writeCommand();
        wrong[i] ^= 0x10;
        expectCommand(CommandResult::BadValue, wrong);
    }
}

void commands_need_their_exact_length() {
    expectCommand(CommandResult::BadLength, {});

    const std::vector<std::vector<uint8_t>> valid = {
        {1}, {2, 250, 0}, {3, 0}, {4}, {5}, {6, 0, 0}, {7}, {8, 0},
        {9, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {10, 1}, {0x10}, {0x11, 0},
        writeCommand(), {0x13}};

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
    expectCommand(CommandResult::UnknownCommand, {11});
    expectCommand(CommandResult::UnknownCommand, {0x81});
    expectCommand(CommandResult::UnknownCommand, {0xff, 1, 2});
    expectCommand(CommandResult::BadValue, {2, 0xfb, 0x00});
    expectCommand(CommandResult::BadValue, {2, 0x00, 0xfa});
    expectCommand(CommandResult::BadValue, {3, 2});
    expectCommand(CommandResult::BadValue, {6, 1, 0});
    expectCommand(CommandResult::BadValue, {6, 1, 61});
    expectCommand(CommandResult::BadValue, {6, 0, 1});
    expectCommand(CommandResult::BadValue, {6, 2, 1});
    expectCommand(CommandResult::BadValue, {6, 3, 0});
    // Bits for remote control
    expectCommand(CommandResult::BadValue, {0x11, 0x01});
    expectCommand(CommandResult::BadValue, {0x11, 0x18});
    expectCommand(CommandResult::UnknownCommand, {0x14});
    expectCommand(CommandResult::BadValue, {8, 2});
    // Too large, the wrong way around, and an unknown type of ID
    expectCommand(CommandResult::BadValue, {9, 0, 0, 0, 0, 0, 0, 8, 0, 0});
    expectCommand(CommandResult::BadValue, {9, 1, 0, 0, 0, 0, 0, 0, 0, 0x20});
    expectCommand(CommandResult::BadValue, {9, 0, 2, 0, 0, 0, 1, 0, 0, 0});
    expectCommand(CommandResult::BadValue, {9, 2, 0, 0, 0, 0, 0, 0, 0, 0});
    TEST_ASSERT_EQUAL_UINT8(42, command.seconds);
}

void gate_needs_a_recent_press_for_every_opening() {
    TransmitGate gate = gateWithClient();
    TEST_ASSERT_FALSE(gate.mayRead());
    expectAllowed(CommandResult::NeedsButton, gate.allowReading(kClient, true, 0));
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowWriting(kClient, 1, true, 0));
    gate.buttonPressed(kSecond);
    const uint64_t end = kSecond + TransmitGate::kButtonValidUs;
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowWriting(kClient, 1, true, end));
    expectAllowed(CommandResult::NeedsButton, gate.allowReading(kClient, true, end));
    gate.buttonPressed(kSecond);
    expectAllowed(CommandResult::BadValue,
                  gate.allowWriting(kClient, 0, true, end - 1));
    expectAllowed(CommandResult::BadValue,
                  gate.allowWriting(kClient, 61, true, end - 1));
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient, 1, true, end - 1));
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowWriting(kClient, 1, true, end - 1));
}

void going_back_to_reading_needs_no_press() {
    TransmitGate gate = gateWithClient();
    gate.buttonPressed(0);
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient, 60, true, 1));
    // Not for somebody else
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowReading(kClient + 1, true, 2));
    TEST_ASSERT_TRUE(gate.mayWrite(2));
    expectAllowed(CommandResult::Ok, gate.allowReading(kClient, true, 2));
    TEST_ASSERT_FALSE(gate.mayWrite(2));
    TEST_ASSERT_TRUE(gate.mayRead());
    expectAllowed(CommandResult::Ok, gate.allowReading(kClient, true, 3));
    // The next press is for writing again, and doesn't close anything.
    gate.buttonPressed(4);
    TEST_ASSERT_TRUE(gate.mayRead());
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient, 60, true, 5));
}

void commands_need_the_right_permission() {
    const CommandKind all[] = {CommandKind::ReadSettings, CommandKind::ReadLive,
                               CommandKind::WriteSettings, CommandKind::Restart};
    TransmitGate gate = gateWithClient();

    for (const CommandKind kind : all) {
        TEST_ASSERT_TRUE(isForController(kind));
        expectAllowed(CommandResult::NeedsButton, gate.check(kind, kClient, 0));
    }

    TEST_ASSERT_FALSE(isForController(CommandKind::SetMode));
    gate.buttonPressed(0);
    gate.allowReading(kClient, true, 1);
    expectAllowed(CommandResult::Ok, gate.check(all[0], kClient, 1));
    expectAllowed(CommandResult::Ok, gate.check(all[1], kClient, 1));
    expectAllowed(CommandResult::NeedsButton, gate.check(all[2], kClient, 1));
    expectAllowed(CommandResult::NeedsButton, gate.check(all[3], kClient, 1));
    gate.buttonPressed(1);
    gate.allowWriting(kClient, 1, true, 1);

    for (const CommandKind kind : all) {
        expectAllowed(CommandResult::Ok, gate.check(kind, kClient, 1));
        expectAllowed(CommandResult::NeedsButton,
                      gate.check(kind, kClient + 1, 1));
    }
}

void writing_ends_by_itself() {
    TransmitGate gate = gateWithClient();
    TEST_ASSERT_EQUAL_UINT8(0, gate.secondsToWrite(5));
    gate.buttonPressed(0);
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient, 2, true, 5));
    TEST_ASSERT_EQUAL_UINT8(2, gate.secondsToWrite(5));
    const uint64_t end = 5 + 2 * kSecond;
    TEST_ASSERT_EQUAL_UINT64(end, gate.writeUntilUs());
    TEST_ASSERT_EQUAL_UINT8(1, gate.secondsToWrite(end - 1));
    TEST_ASSERT_TRUE(gate.mayWrite(end - 1));
    TEST_ASSERT_FALSE(gate.mayWrite(end));
    // Otherwise nobody could find out what was stored.
    TEST_ASSERT_TRUE(gate.mayRead());
    TEST_ASSERT_EQUAL_UINT8(0, gate.secondsToWrite(end));
    // A 32-bit number of milliseconds would start again here.
    TEST_ASSERT_FALSE(gate.mayWrite(5 + 4294967296ULL * 1000));
}

void reading_never_allows_writing_and_stays() {
    TransmitGate gate = gateWithClient();
    gate.buttonPressed(0);
    expectAllowed(CommandResult::Ok, gate.allowReading(kClient, true, 1));
    TEST_ASSERT_TRUE(gate.mayRead());
    TEST_ASSERT_FALSE(gate.mayWrite(1));
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowWriting(kClient, 60, true, 2));
    // Another press is for writing, and doesn't end reading.
    gate.buttonPressed(3);
    TEST_ASSERT_TRUE(gate.mayRead());
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient, 60, true, 4));
    TEST_ASSERT_FALSE(gate.mayWrite(4 + 60 * kSecond));
    TEST_ASSERT_TRUE(gate.mayRead());
    gate.setClient(0);
    TEST_ASSERT_FALSE(gate.mayRead());
}

void press_or_close_ends_everything() {
    TransmitGate gate = gateWithClient();
    gate.buttonPressed(0);
    expectAllowed(CommandResult::Ok, gate.allowReading(kClient, true, 1));
    gate.buttonPressed(1);
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient, 60, true, 1));
    gate.buttonPressed(2);
    TEST_ASSERT_FALSE(gate.mayWrite(2));
    TEST_ASSERT_FALSE(gate.mayRead());
    // That press closed it and must not count for opening it again.
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowWriting(kClient, 60, true, 3));
    gate.buttonPressed(4);
    gate.close();
    expectAllowed(CommandResult::NeedsButton, gate.allowReading(kClient, true, 5));
}

void only_the_client_of_the_press_can_open_the_gate() {
    TransmitGate gate;
    // Nobody trusted is connected, so this press counts for nobody.
    gate.buttonPressed(0);
    expectAllowed(CommandResult::NeedsButton, gate.allowWriting(0, 1, true, 1));
    gate.setClient(kClient);
    expectAllowed(CommandResult::NeedsButton, gate.allowReading(kClient, true, 1));
    gate.buttonPressed(2);
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowReading(kClient + 1, true, 3));
    gate.setClient(kClient + 1);
    expectAllowed(CommandResult::NeedsButton,
                  gate.allowWriting(kClient + 1, 1, true, 3));
    gate.buttonPressed(4);
    gate.setClient(kClient + 1);
    expectAllowed(CommandResult::Ok, gate.allowWriting(kClient + 1, 1, true, 5));
    gate.setClient(0);
    TEST_ASSERT_FALSE(gate.mayRead());
}

void gate_needs_a_proven_bit_rate() {
    TransmitGate gate = gateWithClient();
    gate.buttonPressed(0);
    expectAllowed(CommandResult::RateNotProven,
                  gate.allowWriting(kClient, 1, false, 1));
    expectAllowed(CommandResult::RateNotProven, gate.allowReading(kClient, false, 1));
    TEST_ASSERT_FALSE(gate.mayRead());
    expectAllowed(CommandResult::Ok, gate.allowReading(kClient, true, 2));
}

void rate_proof_needs_clean_and_recent_frames() {
    RateProof proof;
    constexpr uint32_t needed = RateProof::kFramesNeeded;
    TEST_ASSERT_FALSE(proof.valid(0));
    proof.update(needed - 1, 0, kSecond);
    TEST_ASSERT_FALSE(proof.valid(kSecond));
    proof.update(needed, 0, kSecond);
    TEST_ASSERT_TRUE(proof.valid(kSecond));
    // Nothing new
    proof.update(needed, 0, 2 * kSecond);
    TEST_ASSERT_TRUE(proof.valid(kSecond + RateProof::kMaxAgeUs - 1));
    TEST_ASSERT_FALSE(proof.valid(kSecond + RateProof::kMaxAgeUs));
    // After an error, all of them are needed again.
    proof.update(needed + 1, 1, 3 * kSecond);
    TEST_ASSERT_FALSE(proof.valid(3 * kSecond));
    proof.update(2 * needed, 1, 3 * kSecond);
    TEST_ASSERT_FALSE(proof.valid(3 * kSecond));
    proof.update(2 * needed + 1, 1, 3 * kSecond);
    TEST_ASSERT_TRUE(proof.valid(3 * kSecond));
    proof.reset();
    TEST_ASSERT_FALSE(proof.valid(3 * kSecond));
}

void filter_records_everything_unless_told_otherwise() {
    const IdFilter filter;
    TEST_ASSERT_TRUE(filter.mode() == FilterMode::Everything);
    TEST_ASSERT_TRUE(filter.records(frameWithId(0, false)));
    TEST_ASSERT_TRUE(filter.records(frameWithId(kLargestStandardId, false)));
    TEST_ASSERT_TRUE(filter.records(frameWithId(0, true)));
    TEST_ASSERT_TRUE(filter.records(frameWithId(kLargestExtendedId, true)));
}

void filter_compares_both_limits_and_the_type() {
    for (const bool allExcept : {false, true}) {
        IdFilter filter(allExcept);
        const auto listed = [&](uint32_t id, bool extended) {
            return filter.records(frameWithId(id, extended)) != allExcept;
        };
        TEST_ASSERT_TRUE(filter.add({0x3fd, 0x3ff, false}));
        TEST_ASSERT_TRUE(filter.mode() == (allExcept
                                               ? FilterMode::AllExceptListed
                                               : FilterMode::OnlyListed));
        TEST_ASSERT_FALSE(listed(0x3fc, false));
        TEST_ASSERT_TRUE(listed(0x3fd, false));
        TEST_ASSERT_TRUE(listed(0x3fe, false));
        TEST_ASSERT_TRUE(listed(0x3ff, false));
        TEST_ASSERT_FALSE(listed(0x400, false));
        // The same number as an extended ID is another ID.
        TEST_ASSERT_FALSE(listed(0x3fe, true));
        // A single one, with a gap before it
        TEST_ASSERT_TRUE(filter.add({0x3ff, 0x3ff, true}));
        TEST_ASSERT_FALSE(listed(0x3fe, true));
        TEST_ASSERT_TRUE(listed(0x3ff, true));
        TEST_ASSERT_FALSE(listed(0x400, true));
        TEST_ASSERT_TRUE(filter.add({0, 0, false}));
        TEST_ASSERT_TRUE(listed(0, false));
        TEST_ASSERT_FALSE(listed(1, false));
        // Overlapping, and up to the last ID there is
        TEST_ASSERT_TRUE(filter.add({0x3fe, kLargestStandardId, false}));
        TEST_ASSERT_TRUE(listed(0x3fe, false));
        TEST_ASSERT_TRUE(listed(0x400, false));
        TEST_ASSERT_TRUE(listed(kLargestStandardId, false));
        TEST_ASSERT_FALSE(listed(kLargestStandardId, true));

        CanFrame remote = frameWithId(0x3fd, false);
        remote.remote = true;
        TEST_ASSERT_TRUE(filter.records(remote) != allExcept);
    }
}

// The README has the commands for it.
void example_with_two_ranges_to_leave_out() {
    FilterDraft draft;
    IdFilter filter;
    expectCommand(CommandResult::Ok, {0x08, 0x01});
    draft.begin(command.allExceptListed);
    expectCommand(CommandResult::Ok, {0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x63,
                                      0x00, 0x00, 0x00});
    TEST_ASSERT_TRUE(draft.add(command.range));
    expectCommand(CommandResult::Ok, {0x09, 0x00, 0x65, 0x00, 0x00, 0x00, 0xe7,
                                      0x03, 0x00, 0x00});
    TEST_ASSERT_TRUE(draft.add(command.range));
    expectCommand(CommandResult::Ok, {0x0a, 0x02});
    TEST_ASSERT_TRUE(draft.finish(command.count, filter));

    for (uint32_t id = 0; id <= kLargestStandardId; id++) {
        TEST_ASSERT_EQUAL(id == 100 || id > 999,
                          filter.records(frameWithId(id, false)));
        // Extended IDs aren't in the list, so all of them are recorded.
        TEST_ASSERT_TRUE(filter.records(frameWithId(id, true)));
    }
}

void filter_refuses_bad_ranges_and_too_many() {
    TEST_ASSERT_EQUAL(32, IdFilter::kCapacity);

    for (const bool allExcept : {false, true}) {
        IdFilter filter(allExcept);
        TEST_ASSERT_FALSE(filter.add({2, 1, false}));
        TEST_ASSERT_FALSE(filter.add({0, 0x800, false}));
        TEST_ASSERT_FALSE(filter.add({0, 0x20000000, true}));
        TEST_ASSERT_EQUAL(0, filter.size());
        TEST_ASSERT_TRUE(filter.add({0x7ff, 0x7ff, false}));
        TEST_ASSERT_TRUE(filter.add({0x1fffffff, 0x1fffffff, true}));

        // Every other ID, so that each range matters
        for (uint32_t i = 2; i < IdFilter::kCapacity; i++) {
            TEST_ASSERT_TRUE(filter.add({2 * i, 2 * i, false}));
        }

        TEST_ASSERT_FALSE(filter.add({0x100, 0x100, false}));
        TEST_ASSERT_EQUAL(IdFilter::kCapacity, filter.size());
        TEST_ASSERT_EQUAL(allExcept, filter.records(frameWithId(0x100, false)));
        TEST_ASSERT_EQUAL(!allExcept, filter.records(frameWithId(0x7ff, false)));
        TEST_ASSERT_EQUAL(!allExcept,
                          filter.records(frameWithId(0x1fffffff, true)));

        for (uint32_t i = 2; i < IdFilter::kCapacity; i++) {
            TEST_ASSERT_EQUAL(!allExcept,
                              filter.records(frameWithId(2 * i, false)));
            TEST_ASSERT_EQUAL(allExcept,
                              filter.records(frameWithId(2 * i + 1, false)));
        }
    }
}

void filter_draft_is_all_or_nothing() {
    for (const bool allExcept : {false, true}) {
        IdFilter used(false);
        used.add({1, 1, false});
        FilterDraft draft;
        // Not begun
        TEST_ASSERT_FALSE(draft.add({2, 2, false}));
        TEST_ASSERT_FALSE(draft.finish(0, used));
        TEST_ASSERT_FALSE(draft.finish(1, used));
        // One lost on the way, and a wrong range
        draft.begin(allExcept);
        TEST_ASSERT_TRUE(draft.add({2, 2, false}));
        TEST_ASSERT_FALSE(draft.finish(2, used));
        TEST_ASSERT_FALSE(draft.finish(1, used));
        draft.begin(allExcept);
        TEST_ASSERT_TRUE(draft.add({2, 2, false}));
        TEST_ASSERT_FALSE(draft.finish(0, used));
        // One more than the client knows of
        draft.begin(allExcept);
        draft.add({2, 2, false});
        draft.add({3, 3, false});
        TEST_ASSERT_FALSE(draft.finish(1, used));
        draft.begin(allExcept);
        TEST_ASSERT_TRUE(draft.add({2, 2, false}));
        TEST_ASSERT_FALSE(draft.add({3, 2, false}));
        TEST_ASSERT_FALSE(draft.finish(1, used));
        draft.begin(allExcept);
        TEST_ASSERT_TRUE(draft.add({2, 2, false}));
        draft.cancel();
        TEST_ASSERT_FALSE(draft.finish(1, used));

        // A full list is fine, but one more cancels it.
        for (const size_t count : {IdFilter::kCapacity + 1, IdFilter::kCapacity}) {
            draft.begin(allExcept);

            for (size_t i = 0; i < count; i++) {
                TEST_ASSERT_EQUAL(i < IdFilter::kCapacity,
                                  draft.add({5, 5, true}));
            }

            IdFilter full;
            TEST_ASSERT_EQUAL(count == IdFilter::kCapacity,
                              draft.finish(IdFilter::kCapacity, full));
        }

        // Nothing of all that had an effect.
        TEST_ASSERT_TRUE(used.mode() == FilterMode::OnlyListed);
        TEST_ASSERT_TRUE(used.records(frameWithId(1, false)));
        TEST_ASSERT_FALSE(used.records(frameWithId(2, false)));

        // Beginning again forgets the first range and the mode.
        draft.begin(!allExcept);
        draft.add({2, 2, false});
        draft.begin(allExcept);
        draft.add({3, 3, false});
        TEST_ASSERT_TRUE(draft.finish(1, used));
        TEST_ASSERT_EQUAL(1, used.size());
        TEST_ASSERT_EQUAL(allExcept, used.records(frameWithId(2, false)));
        TEST_ASSERT_EQUAL(!allExcept, used.records(frameWithId(3, false)));
        // It is used up.
        TEST_ASSERT_FALSE(draft.finish(1, used));
    }
}

void only_a_list_of_exceptions_can_be_empty() {
    IdFilter used(false);
    used.add({1, 1, false});
    FilterDraft draft;
    draft.begin(false);
    TEST_ASSERT_FALSE(draft.finish(0, used));
    TEST_ASSERT_TRUE(used.mode() == FilterMode::OnlyListed);
    draft.begin(true);
    TEST_ASSERT_TRUE(draft.finish(0, used));
    TEST_ASSERT_TRUE(used.mode() == FilterMode::Everything);
    TEST_ASSERT_TRUE(used.records(frameWithId(2, false)));
}

void pairing_needs_the_window() {
    Pairing pairing;
    // Nobody is connected.
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 0));
    pairing.connected(0);
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 1));
    // The refusal has time to arrive, then the client has to go.
    TEST_ASSERT_FALSE(pairing.mustDisconnect(Pairing::kRefusedUs));
    TEST_ASSERT_TRUE(pairing.mustDisconnect(1 + Pairing::kRefusedUs));
    pairing.disconnected();

    pairing.openWindow(kSecond);
    TEST_ASSERT_TRUE(pairing.windowOpen(kSecond + Pairing::kWindowUs - 1));
    TEST_ASSERT_FALSE(pairing.windowOpen(kSecond + Pairing::kWindowUs));
    pairing.connected(kSecond);
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, kSecond + Pairing::kWindowUs - 1));
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, kSecond + Pairing::kWindowUs));
}

void refused_clients_gain_no_time() {
    Pairing pairing;
    pairing.connected(0);
    // It asks again and again.
    const uint64_t last = Pairing::kPatienceUs - 1;
    pairing.mayPair(kPeer, last);
    TEST_ASSERT_TRUE(pairing.mustDisconnect(Pairing::kPatienceUs));
    pairing.disconnected();
    pairing.connected(0);

    for (uint64_t nowUs = 0; nowUs < Pairing::kRefusedUs; nowUs += 100000) {
        TEST_ASSERT_FALSE(pairing.mustDisconnect(nowUs));
        pairing.mayPair(kPeer, nowUs);
    }

    TEST_ASSERT_TRUE(pairing.mustDisconnect(Pairing::kRefusedUs));
}

void one_new_bond_closes_the_window() {
    Pairing pairing;
    pairing.openWindow(0);
    pairing.connected(1);
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, 2));
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, 2));
    TEST_ASSERT_TRUE(pairing.mayStore(kPeer, 16));
    TEST_ASSERT_FALSE(pairing.windowOpen(3));
    // Not before all of it is stored
    TEST_ASSERT_FALSE(pairing.takePaired());
    TEST_ASSERT_TRUE(pairing.mayStoreOtherHalf(16));
    pairing.stored();
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    pairing.secured(true, true, 16);
    TEST_ASSERT_NOT_EQUAL(0, pairing.client());
    TEST_ASSERT_TRUE(pairing.takePaired());
    TEST_ASSERT_FALSE(pairing.takePaired());
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 3));
    TEST_ASSERT_FALSE(pairing.mustDisconnect(1000 * kSecond));
    pairing.disconnected();
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    pairing.connected(4);
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 5));
}

void every_window_and_connection_stores_one_bond() {
    // The other half first, or twice, or a second bond, whatever comes before it
    for (int order = 0; order < 4; order++) {
        Pairing pairing;
        pairing.openWindow(0);
        pairing.connected(1);

        if (order == 0) {
            // It didn't ask.
            TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
        } else if (order == 1) {
            pairing.mayPair(kPeer, 2);
            TEST_ASSERT_FALSE(pairing.mayStoreOtherHalf(16));
        } else {
            pairing.mayPair(kPeer, 2);
            TEST_ASSERT_TRUE(pairing.mayStore(kPeer, 16));

            if (order == 3) {
                TEST_ASSERT_TRUE(pairing.mayStoreOtherHalf(16));
                pairing.stored();
                TEST_ASSERT_FALSE(pairing.mayStoreOtherHalf(16));
            } else {
                TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
            }
        }

        // That was the end for this connection.
        TEST_ASSERT_TRUE(pairing.mustDisconnect(3));
        TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 3));
        TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
        pairing.secured(true, true, 16);
        TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    }

    // While the bond is only half stored, another one can't begin either.
    Pairing pairing;
    pairing.openWindow(0);
    pairing.connected(1);
    pairing.mayPair(kPeer, 2);
    pairing.mayStore(kPeer, 16);
    pairing.openWindow(3);
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 4));
    TEST_ASSERT_FALSE(pairing.mayStoreOtherHalf(16));
}

void nothing_is_stored_without_a_connection_that_asked() {
    Pairing pairing;
    TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
    pairing.openWindow(0);
    pairing.connected(1);
    pairing.mayPair(kPeer, 2);
    pairing.disconnected();
    TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
    TEST_ASSERT_TRUE(pairing.windowOpen(3));
    // The next connection has to ask by itself.
    pairing.connected(3);
    TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
    pairing.disconnected();
    pairing.connected(4);
    pairing.mayPair(kPeer, 5);
    pairing.mayStore(kPeer, 16);
    pairing.disconnected();
    TEST_ASSERT_FALSE(pairing.mayStoreOtherHalf(16));
}

// Someone may need longer to answer the question on the phone.
void a_pairing_that_began_in_time_may_finish() {
    Pairing pairing;
    pairing.openWindow(0);
    pairing.connected(1);
    const uint64_t last = Pairing::kWindowUs - 1;
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, last));
    const uint64_t end = last + Pairing::kPairingPatienceUs;
    TEST_ASSERT_FALSE(pairing.mustDisconnect(end - 1));
    TEST_ASSERT_TRUE(pairing.mayStore(kPeer, 16));
}

void bad_peers_and_short_keys_are_not_stored() {
    TEST_ASSERT_TRUE((Pairing::Peer{1, {0, 0, 0, 0, 0, 1}}.valid()));
    TEST_ASSERT_TRUE((Pairing::Peer{0, {1, 0, 0, 0, 0, 0}}.valid()));
    const Pairing::Peer bad[] = {{0, {}}, {1, {}}, {2, {1}}, {0xff, {1}}};

    for (const Pairing::Peer &peer : bad) {
        Pairing pairing;
        pairing.openWindow(0);
        pairing.connected(1);
        TEST_ASSERT_FALSE(pairing.mayPair(peer, 2));
        TEST_ASSERT_TRUE(pairing.mayPair(kPeer, 2));
        TEST_ASSERT_FALSE(pairing.mayStore(peer, 16));
        TEST_ASSERT_TRUE(pairing.mustDisconnect(3));
        TEST_ASSERT_TRUE(pairing.windowOpen(3));
    }

    for (const uint8_t size : {0, 7, 15, 17}) {
        Pairing pairing;
        pairing.openWindow(0);
        pairing.connected(1);
        pairing.mayPair(kPeer, 2);
        TEST_ASSERT_FALSE(pairing.mayStore(kPeer, size));
        TEST_ASSERT_TRUE(pairing.windowOpen(3));
        pairing.disconnected();
        pairing.connected(3);
        pairing.mayPair(kPeer, 4);
        TEST_ASSERT_TRUE(pairing.mayStore(kPeer, 16));
        TEST_ASSERT_FALSE(pairing.mayStoreOtherHalf(size));
        TEST_ASSERT_TRUE(pairing.mustDisconnect(5));
    }
}

void failed_pairing_leaves_the_window_open() {
    Pairing pairing;
    pairing.openWindow(0);
    pairing.connected(1);
    pairing.mayPair(kPeer, 2);
    pairing.secured(false, false, 0);
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    TEST_ASSERT_FALSE(pairing.takePaired());
    TEST_ASSERT_FALSE(pairing.mustDisconnect(3));
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, 3));
}

void known_phone_needs_no_window_and_does_not_use_it_up() {
    Pairing pairing;
    pairing.connected(0);
    pairing.secured(true, true, 16);
    const uint32_t first = pairing.client();
    TEST_ASSERT_NOT_EQUAL(0, first);
    TEST_ASSERT_FALSE(pairing.takePaired());
    pairing.disconnected();
    pairing.openWindow(1);
    pairing.connected(2);
    pairing.secured(true, true, 16);
    // Another connection has another number.
    TEST_ASSERT_NOT_EQUAL(0, pairing.client());
    TEST_ASSERT_NOT_EQUAL(first, pairing.client());
    TEST_ASSERT_FALSE(pairing.takePaired());
    TEST_ASSERT_TRUE(pairing.windowOpen(3));
}

void trusted_clients_stay_and_keep_their_bond() {
    Pairing pairing;
    pairing.openWindow(0);
    pairing.connected(1);
    pairing.secured(true, true, 16);
    const uint32_t client = pairing.client();
    TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 2));
    TEST_ASSERT_EQUAL_UINT32(client, pairing.client());
    // The library reports the same again, or something that makes no sense.
    pairing.secured(true, true, 16);
    pairing.secured(false, false, 0);
    pairing.secured(true, false, 7);
    TEST_ASSERT_EQUAL_UINT32(client, pairing.client());
    TEST_ASSERT_FALSE(pairing.mustDisconnect(1000 * kSecond));
    // It asks to pair, uses its old key and then goes on with pairing.
    pairing.connected(1);
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, 2));
    pairing.secured(true, true, 16);
    TEST_ASSERT_FALSE(pairing.mayStore(kPeer, 16));
}

void weak_links_are_not_trusted() {
    for (int weakness = 0; weakness < 3; weakness++) {
        Pairing pairing;
        pairing.openWindow(0);
        pairing.connected(1);
        pairing.mayPair(kPeer, 1);

        // Only half a bond is stored.
        if (weakness == 2) {
            pairing.mayStore(kPeer, 16);
        }

        pairing.secured(true, weakness != 0, weakness != 1 ? 16 : 15);
        TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
        TEST_ASSERT_TRUE(pairing.mustDisconnect(2));
        TEST_ASSERT_FALSE(pairing.takePaired());
        // It can't become trusted anymore.
        TEST_ASSERT_FALSE(pairing.mayPair(kPeer, 2));
        pairing.secured(true, true, 16);
        TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    }
}

void untrusted_clients_have_to_go() {
    Pairing pairing;
    TEST_ASSERT_FALSE(pairing.mustDisconnect(1000 * kSecond));
    pairing.connected(5);
    TEST_ASSERT_FALSE(pairing.mustDisconnect(4 + Pairing::kPatienceUs));
    TEST_ASSERT_TRUE(pairing.mustDisconnect(5 + Pairing::kPatienceUs));
    pairing.disconnected();
    TEST_ASSERT_FALSE(pairing.mustDisconnect(1000 * kSecond));

    // More time to confirm the question on the phone, but only once
    pairing.openWindow(0);
    pairing.connected(0);
    TEST_ASSERT_FALSE(pairing.mustDisconnect(Pairing::kPairingPatienceUs - 1));
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, kSecond));
    TEST_ASSERT_TRUE(pairing.mayPair(kPeer, 2 * kSecond));
    const uint64_t end = kSecond + Pairing::kPairingPatienceUs;
    TEST_ASSERT_FALSE(pairing.mustDisconnect(end - 1));
    TEST_ASSERT_TRUE(pairing.mustDisconnect(end));
}

void opening_the_window_or_dropping_ends_the_trust() {
    Pairing pairing;
    pairing.connected(0);
    pairing.secured(true, true, 16);
    pairing.openWindow(1);
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    TEST_ASSERT_TRUE(pairing.mustDisconnect(1));
    pairing.disconnected();
    pairing.connected(2);
    TEST_ASSERT_FALSE(pairing.mustDisconnect(3));
    pairing.secured(true, true, 16);
    pairing.drop();
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    TEST_ASSERT_TRUE(pairing.mustDisconnect(3));
}

void nobody_becomes_trusted_while_forgetting() {
    Pairing pairing;
    pairing.openWindow(0);
    pairing.beginForgetting();
    TEST_ASSERT_FALSE(pairing.windowOpen(1));
    pairing.endForgetting();
    TEST_ASSERT_FALSE(pairing.windowOpen(1));
    pairing.openWindow(0);
    pairing.connected(1);
    pairing.mayPair(kPeer, 2);
    pairing.mayStore(kPeer, 16);
    pairing.mayStoreOtherHalf(16);
    pairing.beginForgetting();
    TEST_ASSERT_FALSE(pairing.windowOpen(3));
    TEST_ASSERT_TRUE(pairing.mustDisconnect(3));
    // The library was just finishing it.
    pairing.stored();
    pairing.secured(true, true, 16);
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    pairing.disconnected();
    pairing.connected(4);
    TEST_ASSERT_TRUE(pairing.mustDisconnect(4));
    pairing.endForgetting();
    // Its bond is gone, so the LED must not say that it has paired.
    TEST_ASSERT_FALSE(pairing.takePaired());
    // The one that came meanwhile stays out, the next one doesn't.
    pairing.secured(true, true, 16);
    TEST_ASSERT_EQUAL_UINT32(0, pairing.client());
    pairing.disconnected();
    pairing.connected(5);
    pairing.secured(true, true, 16);
    TEST_ASSERT_NOT_EQUAL(0, pairing.client());
}

void losses_are_reported_once() {
    LossReport report;
    TEST_ASSERT_EQUAL_UINT32(0, report.pending(0));
    TEST_ASSERT_EQUAL_UINT32(5, report.pending(5));
    // Not printed yet
    TEST_ASSERT_EQUAL_UINT32(7, report.pending(7));
    report.reported(7);
    TEST_ASSERT_EQUAL_UINT32(0, report.pending(7));
    TEST_ASSERT_EQUAL_UINT32(2, report.pending(9));
    // Cleared, and lost three more since then
    TEST_ASSERT_EQUAL_UINT32(3, report.pending(3));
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

void detector_keeps_the_first_rate_when_started_twice() {
    using Action = BitrateDetector::Action;
    BitrateDetector detector;
    detector.start(125, 0);
    uint64_t now = BitrateDetector::kListenUs;
    detector.update(0, 0, now);
    detector.start(detector.bitrate(), now);
    Action action;

    do {
        now += BitrateDetector::kListenUs;
        action = detector.update(0, 0, now);
    } while (action == Action::TryNext);

    TEST_ASSERT_TRUE(action == Action::GaveUp);
    TEST_ASSERT_EQUAL_UINT16(125, detector.bitrate());
    // After the end, the current one counts again.
    detector.start(500, now);

    do {
        now += BitrateDetector::kListenUs;
        action = detector.update(0, 0, now);
    } while (action == Action::TryNext);

    TEST_ASSERT_EQUAL_UINT16(500, detector.bitrate());
}

void detector_finds_a_slow_bus() {
    using Action = BitrateDetector::Action;
    BitrateDetector detector;
    detector.start(1000, 0);
    TEST_ASSERT_TRUE(detector.update(1, 0, BitrateDetector::kListenUs - 1) ==
                     Action::Wait);
    TEST_ASSERT_TRUE(detector.update(1, 0, BitrateDetector::kListenUs) ==
                     Action::Found);
    TEST_ASSERT_EQUAL_UINT16(250, detector.bitrate());
    // But not together with errors
    detector.start(1000, 0);
    TEST_ASSERT_TRUE(detector.update(2, 1, BitrateDetector::kListenUs) ==
                     Action::TryNext);
}

void button_ignores_bounces_and_the_start() {
    using Press = Button::Press;
    Button button;
    // Held during the start
    expectPress(Press::None, button, true, 0);
    expectPress(Press::None, button, true, 20 * kSecond);
    TEST_ASSERT_FALSE(button.heldLong());
    expectPress(Press::None, button, false, 21 * kSecond);
    expectPress(Press::None, button, false, 22 * kSecond);
    // Bouncing
    const uint64_t t = 30 * kSecond;
    expectPress(Press::None, button, true, t);
    expectPress(Press::None, button, false, t + 20000);
    expectPress(Press::None, button, false, t + 60000);
    expectPress(Press::None, button, true, t + 70000);
    expectPress(Press::None, button, true, t + 100000);
    expectPress(Press::None, button, false, t + 200000);
    expectPress(Press::None, button, false, t + 229999);
    expectPress(Press::Short, button, false, t + 230000);
    expectPress(Press::None, button, false, t + kSecond);
}

Button::Press holdFor(uint64_t us) {
    Button button;
    button.update(false, 0);
    button.update(false, kSecond);
    const uint64_t start = 2 * kSecond;
    button.update(true, start);
    button.update(true, start + Button::kStableUs);
    button.update(true, start + us - 1);
    button.update(false, start + us);

    return button.update(false, start + us + Button::kStableUs);
}

void button_tells_presses_apart() {
    using Press = Button::Press;
    TEST_ASSERT_TRUE(holdFor(Button::kShortUs - 1) == Press::Short);
    TEST_ASSERT_TRUE(holdFor(Button::kShortUs) == Press::None);
    TEST_ASSERT_TRUE(holdFor(Button::kLongUs - 1) == Press::None);
    TEST_ASSERT_TRUE(holdFor(Button::kLongUs) == Press::Long);
    TEST_ASSERT_TRUE(holdFor(Button::kVeryLongUs - 1) == Press::Long);
}

void very_long_press_is_reported_while_held() {
    using Press = Button::Press;
    Button button;
    button.update(false, 0);
    button.update(false, kSecond);
    const uint64_t start = 2 * kSecond;
    button.update(true, start);
    expectPress(Press::None, button, true, start + Button::kLongUs - 1);
    TEST_ASSERT_FALSE(button.heldLong());
    expectPress(Press::None, button, true, start + Button::kLongUs);
    TEST_ASSERT_TRUE(button.heldLong());
    expectPress(Press::None, button, true, start + Button::kVeryLongUs - 1);
    expectPress(Press::VeryLong, button, true, start + Button::kVeryLongUs);
    TEST_ASSERT_FALSE(button.heldLong());
    expectPress(Press::None, button, true, start + 2 * Button::kVeryLongUs);
    expectPress(Press::None, button, false, start + 3 * Button::kVeryLongUs);
    expectPress(Press::None, button, false, start + 4 * Button::kVeryLongUs);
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
    status.filterMode = FilterMode::OnlyListed;
    status.filterSize = 1;
    status.leftOut = 0x0a0b;
    status.secondsToWrite = 59;
    uint8_t out[kStatusSize];
    encodeStatus(status, out);
    const uint8_t expected[] = {1, 0x39, 1, 0, 250, 0, 1, 2, 3, 0,
                                4, 3,    2, 1, 4,   0, 0, 0, 5, 0,
                                0, 0,    6, 0, 0,   0, 7, 0, 0, 0,
                                8, 7,    6, 5, 4,   3, 2, 1, 1, 0x0b,
                                0x0a, 0, 0, 59};
    TEST_ASSERT_EQUAL(sizeof(expected), kStatusSize);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, out, kStatusSize);
    status = Status();
    status.maySend = true;
    status.mtuTooSmall = true;
    status.normalMode = true;
    encodeStatus(status, out);
    TEST_ASSERT_EQUAL_HEX8(0x06, out[1]);
    TEST_ASSERT_EQUAL_UINT8(0, out[38]);
    TEST_ASSERT_EQUAL_UINT8(1, out[3]);
    status = Status();
    status.filterMode = FilterMode::AllExceptListed;
    status.filterSize = 32;
    encodeStatus(status, out);
    TEST_ASSERT_EQUAL_HEX8(0x60, out[1]);
    TEST_ASSERT_EQUAL_UINT8(32, out[38]);
}

// The example in docs/protocol.md
void version_answer_has_the_documented_bytes() {
    expectAnswer({0x81, 0, 2, 0, 0, 1, 0xc3, 0, 0x10, 32, 15, 0, 0, 0}, 0x01,
                 CommandResult::Ok, {{2, 0, 0}, 4096, kFeatures});
    expectAnswer({0x81, 0, 2, 3, 4, 1, 0xc3, 6, 5, 32, 0x0a, 9, 8, 7}, 0x01,
                 CommandResult::Ok, {{2, 3, 4}, 0x0506, 0x0708090a});
}

void other_answers_have_no_version() {
    const Version version = {{2, 0, 0}, 4096, kFeatures};
    expectAnswer({0x81, 2}, 0x01, CommandResult::BadLength, version);
    expectAnswer({0x83, 0}, 0x03, CommandResult::Ok, version);
    expectAnswer({0x83, 3}, 0x03, CommandResult::BadValue, version);
    // An empty command
    expectAnswer({0x80, 1}, 0x00, CommandResult::UnknownCommand, version);
}

// Programs depend on these numbers, so they must never change.
void features_have_the_documented_bits() {
    TEST_ASSERT_EQUAL_HEX32(0x01, kFindsBitrate);
    TEST_ASSERT_EQUAL_HEX32(0x02, kSendsHistory);
    TEST_ASSERT_EQUAL_HEX32(0x04, kCanSend);
    TEST_ASSERT_EQUAL_HEX32(0x08, kTalksToVotol);
    TEST_ASSERT_EQUAL_HEX32(0x0f, kFeatures);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(valid_commands);
    RUN_TEST(a_changed_bit_in_the_settings_is_found);
    RUN_TEST(commands_need_their_exact_length);
    RUN_TEST(bad_commands_change_nothing);
    RUN_TEST(gate_needs_a_recent_press_for_every_opening);
    RUN_TEST(going_back_to_reading_needs_no_press);
    RUN_TEST(commands_need_the_right_permission);
    RUN_TEST(writing_ends_by_itself);
    RUN_TEST(reading_never_allows_writing_and_stays);
    RUN_TEST(press_or_close_ends_everything);
    RUN_TEST(only_the_client_of_the_press_can_open_the_gate);
    RUN_TEST(gate_needs_a_proven_bit_rate);
    RUN_TEST(rate_proof_needs_clean_and_recent_frames);
    RUN_TEST(filter_records_everything_unless_told_otherwise);
    RUN_TEST(filter_compares_both_limits_and_the_type);
    RUN_TEST(example_with_two_ranges_to_leave_out);
    RUN_TEST(filter_refuses_bad_ranges_and_too_many);
    RUN_TEST(filter_draft_is_all_or_nothing);
    RUN_TEST(only_a_list_of_exceptions_can_be_empty);
    RUN_TEST(pairing_needs_the_window);
    RUN_TEST(refused_clients_gain_no_time);
    RUN_TEST(one_new_bond_closes_the_window);
    RUN_TEST(every_window_and_connection_stores_one_bond);
    RUN_TEST(nothing_is_stored_without_a_connection_that_asked);
    RUN_TEST(a_pairing_that_began_in_time_may_finish);
    RUN_TEST(bad_peers_and_short_keys_are_not_stored);
    RUN_TEST(failed_pairing_leaves_the_window_open);
    RUN_TEST(known_phone_needs_no_window_and_does_not_use_it_up);
    RUN_TEST(trusted_clients_stay_and_keep_their_bond);
    RUN_TEST(weak_links_are_not_trusted);
    RUN_TEST(untrusted_clients_have_to_go);
    RUN_TEST(opening_the_window_or_dropping_ends_the_trust);
    RUN_TEST(nobody_becomes_trusted_while_forgetting);
    RUN_TEST(losses_are_reported_once);
    RUN_TEST(detector_finds_the_rate);
    RUN_TEST(detector_gives_up_and_goes_back);
    RUN_TEST(detector_keeps_the_first_rate_when_started_twice);
    RUN_TEST(detector_finds_a_slow_bus);
    RUN_TEST(button_ignores_bounces_and_the_start);
    RUN_TEST(button_tells_presses_apart);
    RUN_TEST(very_long_press_is_reported_while_held);
    RUN_TEST(status_has_the_documented_bytes);
    RUN_TEST(version_answer_has_the_documented_bytes);
    RUN_TEST(other_answers_have_no_version);
    RUN_TEST(features_have_the_documented_bits);
    return UNITY_END();
}
