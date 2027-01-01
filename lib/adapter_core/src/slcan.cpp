#include "slcan.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>

SlcanCommand parseSlcan(const char *line) {
    using Kind = SlcanCommand::Kind;
    SlcanCommand command;
    const size_t length = strlen(line);

    if (length == 1) {
        switch (line[0]) {
            // Many programs only know "O". It listens like "L": see docs/safety.md.
            case 'O':
            case 'L':
                command.kind = Kind::Open;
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
            case '4':
                command.bitrateKbit = 125;
                break;
            case '5':
                command.bitrateKbit = 250;
                break;
            case '6':
                command.bitrateKbit = 500;
                break;
            case '8':
                command.bitrateKbit = 1000;
        }

        command.kind = command.bitrateKbit > 0 ? Kind::SetBitrate : Kind::Unknown;
    } else if (length == 2 && line[0] == 'Z' && (line[1] == '0' || line[1] == '1')) {
        command.kind = Kind::Timestamps;
        command.on = line[1] == '1';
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
