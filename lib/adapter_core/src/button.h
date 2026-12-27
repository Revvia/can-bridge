#pragma once

#include <cstdint>

// Reports each press once. A contact bounces, so a change only counts after it
// was stable for a while. A button that is held during the start is ignored.
class Button {
public:
    static constexpr uint64_t kStableUs = 30000;

    // Returns true at the moment of a press.
    bool update(bool down, uint64_t nowUs) {
        if (down != candidate_) {
            candidate_ = down;
            sinceUs_ = nowUs;
        }

        if (candidate_ == stable_ || nowUs - sinceUs_ < kStableUs) {
            return false;
        }

        stable_ = candidate_;

        return stable_;
    }

private:
    bool candidate_ = true;
    bool stable_ = true;
    uint64_t sinceUs_ = 0;
};
