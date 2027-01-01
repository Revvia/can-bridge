#pragma once

#include <cstddef>
#include <cstdint>

// CRC-16/XMODEM
uint16_t crc16(const uint8_t *data, size_t size);
