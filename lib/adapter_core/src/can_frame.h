#pragma once

#include <cstdint>

// Which of the received frames are recorded
enum class FilterMode : uint8_t {
    Everything = 0,
    OnlyListed = 1,
    AllExceptListed = 2,
};

// Thousands of these are kept, so it is packed: the flags share one byte.
struct CanFrame {
    uint64_t timeUs = 0;
    uint32_t id = 0;
    // The raw length code. CAN allows 9 to 15, which also mean 8 bytes.
    uint8_t dlc = 0;
    uint8_t data[8] = {};
    // The one in use when this was recorded. With a filter, other frames may be
    // missing.
    FilterMode filterMode = FilterMode::Everything;
    bool extended : 1;
    bool remote : 1;
    // True for a frame that this device sent itself.
    bool sent : 1;
    // True when another program on USB sent it, which doesn't want to see it again
    bool fromSlcan : 1;

    CanFrame() : extended(false), remote(false), sent(false), fromSlcan(false) {}

    // The number of bytes in data that are meaningful
    uint8_t dataLength() const {
        if (remote) {
            return 0;
        }

        return dlc > 8 ? 8 : dlc;
    }
};

// A frame to send, and how long to wait before it
struct FrameToSend {
    CanFrame frame;
    // At least this long after the frame before it was sent
    uint8_t pauseMs = 0;
};

static_assert(sizeof(CanFrame) == 24, "The memory for the frames would grow");
