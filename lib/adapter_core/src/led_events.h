#pragma once

#include <cstdint>

#include "led_patterns.h"

struct BusCounts {
    uint32_t received = 0;
    uint32_t sent = 0;
    // Everything that went wrong on the bus
    uint32_t problems = 0;
    bool detecting = false;
};

// Turns counters into events for the LED. Only a counter that grew is an event:
// clearing them sets them back to 0, and then nothing happened on the bus.
class LedEvents {
public:
    void update(const BusCounts &counts, LedPatterns &led, uint64_t nowUs) {
        if (counts.received > last_.received) {
            led.received(nowUs);
        }

        if (counts.sent > last_.sent) {
            led.sent(nowUs);
        }

        // Trying other bit rates gives errors that mean nothing. The last of them
        // are counted together with the end of the search.
        if (counts.problems > last_.problems && !counts.detecting &&
            !last_.detecting) {
            led.busError(nowUs);
        }

        last_ = counts;
    }

private:
    BusCounts last_;
};
