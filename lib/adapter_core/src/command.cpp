#include "command.h"

#include <algorithm>

#include "bitrate.h"

namespace {

uint32_t readU32(const uint8_t *data) {
    return data[0] | (data[1] << 8) | (data[2] << 16) |
           (static_cast<uint32_t>(data[3]) << 24);
}

// Each is its pause, then the flags, the ID and the data as in the packets with frames.
CommandResult parseFrames(const uint8_t *data, size_t length, Command &command) {
    if (length == 0 || length >= kMaxCommandSize) {
        return CommandResult::BadLength;
    }

    while (length > 0) {
        if (command.count == kMaxFramesToSend || length < 2) {
            return CommandResult::BadLength;
        }

        FrameToSend &next = command.frames[command.count++];
        CanFrame &frame = next.frame;
        const uint8_t flags = data[1];
        next.pauseMs = data[0];
        frame.extended = (flags & 0x80) != 0;
        frame.remote = (flags & 0x40) != 0;
        frame.dlc = flags & 0x0f;

        if ((flags & 0x30) != 0) {
            return CommandResult::BadValue;
        }

        const size_t idSize = frame.extended ? 4 : 2;
        const size_t size = 2 + idSize + frame.dataLength();

        if (length < size) {
            return CommandResult::BadLength;
        }

        frame.id = frame.extended ? readU32(data + 2) : data[2] | (data[3] << 8);

        if (frame.id > (frame.extended ? kLargestExtendedId : kLargestStandardId)) {
            return CommandResult::BadValue;
        }

        std::copy_n(data + 2 + idSize, frame.dataLength(), frame.data);
        data += size;
        length -= size;
    }

    return CommandResult::Ok;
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
        case CommandKind::SetMode:
            expected = 2;
            break;
        case CommandKind::SetBitrate:
            expected = 3;
            break;
        case CommandKind::FilterAdd:
            expected = 10;
            break;
        case CommandKind::Send: {
            const CommandResult result = parseFrames(data + 1, length - 1, parsed);

            if (result == CommandResult::Ok) {
                command = parsed;
            }

            return result;
        }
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
        if (data[1] > 1) {
            return CommandResult::BadValue;
        }

        parsed.maySend = data[1] == 1;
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
