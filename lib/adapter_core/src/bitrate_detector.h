#pragma once

#include <cstdint>

// Finds the bit rate by listening at each one in turn. A wrong one gives errors
// and no frames. This only decides; the caller opens the bus.
class BitrateDetector {
public:
    enum class Action {
        Wait,
        TryNext,  // Open the bus at bitrate()
        Found,    // bitrate() is right
        GaveUp,   // Nothing heard. bitrate() is the one from before.
    };

    static constexpr uint64_t kListenUs = 750000;
    static constexpr int kRounds = 3;
    static constexpr uint32_t kFramesNeeded = 3;

    // Open the bus at bitrate() after this. During a search it begins again, and
    // the rate to go back to stays the first one.
    void start(uint16_t currentKbit, uint64_t nowUs);
    void stop() { active_ = false; }

    // The counts are since the bus was opened at bitrate().
    Action update(uint32_t frames, uint32_t errors, uint64_t nowUs);

    bool active() const { return active_; }
    uint16_t bitrate() const { return bitrate_; }

private:
    bool active_ = false;
    int step_ = 0;
    uint16_t bitrate_ = 0;
    uint16_t before_ = 0;
    uint64_t sinceUs_ = 0;
};
