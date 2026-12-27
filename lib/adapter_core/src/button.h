#pragma once

#include <cstdint>

// Tells short, long and very long presses apart. A contact bounces, so a change
// only counts after it was stable for a while. A button that is held during the
// start is ignored until it is released.
class Button {
public:
    enum class Press : uint8_t {
        None,
        Short,     // Reported when it is released
        Long,      // Reported when it is released
        VeryLong,  // Reported while it is still held
    };

    static constexpr uint64_t kStableUs = 30000;
    // Between a short and a long press is a gap that does nothing.
    static constexpr uint64_t kShortUs = 1000000;
    static constexpr uint64_t kLongUs = 3000000;
    static constexpr uint64_t kVeryLongUs = 10000000;

    Press update(bool down, uint64_t nowUs) {
        if (down != candidate_) {
            candidate_ = down;
            sinceUs_ = nowUs;
        }

        const bool changed =
            candidate_ != stable_ && nowUs - sinceUs_ >= kStableUs;

        if (changed) {
            stable_ = candidate_;
        }

        if (changed && stable_) {
            timing_ = true;
            pressedUs_ = sinceUs_;
            heldUs_ = 0;
        }

        if (!timing_) {
            return Press::None;
        }

        // While it is released, sinceUs_ is the time of that.
        heldUs_ = (candidate_ ? nowUs : sinceUs_) - pressedUs_;

        if (heldUs_ >= kVeryLongUs) {
            timing_ = false;
            return Press::VeryLong;
        }

        if (stable_) {
            return Press::None;
        }

        timing_ = false;

        if (heldUs_ >= kLongUs) {
            return Press::Long;
        }

        return heldUs_ < kShortUs ? Press::Short : Press::None;
    }

    // Releasing it now would be a long press.
    bool heldLong() const { return timing_ && heldUs_ >= kLongUs; }

private:
    bool candidate_ = true;
    bool stable_ = true;
    bool timing_ = false;
    uint64_t sinceUs_ = 0;
    uint64_t pressedUs_ = 0;
    uint64_t heldUs_ = 0;
};
