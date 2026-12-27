#pragma once

#include <cstdint>

// Remembers how much of a loss counter was already reported.
class LossReport {
public:
    // total is the counter now. Returns what is new since the last reported().
    uint32_t pending(uint32_t total) {
        // The counter began again.
        if (total < reported_) {
            reported_ = 0;
        }

        return total - reported_;
    }

    void reported(uint32_t total) { reported_ = total; }

private:
    uint32_t reported_ = 0;
};
