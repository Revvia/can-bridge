#include <unity.h>

#include <cstring>
#include <initializer_list>

#include "candump.h"
#include "frame_stream.h"

namespace {

constexpr size_t kCapacity = 4;
constexpr uint64_t kLater = 1000000000000ULL;

CanFrame makeFrame(uint64_t timeUs, uint32_t id, uint8_t dlc = 8) {
    CanFrame frame;
    frame.timeUs = timeUs;
    frame.id = id;
    frame.dlc = dlc;

    for (uint8_t i = 0; i < 8; i++) {
        frame.data[i] = i + 1;
    }

    return frame;
}

uint32_t u32(const uint8_t *data) {
    return data[0] | data[1] << 8 | data[2] << 16 |
           static_cast<uint32_t>(data[3]) << 24;
}

struct Fixture {
    CanFrame storage[kCapacity];
    FrameRing ring{storage, kCapacity};
    FrameStream stream{ring};
    uint8_t out[600] = {};

    size_t build(size_t capacity = 500, uint64_t nowUs = kLater,
                 uint32_t lostEarlier = 0, uint32_t leftOut = 0) {
        return stream.build(out, capacity, lostEarlier, leftOut, nowUs);
    }
    uint32_t sequence() const { return u32(out + 2); }
    uint32_t lost() const { return u32(out + 6); }
};

}  // namespace

void setUp() {}
void tearDown() {}

void ring_keeps_the_newest_frames() {
    Fixture f;

    for (uint32_t i = 0; i < 10; i++) {
        f.ring.push(makeFrame(i, i));
    }

    TEST_ASSERT_EQUAL_UINT64(6, f.ring.oldest());
    TEST_ASSERT_EQUAL_UINT64(10, f.ring.next());

    for (uint64_t i = 6; i < 10; i++) {
        TEST_ASSERT_EQUAL_UINT32(i, f.ring.at(i).id);
    }
}

void full_ring_loses_nothing_until_one_more_comes() {
    Fixture f;
    f.stream.start(false);

    for (uint32_t i = 0; i < kCapacity; i++) {
        f.ring.push(makeFrame(i, i));
    }

    TEST_ASSERT_GREATER_THAN(0, f.build());
    TEST_ASSERT_EQUAL_UINT32(0, f.lost());
    TEST_ASSERT_EQUAL_UINT8(kCapacity, f.out[1]);
    f.ring.push(makeFrame(9, 9));
    f.build();
    TEST_ASSERT_EQUAL_UINT32(1, f.lost());
    TEST_ASSERT_EQUAL_UINT32(1, f.sequence());
}

void stream_counts_lost_frames_of_every_kind() {
    Fixture f;
    f.stream.start(false);

    for (uint32_t i = 0; i < 11; i++) {
        f.ring.push(makeFrame(i, i));
    }

    f.build(500, kLater, 5);
    TEST_ASSERT_EQUAL_UINT32(7, f.stream.lost());
    TEST_ASSERT_EQUAL_UINT32(12, f.lost());
    TEST_ASSERT_EQUAL_UINT32(7, f.sequence());
}

void failed_send_repeats_and_commit_continues() {
    Fixture f;
    f.stream.start(false);
    f.ring.push(makeFrame(1, 0x11));
    f.build();
    TEST_ASSERT_EQUAL_UINT32(0, f.sequence());
    f.build();
    TEST_ASSERT_EQUAL_UINT32(0, f.sequence());
    f.stream.commit();
    TEST_ASSERT_EQUAL(0, f.build());
    f.ring.push(makeFrame(2, 0x22));
    f.build();
    TEST_ASSERT_EQUAL_UINT32(1, f.sequence());
    TEST_ASSERT_EQUAL_UINT8(0x22, f.out[26]);
}

void commit_without_a_packet_does_nothing() {
    Fixture f;
    f.stream.start(false);
    f.ring.push(makeFrame(100, 1));
    TEST_ASSERT_EQUAL(0, f.build(500, 100));
    f.stream.commit();
    TEST_ASSERT_GREATER_THAN(0, f.build());
    TEST_ASSERT_EQUAL_UINT32(0, f.sequence());
}

void history_is_optional() {
    Fixture f;
    f.ring.push(makeFrame(1, 1));
    f.stream.start(false);
    TEST_ASSERT_EQUAL(0, f.build());
    f.stream.start(true);
    TEST_ASSERT_GREATER_THAN(0, f.build());
    f.stream.stop();
    TEST_ASSERT_EQUAL(0, f.build());
}

