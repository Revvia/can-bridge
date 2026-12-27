#pragma once

#include <cstdint>

// Knows whether the bit rate was just proven right by listening. A controller
// that may send answers a wrong bit rate with error frames, which disturb
// everyone else. So the bus is only opened for sending with this proof.
class RateProof {
public:
    static constexpr uint32_t kFramesNeeded = 50;
    static constexpr uint64_t kMaxAgeUs = 1000000;

    // Call this whenever the bus is opened.
    void reset() { *this = RateProof(); }

    // The counts are since the bus was opened.
    void update(uint32_t frames, uint32_t errors, uint64_t nowUs) {
        if (errors != errors_) {
            // Only frames after the last error count.
            errors_ = errors;
            framesAtError_ = frames;
        }

        if (frames != frames_) {
            frames_ = frames;
            lastFrameUs_ = nowUs;
        }
    }

    bool valid(uint64_t nowUs) const {
        return frames_ - framesAtError_ >= kFramesNeeded &&
               nowUs - lastFrameUs_ < kMaxAgeUs;
    }

private:
    uint32_t frames_ = 0;
    uint32_t errors_ = 0;
    uint32_t framesAtError_ = 0;
    uint64_t lastFrameUs_ = 0;
};
