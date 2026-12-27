#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"

constexpr uint32_t kLargestStandardId = 0x7ff;
constexpr uint32_t kLargestExtendedId = 0x1fffffff;

// Standard and extended IDs are separate, also when their numbers are equal.
struct IdRange {
    uint32_t first = 0;
    uint32_t last = 0;
    bool extended = false;

    bool valid() const {
        return first <= last &&
               last <= (extended ? kLargestExtendedId : kLargestStandardId);
    }
};

// Chooses which received frames are recorded. An empty one records everything.
// This has nothing to do with sending: what may be sent is up to TransmitGate.
class IdFilter {
public:
    static constexpr size_t kCapacity = 16;

    // Returns false and changes nothing when it is full or the range is not valid.
    bool add(const IdRange &range);
    bool active() const { return size_ > 0; }
    size_t size() const { return size_; }
    bool records(const CanFrame &frame) const;

private:
    IdRange ranges_[kCapacity];
    size_t size_ = 0;
};

// A filter that doesn't fit in one command. It is collected here, and nothing of
// it has an effect until all of it is there.
class FilterDraft {
public:
    void begin();
    void cancel() { begun_ = false; }
    // These return false when it wasn't begun. A range that can't be added cancels
    // everything, so that a filter with a hole can't be used by accident.
    bool add(const IdRange &range);
    // count is how many ranges the client thinks it has added. When that is right,
    // fills in filter and ends the draft. When not, cancels it.
    bool finish(size_t count, IdFilter &filter);

private:
    IdFilter filter_;
    bool begun_ = false;
};
