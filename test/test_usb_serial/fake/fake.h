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
    // How much the computer takes at once
    size_t portion = 64;
    // What the library holds and didn't send yet. It has room for 64 bytes.
    std::string held;
    std::string received;
    std::deque<char> input;
    bool mayRestart = true;
    size_t inputSize = 0;
    void (*onSent)(void *, const char *, int32_t, void *) = nullptr;
    int notified = 0;
    bool begun = false;
    bool startedAfterPort = false;
    int waits = 0;
    uint32_t waited = 0;

    // The computer takes something, and the library says so.
    void take() {
        if (isOpen && isReading && !held.empty()) {
            received += held.substr(0, portion);
            held.erase(0, portion);

            if (onSent) {
                onSent(nullptr, "", 0, nullptr);
            }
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
    void setRxBufferSize(size_t size) { fakeUsb.inputSize = size; }
    void enableReboot(bool on) { fakeUsb.mayRestart = on; }
    void onEvent(int event, EventHandler handler) {
        if (event == ARDUINO_USB_CDC_TX_EVENT) {
            fakeUsb.onSent = handler;
        }
    }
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

    // The real one checks that only when it has room.
    if (size == 0 && room > 0) {
        throw std::runtime_error("assert failed: xCount > 0");
    }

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
inline void xTaskNotifyGive(TaskHandle_t) { fakeUsb.notified += 1; }
// The computer does something while the task waits.
inline uint32_t ulTaskNotifyTake(int, TickType_t ticks) {
    fakeUsb.waits += 1;

    if (!fakeUsb.isReading && fakeUsb.waits > 100) {
        fakeUsb.isOpen = false;
    }

    fakeUsb.take();

    // Without a notification, it sleeps the whole time.
    if (fakeUsb.notified == 0) {
        fakeUsb.waited += ticks;
    }

    const int notified = fakeUsb.notified;
    fakeUsb.notified = 0;

    return notified;
}
