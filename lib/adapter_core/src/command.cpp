#include "command.h"

#include <cstring>

#include "bitrate.h"
#include "transmit_gate.h"

namespace {

uint32_t readU32(const uint8_t *data) {
    return data[0] | (data[1] << 8) | (data[2] << 16) |
           (static_cast<uint32_t>(data[3]) << 24);
}

}  // namespace

CommandResult parseCommand(const uint8_t *data, size_t length,
                           Command &command) {
    if (length == 0) {
        return CommandResult::BadLength;
    }

    Command parsed;
    parsed.kind = static_cast<CommandKind>(data[0]);
    size_t expected = 0;

    switch (parsed.kind) {
        case CommandKind::Version:
        case CommandKind::Stop:
        case CommandKind::Clear:
        case CommandKind::RecordAll:
        case CommandKind::ReadSettings:
        case CommandKind::Restart:
            expected = 1;
            break;
        case CommandKind::Start:
        case CommandKind::FilterBegin:
        case CommandKind::FilterUse:
        case CommandKind::ReadLive:
            expected = 2;
            break;
        case CommandKind::SetBitrate:
        case CommandKind::SetMode:
            expected = 3;
            break;
        case CommandKind::FilterAdd:
            expected = 10;
            break;
        case CommandKind::WriteSettings:
            expected = kMaxCommandSize;
            break;
        default:
            return CommandResult::UnknownCommand;
    }

    if (length != expected) {
        return CommandResult::BadLength;
    }

    if (parsed.kind == CommandKind::SetBitrate) {
        parsed.bitrateKbit = static_cast<uint16_t>(data[1] | (data[2] << 8));

        if (parsed.bitrateKbit != 0 && !isBitrate(parsed.bitrateKbit)) {
            return CommandResult::BadValue;
        }
    } else if (parsed.kind == CommandKind::Start) {
        if (data[1] > 1) {
            return CommandResult::BadValue;
        }

        parsed.history = data[1] == 1;
    } else if (parsed.kind == CommandKind::SetMode) {
        const bool write = data[1] == static_cast<uint8_t>(Permission::Write);
        const uint8_t longest = write ? TransmitGate::kMaxSeconds : 0;
        const uint8_t shortest = write ? 1 : 0;

        if (data[1] > 2 || data[2] < shortest || data[2] > longest) {
            return CommandResult::BadValue;
        }

        parsed.permission = static_cast<Permission>(data[1]);
        parsed.seconds = data[2];
    } else if (parsed.kind == CommandKind::FilterBegin) {
        if (data[1] > 1) {
            return CommandResult::BadValue;
        }

        parsed.allExceptListed = data[1] == 1;
    } else if (parsed.kind == CommandKind::FilterAdd) {
        parsed.range.extended = data[1] == 1;
        parsed.range.first = readU32(data + 2);
        parsed.range.last = readU32(data + 6);

        if (data[1] > 1 || !parsed.range.valid()) {
            return CommandResult::BadValue;
        }
    } else if (parsed.kind == CommandKind::FilterUse) {
        parsed.count = data[1];
    } else if (parsed.kind == CommandKind::ReadLive) {
        // The battery, or the current or the voltage of the motor's axes. Other bits
        // would be for remote control.
        if (data[1] != 0x00 && data[1] != 0x08 && data[1] != 0x10) {
            return CommandResult::BadValue;
        }

        parsed.liveKind = data[1];
    } else if (parsed.kind == CommandKind::WriteSettings) {
        const uint8_t *settings = data + 1;
        const uint8_t *crc = settings + kSettingsSize;

        if (crc16(settings, kSettingsSize) != (crc[0] | (crc[1] << 8))) {
            return CommandResult::BadValue;
        }

        memcpy(parsed.settings, settings, kSettingsSize);
    }

    command = parsed;

    return CommandResult::Ok;
}
