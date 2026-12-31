#include "settings_block.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint8_t kMark[3] = {0x55, 0xaa, 0xaa};
// Before the settings
constexpr size_t kBlockMarkAt = 8;
constexpr uint8_t kBlockMark[2] = {0x37, 0x5a};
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

void startMessage(uint8_t first, uint8_t *frame) {
    memset(frame, 0, 8);
    frame[0] = first;
    memcpy(frame + 1, kMark, sizeof(kMark));
}

bool looksLikeCommand(const uint8_t *frame) {
    return memcmp(frame + 1, kMark, sizeof(kMark)) == 0;
}

bool encodeBlock(const uint8_t (&settings)[kSettingsSize],
                 uint8_t (&block)[kBlockSize]) {
    if (!hasSettings(settings)) {
        return false;
    }

    const uint16_t crc = crc16(settings, kSettingsSize);
    memset(block, 0, kBlockSize);
    startMessage(kSettingsMessage, block);
    // Like the usual blue adapter
    block[5] = 0xaa;
    memcpy(block + kBlockMarkAt, kBlockMark, sizeof(kBlockMark));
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

    return memcmp(block + kBlockMarkAt, kBlockMark, sizeof(kBlockMark)) == 0 &&
           hasSettings(settings) &&
           block[kCrcAt] == (crc & 0xff) && block[kCrcAt + 1] == crc >> 8;
}