void clearing_is_not_a_loss() {
    Fixture f;
    f.stream.start(false);

    for (uint32_t i = 0; i < 9; i++) {
        f.ring.push(makeFrame(i, i));
    }

    f.build();
    f.ring.clear();
    f.stream.reset();
    TEST_ASSERT_EQUAL(0, f.build());
    f.ring.push(makeFrame(20, 20));
    f.build();
    TEST_ASSERT_EQUAL_UINT32(0, f.lost());
    TEST_ASSERT_EQUAL_UINT32(9, f.sequence());
}

void waits_for_more_frames_but_not_long() {
    Fixture f;
    f.stream.start(false);
    f.ring.push(makeFrame(1000, 1));
    TEST_ASSERT_EQUAL(0, f.build(500, 1000 + FrameStream::kMaxDelayUs - 1));
    TEST_ASSERT_GREATER_THAN(0, f.build(500, 1000 + FrameStream::kMaxDelayUs));
}

void packets_fit_the_mtu() {
    Fixture f;
    f.stream.start(false);

    for (uint32_t i = 0; i < 4; i++) {
        CanFrame frame = makeFrame(i, 0x1fffffff);
        frame.extended = true;
        f.ring.push(frame);
    }

    // One byte too small for anything
    TEST_ASSERT_EQUAL(0, f.build(FrameStream::kMinPacketSize - 1));
    // Exactly one of the longest frames. It is full, so it doesn't wait.
    TEST_ASSERT_EQUAL(FrameStream::kMinPacketSize,
                      f.build(FrameStream::kMinPacketSize, 0));
    TEST_ASSERT_EQUAL_UINT8(1, f.out[1]);
    TEST_ASSERT_EQUAL(FrameStream::kMinPacketSize,
                      f.build(FrameStream::kMinPacketSize + 14, 0));
    TEST_ASSERT_EQUAL(FrameStream::kMinPacketSize + 15,
                      f.build(FrameStream::kMinPacketSize + 15, 0));
}

void a_long_pause_begins_a_new_packet() {
    Fixture f;
    f.stream.start(false);
    f.ring.push(makeFrame(10, 1));
    f.ring.push(makeFrame(10 + 65535, 2));
    f.ring.push(makeFrame(10 + 65535 + 65536, 3));
    f.build();
    TEST_ASSERT_EQUAL_UINT8(2, f.out[1]);
    f.stream.commit();
    f.build();
    TEST_ASSERT_EQUAL_UINT8(1, f.out[1]);
    TEST_ASSERT_EQUAL_UINT32(10 + 65535 + 65536, u32(f.out + 15));
}

void the_pause_is_counted_from_the_frame_before() {
    Fixture f;
    f.stream.start(false);

    for (uint32_t i = 0; i < 3; i++) {
        f.ring.push(makeFrame(10 + i * 40000, i));
    }

    f.build();
    TEST_ASSERT_EQUAL_UINT8(3, f.out[1]);
}

void starting_again_forgets_old_losses() {
    Fixture f;
    f.stream.start(false);

    for (uint32_t i = 0; i < 9; i++) {
        f.ring.push(makeFrame(i, i));
    }

    f.build();
    TEST_ASSERT_EQUAL_UINT32(5, f.lost());
    f.stream.start(true);
    f.build();
    TEST_ASSERT_EQUAL_UINT32(0, f.lost());
    TEST_ASSERT_EQUAL_UINT32(0, f.stream.lost());
}

void time_continues_after_32_bits() {
    Fixture f;
    f.stream.start(false);
    f.ring.push(makeFrame(0xfffffffeULL, 1));
    f.ring.push(makeFrame(0x100000003ULL, 2));
    f.build();
    TEST_ASSERT_EQUAL_UINT8(2, f.out[1]);
    TEST_ASSERT_EQUAL_UINT32(0xfffffffe, u32(f.out + 15));
    TEST_ASSERT_EQUAL_UINT32(0, u32(f.out + 19));
    // The second record begins after the header and a record of 13 bytes.
    TEST_ASSERT_EQUAL_UINT8(5, f.out[36]);
    TEST_ASSERT_EQUAL_UINT8(0, f.out[37]);
}

void a_packet_has_at_most_255_frames() {
    static CanFrame storage[300];
    FrameRing ring(storage, 300);
    FrameStream stream(ring);
    stream.start(false);

    for (uint32_t i = 0; i < 300; i++) {
        ring.push(makeFrame(i, 1, 0));
    }

    static uint8_t out[4000];
    stream.build(out, sizeof(out), 0, 0, 0);
    TEST_ASSERT_EQUAL_UINT8(255, out[1]);
}

