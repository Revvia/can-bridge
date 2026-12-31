#include "led_patterns.h"

namespace {

constexpr uint8_t kFull = LedPatterns::kBrightness;
constexpr Color kOff = {0, 0, 0};
constexpr Color kBlue = {0, 0, kFull};
constexpr Color kGreen = {0, kFull, 0};
constexpr Color kRed = {kFull, 0, 0};
constexpr Color kOrange = {kFull, kFull / 3, 0};
constexpr Color kCyan = {0, kFull * 2 / 3, kFull * 2 / 3};
constexpr Color kWhite = {kFull * 2 / 3, kFull * 2 / 3, kFull * 2 / 3};
constexpr Color kPurple = {kFull * 2 / 3, 0, kFull};

// A number of short blinks and then a pause. All in milliseconds.
bool blinks(uint32_t nowMs, uint32_t count, uint32_t periodMs) {
    const uint32_t phase = nowMs % periodMs;

    return phase < count * 200 && phase % 200 < 100;
}

// Two seconds of slowly brighter and darker blue, then one second of dark. While
// frames arrive, there is a green blink in the dark part.
Color waiting(uint32_t nowMs, bool receiving) {
    const uint32_t phase = nowMs % 3000;

    if (phase < 2000) {
        const uint32_t level = phase < 1000 ? phase : 2000 - phase;

        return {0, 0, static_cast<uint8_t>(kFull * level / 1000)};
    }

    return receiving && phase >= 2400 && phase < 2600 ? kGreen : kOff;
}

}  // namespace

void LedPatterns::sent(uint64_t nowUs) {
    // Begins a new flash only after the last one and its gap.
    if (nowUs >= sentUntilUs_ + kSentGapUs) {
        sentUntilUs_ = nowUs + kSentUs;
    }
}

Color LedPatterns::at(uint64_t nowUs) const {
    // 3000 is a multiple of every period here, so nothing jumps.
    const auto nowMs = static_cast<uint32_t>(nowUs / 1000 % 3000);

    if (nowUs < sentUntilUs_) {
        return kOrange;
    }

    // Dark between two flashes, so that they can be told apart
    if (sentUntilUs_ > 0 && nowUs < sentUntilUs_ + kSentGapUs) {
        return kOff;
    }

    // Answers to the button come before everything that only reports.
    if (nowUs < deletedUntilUs_) {
        return kWhite;
    }

    if (nowUs < pairedUntilUs_) {
        return kGreen;
    }

    if (pairing_) {
        return nowMs % 1000 < 500 ? kCyan : kOff;
    }

    if (broken_) {
        return nowMs % 1500 < 1000 ? kRed : kOff;
    }

    if (nowUs < errorUntilUs_) {
        return blinks(nowMs, 3, 1500) ? kRed : kOff;
    }

    if (mayWrite_) {
        return blinks(nowMs, 2, 1000) ? kPurple : kOff;
    }

    const bool receiving = nowUs < receivingUntilUs_;

    if (!connected_) {
        return waiting(nowMs, receiving);
    }

    if (receiving) {
        return nowMs % 250 < 125 ? kGreen : kOff;
    }

    return kBlue;
}
