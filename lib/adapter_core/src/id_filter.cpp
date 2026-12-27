#include "id_filter.h"

bool IdFilter::add(const IdRange &range) {
    if (size_ == kCapacity || !range.valid()) {
        return false;
    }

    ranges_[size_] = range;
    size_ += 1;

    return true;
}

bool IdFilter::records(const CanFrame &frame) const {
    if (!active()) {
        return true;
    }

    for (size_t i = 0; i < size_; i++) {
        const IdRange &range = ranges_[i];

        if (frame.extended == range.extended && frame.id >= range.first &&
            frame.id <= range.last) {
            return true;
        }
    }

    return false;
}

void FilterDraft::begin() {
    filter_ = IdFilter();
    begun_ = true;
}

bool FilterDraft::add(const IdRange &range) {
    begun_ = begun_ && filter_.add(range);

    return begun_;
}

bool FilterDraft::finish(size_t count, IdFilter &filter) {
    const bool complete = begun_ && count > 0 && count == filter_.size();
    begun_ = false;

    if (complete) {
        filter = filter_;
    }

    return complete;
}
