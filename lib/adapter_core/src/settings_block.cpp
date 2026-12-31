#include "settings_block.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr size_t kCrcAt = kBlockStart + kSettingsSize;

bool hasSettings(const uint8_t *settings) {
    return std::any_of(settings, settings + kSettingsSize,
                       [](uint8_t value) { return value != 0; });
}

}  // namespace

uint16_t crc16(const uint8_t *data, size_t size) {
    uint16_t crc = 0;

    for (size_t i = 0; i < size; i++) {
        crc ^= static_cast<uint16_t>(data[i] << 8);

        for (int bit = 0; bit < 8; bit++) {
            crc = static_cast<uint16_t>((crc & 0x8000) ? (crc << 1) ^ 0x1021
                                                       : crc << 1);
        }
    }

    return crc;
}

bool looksLikeCommand(const uint8_t *frame) {
    return frame[1] == 0x55 && frame[2] == 0xaa && frame[3] == 0xaa;
}

bool encodeBlock(const uint8_t (&settings)[kSettingsSize],
                 uint8_t (&block)[kBlockSize]) {
    if (!hasSettings(settings)) {
        return false;
    }

    constexpr uint8_t start[kBlockStart] = {0x07, 0x55, 0xaa, 0xaa, 0, 0xaa,
                                            0,    0,    0x37, 0x5a, 0, 0};
    const uint16_t crc = crc16(settings, kSettingsSize);
    memset(block, 0, kBlockSize);
    memcpy(block, start, kBlockStart);
    memcpy(block + kBlockStart, settings, kSettingsSize);
    block[kCrcAt] = static_cast<uint8_t>(crc);
    block[kCrcAt + 1] = static_cast<uint8_t>(crc >> 8);

    // If the controller missed the first frame, it would take these as commands.
    for (size_t i = 8; i < kBlockSize; i += 8) {
        if (looksLikeCommand(block + i)) {
            return false;
        }
    }

    return true;
}

bool isBlock(const uint8_t (&block)[kBlockSize]) {
    const uint8_t *settings = block + kBlockStart;
    const uint16_t crc = crc16(settings, kSettingsSize);

    return block[8] == 0x37 && block[9] == 0x5a && hasSettings(settings) &&
           block[kCrcAt] == (crc & 0xff) && block[kCrcAt + 1] == crc >> 8;
}
