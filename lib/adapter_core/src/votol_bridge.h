#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"

// Will translate between the 24-byte serial messages of the VOTOL software and
// CAN frames. How they map has not been measured, so version 1 translates
// nothing: it only recognizes valid messages. Nothing in the firmware uses this
// yet. Frames from here must still pass the TransmitGate.
class VotolBridge {
public:
    static constexpr size_t kMessageSize = 24;
    // Enough for 24 bytes. The real number is not known.
    static constexpr size_t kMaxFrames = 8;

    enum class Result {
        Ok,
        BadMessage,
        NotMapped,
    };

    // A message for the controller to the frames that carry it. Sets count.
    static Result toFrames(const uint8_t *message, size_t length,
                           CanFrame (&frames)[kMaxFrames], size_t &count);

    // Call this for every received frame. Returns Ok when it completed a
    // message from the controller.
    Result fromFrame(const CanFrame &frame, uint8_t (&message)[kMessageSize]);
};
