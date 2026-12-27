#pragma once

#include <cstddef>
#include <cstdint>

// Commands from Bluetooth. The first byte is the kind. Every kind has exactly
// one valid length.
enum class CommandKind : uint8_t {
    Version = 0x01,
    SetBitrate = 0x02,
    Start = 0x03,
    Stop = 0x04,
    Clear = 0x05,
    SetMode = 0x06,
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
};

struct Command {
    CommandKind kind = CommandKind::Version;
    uint16_t bitrateKbit = 0;  // SetBitrate. 0 means find it.
    bool history = false;      // Start
    bool transmit = false;     // SetMode
    uint8_t seconds = 0;       // SetMode with transmit
};

constexpr size_t kMaxCommandSize = 3;

// Only when this returns Ok, command is filled in.
CommandResult parseCommand(const uint8_t *data, size_t length, Command &command);
