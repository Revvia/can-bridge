#include "command.h"

#include "bitrate.h"
#include "transmit_gate.h"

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
            expected = 1;
            break;
        case CommandKind::Start:
            expected = 2;
            break;
        case CommandKind::SetBitrate:
        case CommandKind::SetMode:
            expected = 3;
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
    }

    command = parsed;

    return CommandResult::Ok;
}
