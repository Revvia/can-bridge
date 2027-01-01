#pragma once

// Just enough of Arduino to run src/main.cpp on a computer

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>

struct FakeSerial {
    std::deque<char> input;
    std::string output;
    size_t txSize = 256;
    size_t rxSize = 256;
    // Nobody at the other end reads.
    bool stuck = false;
    size_t unread = 0;
    // Something was written without room for it, and lost.
    bool overflowed = false;

    void setTxBufferSize(size_t size) { txSize = size; }
    void setRxBufferSize(size_t size) { rxSize = size; }
    void setTxTimeoutMs(uint32_t) {}
    void begin() {}
    explicit operator bool() const { return true; }
    int read() {
        if (input.empty()) {
            return -1;
        }

        const auto byte = static_cast<uint8_t>(input.front());
        input.pop_front();

        return byte;
    }
    int availableForWrite() const { return static_cast<int>(txSize - unread); }
    size_t write(const char *data, size_t size) {
        overflowed = overflowed || size > txSize - unread;
        output.append(data, size);
        unread += stuck ? size : 0;

        return size;
    }
    size_t write(char byte) { return write(&byte, 1); }
    size_t print(const char *text) { return write(text, std::string(text).size()); }
    size_t printf(const char *format, ...) {
        char text[256];
        va_list values;
        va_start(values, format);
        const int size = vsnprintf(text, sizeof(text), format, values);
        va_end(values);

        return write(text, size);
    }
};

inline FakeSerial Serial;
inline bool buttonPressed = false;

constexpr int INPUT_PULLUP = 0;
constexpr int LOW = 0;
inline void pinMode(int, int) {}
inline int digitalRead(int) { return buttonPressed ? LOW : 1; }
inline void neopixelWrite(uint8_t, uint8_t, uint8_t, uint8_t) {}
inline void enableLoopWDT() {}
// The other tasks run meanwhile.
void delay(uint32_t ms);
