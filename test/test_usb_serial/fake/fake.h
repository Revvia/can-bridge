#pragma once

// Just enough of Arduino and FreeRTOS to run src/usb_serial.cpp on a computer, with the
// computer at the other end of the cable. The other headers in this folder have the names
// that the firmware includes.

#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>

#include "../../test_can/fake/fake.h"

struct FakeUsb {
    // A program has the port open, with DTR.
    bool isOpen = false;
    bool isReading = true;
    // What the library holds and didn't send yet. It has room for 64 bytes.
    std::string held;
    std::string received;
    std::deque<char> input;
    bool mayRestart = true;
    bool begun = false;
    bool startedAfterPort = false;
    int waits = 0;
    uint32_t waited = 0;

    // The computer takes a packet.
    void take() {
        if (isOpen && isReading) {
            received += held;
            held.clear();
        }
    }
};

inline FakeUsb fakeUsb;

// What a real task would wait for, with nothing to do
struct Idle : std::runtime_error {
    Idle() : std::runtime_error("nothing to do") {}
};

// The library
using esp_event_base_t = const char *;
using EventHandler = void (*)(void *, esp_event_base_t, int32_t, void *);
constexpr int ARDUINO_USB_CDC_TX_EVENT = 5;
constexpr int TUSB_CLASS_CDC = 2;
constexpr int CDC_COMM_SUBCLASS_ABSTRACT_CONTROL_MODEL = 2;
inline bool tud_cdc_connected() { return fakeUsb.isOpen; }

struct USBCDC {
    void setRxBufferSize(size_t) {}
    void enableReboot(bool on) { fakeUsb.mayRestart = on; }
    void onEvent(int, EventHandler) {}
    void begin() { fakeUsb.begun = true; }
    int read() {
        if (fakeUsb.input.empty()) {
            return -1;
        }

        const auto byte = static_cast<uint8_t>(fakeUsb.input.front());
        fakeUsb.input.pop_front();

        return byte;
    }
    int availableForWrite() {
        return fakeUsb.isOpen ? 64 - static_cast<int>(fakeUsb.held.size()) : 0;
    }
    size_t write(const uint8_t *data, size_t size) {
        if (!fakeUsb.isOpen) {
            return 0;
        }

        if (size > 64 - fakeUsb.held.size()) {
            throw std::runtime_error("The library would wait forever");
        }

        fakeUsb.held.append(reinterpret_cast<const char *>(data), size);

        return size;
    }
};

struct FakeDevice {
    uint16_t vendor = 0;
    uint16_t product = 0;
    int deviceClass = -1;
    std::string name;

    void VID(uint16_t id) { vendor = id; }
    void PID(uint16_t id) { product = id; }
    void manufacturerName(const char *) {}
    void productName(const char *text) { name = text; }
    void usbClass(int number) { deviceClass = number; }
    void usbSubClass(int) {}
    void usbProtocol(int) {}
    void begin() { fakeUsb.startedAfterPort = fakeUsb.begun; }
};

inline FakeDevice USB;

// FreeRTOS, besides what test_can has
using TaskHandle_t = void *;
struct StreamBuffer {
    size_t size;
    std::string data;
};
using StreamBufferHandle_t = StreamBuffer *;
constexpr TickType_t portMAX_DELAY = 0xFFFFFFFF;

inline StreamBufferHandle_t xStreamBufferCreate(size_t size, size_t) {
    static StreamBuffer buffer;
    buffer = {size, ""};

    return &buffer;
}
inline size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t buffer) {
    return buffer->size - buffer->data.size();
}
inline size_t xStreamBufferSend(StreamBufferHandle_t buffer, const void *data,
                                size_t size, TickType_t) {
    const size_t room = xStreamBufferSpacesAvailable(buffer);
    size = size < room ? size : room;
    buffer->data.append(static_cast<const char *>(data), size);

    return size;
}
inline size_t xStreamBufferReceive(StreamBufferHandle_t buffer, void *out, size_t size,
                                   TickType_t) {
    if (buffer->data.empty()) {
        throw Idle();
    }

    size = buffer->data.copy(static_cast<char *>(out), size);
    buffer->data.erase(0, size);

    return size;
}
inline void xTaskNotifyGive(TaskHandle_t) {}
// The computer does something while the task waits.
inline uint32_t ulTaskNotifyTake(int, TickType_t ticks) {
    fakeUsb.waits += 1;
    fakeUsb.waited += ticks;

    if (!fakeUsb.isReading && fakeUsb.waits > 100) {
        fakeUsb.isOpen = false;
    }

    fakeUsb.take();

    return 1;
}
