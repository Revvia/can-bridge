#pragma once

#include <cstdint>

constexpr uint16_t kDefaultBitrateKbit = 250;

// 83 is 83.3 kbit/s.
constexpr bool isBitrate(uint16_t kbit) {
    return kbit == 10 || kbit == 20 || kbit == 50 || kbit == 83 || kbit == 100 ||
           kbit == 125 || kbit == 250 || kbit == 500 || kbit == 1000;
}
