#pragma once

#include <cstdint>

constexpr uint16_t kDefaultBitrateKbit = 250;

constexpr bool isBitrate(uint16_t kbit) {
    return kbit == 125 || kbit == 250 || kbit == 500 || kbit == 1000;
}
