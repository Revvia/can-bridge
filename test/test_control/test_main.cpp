#include <unity.h>

#include <initializer_list>
#include <vector>

#include "bitrate_detector.h"
#include "button.h"
#include "command.h"
#include "id_filter.h"
#include "loss_report.h"
#include "pairing.h"
#include "status.h"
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
    expectCommand(CommandResult::Ok, {6, 1});
    TEST_ASSERT_TRUE(command.maySend);
    expectCommand(CommandResult::Ok, {6, 0});
    TEST_ASSERT_FALSE(command.maySend);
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
}

void commands_need_their_exact_length() {
    expectCommand(CommandResult::BadLength, {});

    const std::vector<std::vector<uint8_t>> valid = {
        {1}, {2, 250, 0}, {3, 0}, {4}, {5}, {6, 0}, {7}, {8, 0},
        {9, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {10, 1}};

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

void knows_the_bit_rates_of_slcan() {
    for (const uint8_t kbit : {10, 20, 50, 83, 100, 125, 250}) {
        expectCommand(CommandResult::Ok, {2, kbit, 0});
    }
}

void bad_commands_change_nothing() {
    command.count = 42;
    expectCommand(CommandResult::UnknownCommand, {0});
    expectCommand(CommandResult::UnknownCommand, {11});
    expectCommand(CommandResult::UnknownCommand, {0x81});
    expectCommand(CommandResult::UnknownCommand, {0xff, 1, 2});
    expectCommand(CommandResult::BadValue, {2, 0xfb, 0x00});
    expectCommand(CommandResult::BadValue, {2, 84, 0});

    expectCommand(CommandResult::BadValue, {2, 0x00, 0xfa});
    expectCommand(CommandResult::BadValue, {3, 2});
    expectCommand(CommandResult::BadValue, {6, 2});

    // Those of version 2
    for (const uint8_t old : {0x10, 0x11, 0x12, 0x13}) {
        expectCommand(CommandResult::UnknownCommand, {old});
    }

    expectCommand(CommandResult::UnknownCommand, {0x15});
    expectCommand(CommandResult::BadValue, {8, 2});
    // Too large, the wrong way around, and an unknown type of ID
    expectCommand(CommandResult::BadValue, {9, 0, 0, 0, 0, 0, 0, 8, 0, 0});
    expectCommand(CommandResult::BadValue, {9, 1, 0, 0, 0, 0, 0, 0, 0, 0x20});
    expectCommand(CommandResult::BadValue, {9, 0, 2, 0, 0, 0, 1, 0, 0, 0});
    expectCommand(CommandResult::BadValue, {9, 2, 0, 0, 0, 0, 0, 0, 0, 0});
    TEST_ASSERT_EQUAL_UINT8(42, command.count);
}

void frames_to_send() {
    // The example of docs/protocol.md, and then one of every other kind
    expectCommand(CommandResult::Ok,
                  {0x14, 0,    0x02, 0x23, 0x01, 0xaa, 0xbb, 5,    0x80, 0xff,
                   0xff, 0xff, 0x1f, 255,  0x48, 0xff, 0x07, 0,    0x0f, 0,
                   0,    1,    2,    3,    4,    5,    6,    7,    8});
    TEST_ASSERT_TRUE(command.kind == CommandKind::Send);
    TEST_ASSERT_EQUAL_UINT8(4, command.count);
    const FrameToSend *sent = command.frames;
    TEST_ASSERT_EQUAL_HEX32(0x123, sent[0].frame.id);
    TEST_ASSERT_EQUAL_UINT8(2, sent[0].frame.dlc);
    TEST_ASSERT_EQUAL_HEX8(0xbb, sent[0].frame.data[1]);
    TEST_ASSERT_FALSE(sent[0].frame.extended || sent[0].frame.remote);
    TEST_ASSERT_EQUAL_UINT8(0, sent[0].pauseMs);
    TEST_ASSERT_TRUE(sent[1].frame.extended);
    TEST_ASSERT_EQUAL_HEX32(0x1fffffff, sent[1].frame.id);
    TEST_ASSERT_EQUAL_UINT8(0, sent[1].frame.dlc);
    TEST_ASSERT_EQUAL_UINT8(5, sent[1].pauseMs);
    // A remote frame has a length, but no data.
    TEST_ASSERT_TRUE(sent[2].frame.remote);
    TEST_ASSERT_EQUAL_UINT8(8, sent[2].frame.dlc);
    TEST_ASSERT_EQUAL_UINT8(255, sent[2].pauseMs);
    TEST_ASSERT_EQUAL_UINT8(15, sent[3].frame.dlc);
    TEST_ASSERT_EQUAL_HEX8(8, sent[3].frame.data[7]);

    // Nothing of a command before is left.
    expectCommand(CommandResult::Ok, {0x14, 0, 0, 1, 0});
    TEST_ASSERT_EQUAL_UINT8(1, command.count);
    TEST_ASSERT_EQUAL_HEX8(0, command.frames[0].frame.data[1]);
}

void frames_to_send_must_be_whole_and_possible() {
    std::vector<uint8_t> bytes = {0x14};
    expectCommand(CommandResult::BadLength, bytes);

    for (size_t i = 0; i < kMaxFramesToSend; i++) {
        for (const size_t part : {1, 2, 3, 4, 5}) {
            std::vector<uint8_t> cut = bytes;
            const uint8_t frame[] = {0, 2, 0xff, 7, 1, 2};
            cut.insert(cut.end(), frame, frame + part);
            expectCommand(CommandResult::BadLength, cut);
        }

        bytes.insert(bytes.end(), {0, 2, 0xff, 7, 1, 2});
        expectCommand(CommandResult::Ok, bytes);
    }

    TEST_ASSERT_EQUAL(kMaxFramesToSend, command.count);
    bytes.insert(bytes.end(), {0, 0, 1, 0});
    expectCommand(CommandResult::BadLength, bytes);
    // IDs that are too large, and flags that don't exist
    expectCommand(CommandResult::BadValue, {0x14, 0, 0, 0, 8});
    expectCommand(CommandResult::BadValue, {0x14, 0, 0x80, 0, 0, 0, 0x20});
    expectCommand(CommandResult::BadValue, {0x14, 0, 0x20, 1, 0});
    expectCommand(CommandResult::BadValue, {0x14, 0, 0x10, 1, 0});
    // As long as possible: 17 extended ones with 8 bytes, and a short one
    bytes = {0x14};

    for (int i = 0; i < 17; i++) {
        bytes.insert(bytes.end(), {0, 0x88, 1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    }

    bytes.insert(bytes.end(), {0, 1, 1, 0, 9});
    TEST_ASSERT_EQUAL(kMaxCommandSize, bytes.size());
    expectCommand(CommandResult::Ok, bytes);
    bytes[bytes.size() - 4] = 2;
    bytes.push_back(9);
    expectCommand(CommandResult::BadLength, bytes);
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
    const uint64_t released = t + 70000 + Button::kLongUs;
    expectPress(Press::None, button, false, released);
    expectPress(Press::None, button, false, released + 29999);
    expectPress(Press::Long, button, false, released + 30000);
    expectPress(Press::None, button, false, released + kSecond);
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
    TEST_ASSERT_TRUE(holdFor(kSecond / 2) == Press::None);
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
    uint8_t out[kStatusSize];
    encodeStatus(status, out);
    const uint8_t expected[] = {1, 0x39, 1, 0, 250, 0, 1, 2, 3, 0,
                                4, 3,    2, 1, 4,   0, 0, 0, 5, 0,
                                0, 0,    6, 0, 0,   0, 7, 0, 0, 0,
                                8, 7,    6, 5, 4,   3, 2, 1, 1, 0x0b,
                                0x0a, 0, 0, 0};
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
    status = Status();
    status.inUse = true;
    encodeStatus(status, out);
    TEST_ASSERT_EQUAL_HEX8(0x80, out[1]);
}

// The example in docs/protocol.md
void version_answer_has_the_documented_bytes() {
    expectAnswer({0x81, 0, 3, 0, 0, 1, 0xc3, 0, 0x10, 32, 0x17, 0, 0, 0}, 0x01,
                 CommandResult::Ok, {{3, 0, 0}, 4096, kFeatures});
    expectAnswer({0x81, 0, 2, 3, 4, 1, 0xc3, 6, 5, 32, 0x0a, 9, 8, 7}, 0x01,
                 CommandResult::Ok, {{2, 3, 4}, 0x0506, 0x0708090a});
}

void other_answers_have_no_version() {
    const Version version = {{3, 0, 0}, 4096, kFeatures};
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
    TEST_ASSERT_EQUAL_HEX32(0x10, kSendsFrames);
    TEST_ASSERT_EQUAL_HEX32(0x17, kFeatures);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(valid_commands);
    RUN_TEST(commands_need_their_exact_length);
    RUN_TEST(knows_the_bit_rates_of_slcan);
    RUN_TEST(bad_commands_change_nothing);
    RUN_TEST(frames_to_send);
    RUN_TEST(frames_to_send_must_be_whole_and_possible);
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
