#include "id_filter.h"

bool IdFilter::add(const IdRange &range) {
    if (size_ == kCapacity || !range.valid()) {
        return false;
    }

    ranges_[size_] = range;
    size_ += 1;

    return true;
}

FilterMode IdFilter::mode() const {
    if (!allExceptListed_) {
        return FilterMode::OnlyListed;
    }

    return size_ > 0 ? FilterMode::AllExceptListed : FilterMode::Everything;
}

bool IdFilter::records(const CanFrame &frame) const {
    return lists(frame) != allExceptListed_;
}

bool IdFilter::lists(const CanFrame &frame) const {
    for (size_t i = 0; i < size_; i++) {
        const IdRange &range = ranges_[i];

        if (frame.extended == range.extended && frame.id >= range.first &&
            frame.id <= range.last) {
            return true;
        }
    }

    return false;
}

void FilterDraft::begin(bool allExceptListed) {
    filter_ = IdFilter(allExceptListed);
    begun_ = true;
}

bool FilterDraft::add(const IdRange &range) {
    begun_ = begun_ && filter_.add(range);

    return begun_;
}

bool FilterDraft::finish(size_t count, IdFilter &filter) {
    const bool complete = begun_ && count == filter_.size() &&
                          (count > 0 || filter_.mode() == FilterMode::Everything);
    begun_ = false;

    if (complete) {
        filter = filter_;
    }

    return complete;
}
