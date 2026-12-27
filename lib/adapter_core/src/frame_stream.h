#pragma once

#include <cstddef>
#include <cstdint>

#include "frame_ring.h"

// Packs recorded frames into Bluetooth notifications. docs/protocol.md has the
// format.
class FrameStream {
public:
    // The first byte. Not 1, so that a log that also has status messages, which
    // begin with 1, can be sorted out later. c1 and c2 were drafts that said less
    // about the filter.
    static constexpr uint8_t kFormatVersion = 0xc3;
    static constexpr size_t kHeaderSize = 23;
    static constexpr size_t kMaxRecordSize = 15;
    // With less room than this, not every frame fits and nothing is sent.
    static constexpr size_t kMinPacketSize = kHeaderSize + kMaxRecordSize;
    // A packet that isn't full waits this long for more frames.
    static constexpr uint64_t kMaxDelayUs = 50000;

    explicit FrameStream(const FrameRing &ring) : cursor_(ring) {}

    // With history, begins with the oldest frame that is still in memory.
    void start(bool history);
    void stop();
    bool active() const { return active_; }

    // Call this after clearing the ring.
    void reset();

    // Returns the packet's size, or 0 when there is nothing to send yet. The
    // same frames come again until commit(), so a failed send loses nothing.
    // lostEarlier counts frames that never reached the ring, and leftOut those
    // that the ID filter didn't want.
    size_t build(uint8_t *out, size_t capacity, uint32_t lostEarlier,
                 uint32_t leftOut, uint64_t nowUs);
    void commit();

    uint32_t lost() const { return cursor_.lost(); }

private:
    FrameCursor cursor_;
    bool active_ = false;
    uint32_t built_ = 0;
};
