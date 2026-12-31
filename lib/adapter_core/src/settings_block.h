#pragma once

#include <cstddef>
#include <cstdint>

// The settings of a Votol controller as they are on the CAN bus, for reading and for
// writing. docs/controller.md describes them.
constexpr size_t kSettingsSize = 119;
constexpr size_t kBlockSize = 136;
constexpr size_t kBlockStart = 12;
// Places in the settings. The controller ignores the calibration in a write.
constexpr size_t kWeakFluxAt = 67;
constexpr size_t kCalibrationAt = 112;
constexpr size_t kCalibrationSize = 4;

// CRC-16/XMODEM
uint16_t crc16(const uint8_t *data, size_t size);

// The first byte of a message with settings
constexpr uint8_t kSettingsMessage = 0x07;

// What every message begins with, after its first byte
void startMessage(uint8_t first, uint8_t *frame);
bool looksLikeCommand(const uint8_t *frame);

// Fills in the 17 frames that write these settings. Returns false when they can't be
// sent: they are all 0, or a frame of them looks like the start of another message.
bool encodeBlock(const uint8_t (&settings)[kSettingsSize],
                 uint8_t (&block)[kBlockSize]);

// Returns true when these are settings with the right checksum.
bool isBlock(const uint8_t (&block)[kBlockSize]);
