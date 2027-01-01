#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"

// The serial protocol that many CAN programs know, called slcan or LAWICEL.
// docs/protocol.md has the list.
struct SlcanCommand {
    enum class Kind : uint8_t {
        Unknown,
        SetBitrate,
        Open,
        // Opens only for listening
        Listen,
        // Whether Open only listens too
        SetSilent,
        Close,
        Send,
        Version,
        SerialNumber,
        Flags,
        Timestamps,
    };

    Kind kind = Kind::Unknown;
    uint16_t bitrateKbit = 0;  // SetBitrate, 0 when this has no such bit rate
    bool on = false;           // Timestamps, SetSilent
    CanFrame frame;            // Send
};

SlcanCommand parseSlcan(const char *line);

// The answers to every command
constexpr char kSlcanOk = '\r';
constexpr char kSlcanFailed = '\a';

// The bits in the answer to Flags
constexpr uint8_t kSlcanSendFull = 0x02;
constexpr uint8_t kSlcanLost = 0x08;
constexpr uint8_t kSlcanBusError = 0x80;

// "T", 8 digits for the ID, the length, 8 bytes, 4 digits for the time, and the end
constexpr size_t kSlcanLineSize = 32;

// out must have room for kSlcanLineSize. Returns the length. The time is the milliseconds
// of the current minute.
size_t formatSlcan(const CanFrame &frame, bool withTime, char *out);
