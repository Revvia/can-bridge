#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"
#include "command.h"

// A frame may be sent when everything here is equal. Only the bits in mask are
// compared, so a changing byte can be left open, but it must be done on purpose.
struct AllowedFrame {
    uint32_t id;
    bool extended;
    uint8_t length;
    uint8_t mask[8];
    uint8_t value[8];
};

// Everything that is sent to the bus must pass this. It is closed after a start
// and it closes by itself. Opening it needs an allowlist that isn't empty, a
// press on the device's button and then a command.
class TransmitGate {
public:
    static constexpr uint8_t kMaxSeconds = 60;
    static constexpr uint64_t kButtonValidUs = 15000000;

    TransmitGate(const AllowedFrame *allowed, size_t count)
        : allowed_(allowed), count_(count) {}

    // Pressing the button while the gate is open closes it.
    void buttonPressed(uint64_t nowUs);
    CommandResult arm(uint8_t seconds, uint64_t nowUs);
    void disarm();

    bool armed(uint64_t nowUs) const { return nowUs < openUntilUs_; }
    uint64_t openUntilUs() const { return openUntilUs_; }
    bool permits(const CanFrame &frame, uint64_t nowUs) const;

private:
    const AllowedFrame *allowed_;
    size_t count_;
    uint64_t openUntilUs_ = 0;
    uint64_t buttonUntilUs_ = 0;
};
