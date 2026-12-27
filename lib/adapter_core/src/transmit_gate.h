#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"
#include "command.h"

// A frame may be sent when everything here is equal to it. A bit of the data that
// may have any value must be marked in open. Without a mark it must match, so a
// forgotten field permits less and not more.
struct AllowedFrame {
    uint32_t id;
    bool extended;
    uint8_t length;
    uint8_t value[8];
    uint8_t open[8];
};

// Everything that is sent to the bus must pass this. It is closed after a start
// and it closes by itself. Opening it needs an allowlist that isn't empty, a press
// on the device's button while a client is connected, and then a command from that
// same client.
//
// Clients are numbered. A number is never used again, and 0 means that no
// trusted client is connected.
class TransmitGate {
public:
    static constexpr uint8_t kMaxSeconds = 60;
    static constexpr uint64_t kButtonValidUs = 15000000;

    TransmitGate(const AllowedFrame *allowed, size_t count)
        : allowed_(allowed), count_(count) {}

    // Closes the gate when it is a different one.
    void setClient(uint32_t client);
    // Pressing the button while the gate is open closes it.
    void buttonPressed(uint64_t nowUs);
    // rateProven is whether the bit rate was just found to be right.
    CommandResult arm(uint32_t client, uint8_t seconds, bool rateProven,
                      uint64_t nowUs);
    void disarm();

    bool armed(uint64_t nowUs) const { return nowUs < openUntilUs_; }
    uint64_t openUntilUs() const { return openUntilUs_; }
    bool permits(const CanFrame &frame, uint64_t nowUs) const;

private:
    const AllowedFrame *allowed_;
    size_t count_;
    uint32_t client_ = 0;
    uint64_t openUntilUs_ = 0;
    uint64_t buttonUntilUs_ = 0;
};
