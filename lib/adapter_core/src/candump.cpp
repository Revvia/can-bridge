#include "candump.h"

#include <cinttypes>
#include <cstdio>

size_t formatCandump(const CanFrame &frame, char *out) {
    const auto seconds = static_cast<uint32_t>(frame.timeUs / 1000000);
    const auto micros = static_cast<uint32_t>(frame.timeUs % 1000000);
    int size = snprintf(out, kCandumpLineSize,
                        frame.extended ? "(%010" PRIu32 ".%06" PRIu32 ") can0 %08" PRIX32 "#"
                                       : "(%010" PRIu32 ".%06" PRIu32 ") can0 %03" PRIX32 "#",
                        seconds, micros, frame.id);
    const auto append = [&](const char *format, unsigned value) {
        size += snprintf(out + size, kCandumpLineSize - size, format, value);
    };

    if (frame.remote) {
        out[size++] = 'R';

        if (frame.dlc > 0) {
            append("%u", frame.dlc > 8 ? 8 : frame.dlc);
        }
    }

    for (uint8_t i = 0; i < frame.dataLength(); i++) {
        append("%02X", frame.data[i]);
    }

    if (frame.dlc > 8) {
        append("_%X", frame.dlc & 0x0f);
    }

    out[size++] = '\n';
    out[size] = '\0';

    return size;
}
