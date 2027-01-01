#pragma once

// Just enough of Arduino to run src/main.cpp on a computer

#include <cstdint>

inline bool buttonPressed = false;

constexpr int INPUT_PULLUP = 0;
constexpr int LOW = 0;
inline void pinMode(int, int) {}
inline int digitalRead(int) { return buttonPressed ? LOW : 1; }
inline void neopixelWrite(uint8_t, uint8_t, uint8_t, uint8_t) {}
inline void enableLoopWDT() {}
// The other tasks run meanwhile.
void delay(uint32_t ms);
