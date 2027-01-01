#include "slcan.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace {

// Exactly this many digits. Returns false when one of them isn't a digit.
bool readHex(const char *text, size_t digits, uint32_t &value) {
    value = 0;

    for (size_t i = 0; i < digits; i++) {
        const char c = text[i];
        uint32_t digit;

        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else {
            return false;
        }

        value = value << 4 | digit;
    }

    return true;
}

bool parseFrame(const char *line, CanFrame &frame) {
    frame.extended = line[0] == 'T' || line[0] == 'R';
    frame.remote = line[0] == 'r' || line[0] == 'R';
    const size_t idDigits = frame.extended ? 8 : 3;
    const char *length = line + 1 + idDigits;
    uint32_t dlc;

    // readHex() stops at the end of the line.
    if (!readHex(line + 1, idDigits, frame.id) || !readHex(length, 1, dlc) || dlc > 8 ||
        (!frame.extended && frame.id > 0x7FF)) {
        return false;
    }

    // SavvyCAN sets the highest bit for every ID of this size.
    frame.id &= 0x1FFFFFFF;

    frame.dlc = static_cast<uint8_t>(dlc);
    const char *data = length + 1;

    for (uint8_t i = 0; i < frame.dataLength(); i++, data += 2) {
        uint32_t value;

        if (!readHex(data, 2, value)) {
            return false;
        }

        frame.data[i] = static_cast<uint8_t>(value);
    }

    return *data == '\0';
}

}  // namespace

SlcanCommand parseSlcan(const char *line) {
    using Kind = SlcanCommand::Kind;
    SlcanCommand command;
    const size_t length = strlen(line);

    if (length == 1) {
        switch (line[0]) {
            case 'O':
                command.kind = Kind::Open;
                break;
            case 'L':
                command.kind = Kind::Listen;
                break;
            case 'C':
                command.kind = Kind::Close;
                break;
            case 'V':
                command.kind = Kind::Version;
                break;
            case 'N':
                command.kind = Kind::SerialNumber;
                break;
            case 'F':
                command.kind = Kind::Flags;
        }
    } else if (length == 2 && line[0] == 'S') {
        switch (line[1]) {
            case '0':
                command.bitrateKbit = 10;
                break;
            case '1':
                command.bitrateKbit = 20;
                break;
            case '2':
                command.bitrateKbit = 50;
                break;
            case '3':
                command.bitrateKbit = 100;
                break;
            case '4':
                command.bitrateKbit = 125;
                break;
            case '5':
                command.bitrateKbit = 250;
                break;
            case '6':
                command.bitrateKbit = 500;
                break;
            // Without '7': some programs mean 750 kbit/s with it, and others 800.
            case '8':
                command.bitrateKbit = 1000;
                break;
            // 83.3
            case '9':
                command.bitrateKbit = 83;
        }

        command.kind = Kind::SetBitrate;
    } else if (length == 2 && (line[0] == 'Z' || line[0] == 'M') &&
               (line[1] == '0' || line[1] == '1')) {
        command.kind = line[0] == 'Z' ? Kind::Timestamps : Kind::SetSilent;
        command.on = line[1] == '1';
    } else if (length > 2 && strchr("tTrR", line[0]) != nullptr &&
               parseFrame(line, command.frame)) {
        command.kind = Kind::Send;
    }

    // A bit rate in any other form, such as "s" with the values of registers
    if (command.kind == Kind::Unknown && (line[0] == 'S' || line[0] == 's')) {
        command.kind = Kind::SetBitrate;
    }

    return command;
}

size_t formatSlcan(const CanFrame &frame, bool withTime, char *out) {
    const char kind = frame.extended ? (frame.remote ? 'R' : 'T')
                                     : (frame.remote ? 'r' : 't');
    size_t size = snprintf(out, kSlcanLineSize,
                           frame.extended ? "%c%08" PRIX32 "%u" : "%c%03" PRIX32 "%u",
                           kind, frame.id, frame.dlc > 8 ? 8 : frame.dlc);

    for (uint8_t i = 0; i < frame.dataLength(); i++) {
        size += snprintf(out + size, kSlcanLineSize - size, "%02X", frame.data[i]);
    }

    if (withTime) {
        size += snprintf(out + size, kSlcanLineSize - size, "%04X",
                         static_cast<unsigned>(frame.timeUs / 1000 % 60000));
    }

    out[size++] = '\r';

    return size;
}
