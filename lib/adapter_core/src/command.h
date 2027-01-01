#pragma once

#include <cstddef>
#include <cstdint>

#include "id_filter.h"
#include "settings_block.h"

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
    // For a Votol controller. Their answer comes when the controller has answered.
    ReadSettings = 0x10,
    ReadLive = 0x11,
    WriteSettings = 0x12,
    Restart = 0x13,
};

// The controller has to answer these.
constexpr bool isForController(CommandKind kind) {
    return kind == CommandKind::ReadSettings || kind == CommandKind::ReadLive ||
           kind == CommandKind::WriteSettings || kind == CommandKind::Restart;
}

// These change what the controller has or does.
constexpr bool changesController(CommandKind kind) {
    return kind == CommandKind::WriteSettings || kind == CommandKind::Restart;
}

// The second byte of the answer
enum class CommandResult : uint8_t {
    Ok = 0,
    UnknownCommand = 1,
    BadLength = 2,
    BadValue = 3,
    Busy = 4,
    // 5 was "nothing may be sent" in version 1. Never use it for something else.
    // A command has to allow it first.
    NotAllowed = 6,
    RateNotProven = 7,
    BadFilter = 8,
    // Only for commands to the controller
    NotAnswered = 9,
    Damaged = 10,
    Refused = 11,
    ReadFirst = 12,
    OtherAdapter = 13,
    NotSent = 14,
    MtuTooSmall = 15,
    // Too many errors on the bus. Nothing is sent anymore on this connection.
    BusFailed = 16,
    // Another program uses the adapter, over USB or Bluetooth.
    InUse = 17,
};

// What SetMode allows
enum class Permission : uint8_t { None = 0, Write = 1, Read = 2 };

struct Command {
    CommandKind kind = CommandKind::Version;
    uint16_t bitrateKbit = 0;      // SetBitrate. 0 means find it.
    bool history = false;          // Start
    Permission permission = Permission::None;  // SetMode
    uint8_t seconds = 0;           // SetMode with Write
    bool allExceptListed = false;  // FilterBegin
    IdRange range;                 // FilterAdd
    uint8_t count = 0;             // FilterUse
    uint8_t liveKind = 0;          // ReadLive
    uint8_t settings[kSettingsSize] = {};  // WriteSettings
};

// The one that writes settings: they and their checksum
constexpr size_t kMaxCommandSize = 1 + kSettingsSize + 2;

// Only when this returns Ok, command is filled in.
CommandResult parseCommand(const uint8_t *data, size_t length, Command &command);
