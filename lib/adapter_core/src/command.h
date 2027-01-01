#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"
#include "id_filter.h"

// Commands from Bluetooth or USB. The first byte is the kind. Every kind has exactly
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
    // 10 to 13 were for one kind of device in version 2. Never use them for something else.
    // The answer comes when the frames are on the bus.
    Send = 0x14,
};

// The second byte of the answer
enum class CommandResult : uint8_t {
    Ok = 0,
    UnknownCommand = 1,
    BadLength = 2,
    BadValue = 3,
    Busy = 4,
    // 5, 7, 9 to 13 and 15 were used before version 3. Never use them for something else.
    // SetMode has to allow it first.
    NotAllowed = 6,
    BadFilter = 8,
    // Not all of the frames got onto the bus.
    NotSent = 14,
    // The same, or none of them, because of too many errors on the bus
    BusFailed = 16,
    // Another program uses the adapter, over USB or Bluetooth.
    InUse = 17,
};

// For one Send
constexpr size_t kMaxFramesToSend = 20;

struct Command {
    CommandKind kind = CommandKind::Version;
    uint16_t bitrateKbit = 0;      // SetBitrate. 0 means find it.
    bool history = false;          // Start
    bool maySend = false;          // SetMode
    bool allExceptListed = false;  // FilterBegin
    IdRange range;                 // FilterAdd
    uint8_t count = 0;             // FilterUse and Send
    FrameToSend frames[kMaxFramesToSend];  // Send
};

// What fits into one write with the most common large MTU, 247
constexpr size_t kMaxCommandSize = 244;

// Only when this returns Ok, command is filled in.
CommandResult parseCommand(const uint8_t *data, size_t length, Command &command);
