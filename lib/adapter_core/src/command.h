#pragma once

#include <cstddef>
#include <cstdint>

#include "id_filter.h"

// Commands from Bluetooth. The first byte is the kind. Every kind has exactly
// one valid length.
enum class CommandKind : uint8_t {
    Version = 0x01,
    SetBitrate = 0x02,
    Start = 0x03,
    Stop = 0x04,
    Clear = 0x05,
    SetMode = 0x06,
    // The filter for recording. Several ranges don't fit in one command of the
    // smallest MTU, so they come one at a time and are used together at the end.
    RecordAll = 0x07,
    FilterBegin = 0x08,
    FilterAdd = 0x09,
    FilterUse = 0x0a,
};

// The second byte of the answer
enum class CommandResult : uint8_t {
    Ok = 0,
    UnknownCommand = 1,
    BadLength = 2,
    BadValue = 3,
    Busy = 4,
    NothingAllowed = 5,
    NeedsButton = 6,
    RateNotProven = 7,
    BadFilter = 8,
};

struct Command {
    CommandKind kind = CommandKind::Version;
    uint16_t bitrateKbit = 0;      // SetBitrate. 0 means find it.
    bool history = false;          // Start
    bool transmit = false;         // SetMode
    uint8_t seconds = 0;           // SetMode with transmit
    bool allExceptListed = false;  // FilterBegin
    IdRange range;                 // FilterAdd
    uint8_t count = 0;             // FilterUse
};

constexpr size_t kMaxCommandSize = 10;

// Only when this returns Ok, command is filled in.
CommandResult parseCommand(const uint8_t *data, size_t length, Command &command);