// The header says how all of the frames were filtered.
void another_filter_begins_a_new_packet() {
    Fixture f;
    f.stream.start(false);
    const FilterMode modes[] = {FilterMode::Everything, FilterMode::OnlyListed,
                                FilterMode::OnlyListed,
                                FilterMode::AllExceptListed};

    for (uint32_t i = 0; i < 4; i++) {
        CanFrame frame = makeFrame(i, i);
        frame.filterMode = modes[i];
        f.ring.push(frame);
    }

    for (const uint8_t count : {1, 2}) {
        // It doesn't wait for more, because the packet is complete.
        TEST_ASSERT_GREATER_THAN(0, f.build(500, 4));
        TEST_ASSERT_EQUAL_UINT8(count, f.out[1]);
        TEST_ASSERT_EQUAL_UINT8(count - 1, f.out[14]);
        f.stream.commit();
    }

    TEST_ASSERT_EQUAL(0, f.build(500, 4));
    f.build();
    TEST_ASSERT_EQUAL_UINT8(1, f.out[1]);
    TEST_ASSERT_EQUAL_UINT8(2, f.out[14]);
}

// tools/test_ble2candump.py decodes the same bytes.
void packet_has_the_documented_bytes() {
    Fixture f;
    CanFrame extended = makeFrame(1000258, 0x12345678, 2);
    extended.extended = true;
    CanFrame remote = makeFrame(1000259, 0x7ff, 4);
    remote.remote = true;
    CanFrame sent = makeFrame(1000260, 0x3fe, 15);
    sent.sent = true;
    f.ring.push(makeFrame(1000000, 0x3ff, 1));
    f.ring.push(extended);
    f.ring.push(remote);
    f.ring.push(sent);

    for (uint32_t i = 0; i < 4; i++) {
        f.storage[i].filterMode = FilterMode::AllExceptListed;
    }

    f.stream.start(true);
    const uint8_t expected[] = {
        0xc3, 0x04, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x09,
        0x00, 0x00, 0x00, 0x02, 0x40, 0x42, 0x0f, 0x00, 0x00, 0x00, 0x00,
        0x00,                                                        // header
        0x00, 0x00, 0x01, 0xff, 0x03, 0x01,                          // 3ff
        0x02, 0x01, 0x82, 0x78, 0x56, 0x34, 0x12, 0x01, 0x02,        // 12345678
        0x01, 0x00, 0x44, 0xff, 0x07,                                // 7ff
        0x01, 0x00, 0x2f, 0xfe, 0x03, 1, 2, 3, 4, 5, 6, 7, 8,        // 3fe
    };
    TEST_ASSERT_EQUAL(sizeof(expected), f.build(500, kLater, 7, 9));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, f.out, sizeof(expected));
}

void candump_lines() {
    char line[kCandumpLineSize];
    size_t size = formatCandump(makeFrame(1000001, 0x3f, 2), line);
    TEST_ASSERT_EQUAL_STRING("(0000000001.000001) can0 03F#0102\n", line);
    TEST_ASSERT_EQUAL(strlen(line), size);
    formatCandump(makeFrame(0, 0x3ff, 0), line);
    TEST_ASSERT_EQUAL_STRING("(0000000000.000000) can0 3FF#\n", line);
    CanFrame frame = makeFrame(0x100000000ULL, 0x1f, 4);
    frame.extended = true;
    frame.remote = true;
    formatCandump(frame, line);
    TEST_ASSERT_EQUAL_STRING("(0000004294.967296) can0 0000001F#R4\n", line);
    frame.dlc = 15;
    formatCandump(frame, line);
    TEST_ASSERT_EQUAL_STRING("(0000004294.967296) can0 0000001F#R8_F\n", line);
    // The longest line there can be
    frame = makeFrame(4294967295999999ULL, 0x1fffffff, 15);
    frame.extended = true;
    size = formatCandump(frame, line);
    TEST_ASSERT_EQUAL_STRING(
        "(4294967295.999999) can0 1FFFFFFF#0102030405060708_F\n", line);
    TEST_ASSERT_LESS_THAN(kCandumpLineSize, size);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(ring_keeps_the_newest_frames);
    RUN_TEST(full_ring_loses_nothing_until_one_more_comes);
    RUN_TEST(stream_counts_lost_frames_of_every_kind);
    RUN_TEST(failed_send_repeats_and_commit_continues);
    RUN_TEST(commit_without_a_packet_does_nothing);
    RUN_TEST(history_is_optional);
    RUN_TEST(clearing_is_not_a_loss);
    RUN_TEST(waits_for_more_frames_but_not_long);
    RUN_TEST(packets_fit_the_mtu);
    RUN_TEST(a_long_pause_begins_a_new_packet);
    RUN_TEST(the_pause_is_counted_from_the_frame_before);
    RUN_TEST(starting_again_forgets_old_losses);
    RUN_TEST(time_continues_after_32_bits);
    RUN_TEST(a_packet_has_at_most_255_frames);
    RUN_TEST(another_filter_begins_a_new_packet);
    RUN_TEST(packet_has_the_documented_bytes);
    RUN_TEST(candump_lines);
    return UNITY_END();
}
