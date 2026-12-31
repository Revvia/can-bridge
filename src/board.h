#pragma once

#include <driver/gpio.h>

#include <cstdint>

// docs/building.md lists where each pin was looked up.
namespace board {

constexpr uint8_t kLed = 35;
constexpr uint8_t kButton = 41;  // Low while it is pressed

// Named from the ESP32's side. The base connects kCanTx to TXD of the CAN
// transceiver, which is its input, and kCanRx to RXD, which is its output.
constexpr gpio_num_t kCanTx = GPIO_NUM_5;
constexpr gpio_num_t kCanRx = GPIO_NUM_6;

// The CAN base leaves this one unconnected. See CanBus.
constexpr gpio_num_t kUnconnected = GPIO_NUM_8;

}  // namespace board
