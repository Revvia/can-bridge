#include "command.h"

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
            expected = 1;
            break;
        case CommandKind::Start:
        case CommandKind::FilterBegin:
        case CommandKind::FilterUse:
            expected = 2;
            break;
        case CommandKind::SetBitrate:
        case CommandKind::SetMode:
            expected = 3;
            break;
        case CommandKind::FilterAdd:
            expected = 10;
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
        const uint8_t longest = data[1] == 1 ? TransmitGate::kMaxSeconds : 0;
        const uint8_t shortest = data[1] == 1 ? 1 : 0;

        if (data[1] > 1 || data[2] < shortest || data[2] > longest) {
            return CommandResult::BadValue;
        }

        parsed.transmit = data[1] == 1;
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
    }

    command = parsed;

    return CommandResult::Ok;
}
