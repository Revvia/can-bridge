#pragma once

#include <cstdint>

struct CanFrame {
    uint64_t timeUs = 0;
    uint32_t id = 0;
    bool extended = false;
    bool remote = false;
    // True for a frame that this device sent itself.
    bool sent = false;
    // True when an ID filter was in use, so that other frames may be missing.
    bool filtered = false;
    // The raw length code. CAN allows 9 to 15, which also mean 8 bytes.
    uint8_t dlc = 0;
    uint8_t data[8] = {};

    // The number of bytes in data that are meaningful
    uint8_t dataLength() const {
        if (remote) {
            return 0;
        }

        return dlc > 8 ? 8 : dlc;
    }
};
