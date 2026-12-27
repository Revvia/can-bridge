#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"

// Keeps the newest frames. Every frame has a sequence number that never
// restarts, so a reader always knows how many it missed. The writer never waits
// for readers. Not thread safe: the caller locks.
class FrameRing {
public:
    FrameRing(CanFrame *storage, size_t capacity)
        : storage_(storage), capacity_(capacity) {}

    void push(const CanFrame &frame) {
        storage_[next_ % capacity_] = frame;
        next_ += 1;

        if (next_ - oldest_ > capacity_) {
            oldest_ = next_ - capacity_;
        }
    }

    // Forgets the frames. The sequence numbers continue.
    void clear() { oldest_ = next_; }

    // Only for sequence numbers from oldest() up to, not including, next()
    const CanFrame &at(uint64_t sequence) const {
        return storage_[sequence % capacity_];
    }

    uint64_t oldest() const { return oldest_; }
    uint64_t next() const { return next_; }

private:
    CanFrame *storage_;
    size_t capacity_;
    uint64_t oldest_ = 0;
    uint64_t next_ = 0;
};

// One reader's place in a ring. Counts the frames that were overwritten before
// this reader got to them.
class FrameCursor {
public:
    explicit FrameCursor(const FrameRing &ring) : ring_(ring) {}

    void skipToEnd() { position_ = ring_.next(); }
    void rewind() { position_ = ring_.oldest(); }
    void resetLost() { lost_ = 0; }

    // Call this before reading. Afterwards position() is safe to read, unless
    // it is equal to end().
    void catchUp() {
        if (position_ < ring_.oldest()) {
            lost_ += static_cast<uint32_t>(ring_.oldest() - position_);
            position_ = ring_.oldest();
        }
    }

    void advance(uint32_t count) { position_ += count; }
    uint64_t position() const { return position_; }
    uint64_t end() const { return ring_.next(); }
    uint32_t lost() const { return lost_; }
    const FrameRing &ring() const { return ring_; }

private:
    const FrameRing &ring_;
    uint64_t position_ = 0;
    uint32_t lost_ = 0;
};
