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
    // What the computer wants to send, and what the library has of it, up to 64 bytes
    std::string input;
    std::string arrived;
    // What the library's task should do next
    void (*deferred)(void *) = nullptr;
    bool mayRestart = true;
    int notified = 0;
    size_t heldWhenNotified = 0;
    bool begun = false;
    bool startedAfterPort = false;
    int waits = 0;
    uint32_t waited = 0;

    // The computer takes something, and the library says so.
    void take();
};

inline FakeUsb fakeUsb;

enum xfer_result_t { XFER_RESULT_SUCCESS };
extern "C" bool __wrap_cdcd_xfer_cb(uint8_t, uint8_t, xfer_result_t, uint32_t);
// The library makes room for the next packet.
extern "C" inline bool __real_cdcd_xfer_cb(uint8_t, uint8_t endpoint, xfer_result_t,
                                           uint32_t size) {
    if (endpoint == 0x84) {
        fakeUsb.held.erase(0, size);
    }

    return true;
}

inline void FakeUsb::take() {
    if (isOpen && isReading && !held.empty()) {
        const std::string packet = held.substr(0, portion);
        received += packet;
        __wrap_cdcd_xfer_cb(0, 0x84, XFER_RESULT_SUCCESS, packet.size());
    }
}

// What a real task would wait for, with nothing to do
struct Idle : std::runtime_error {
    Idle() : std::runtime_error("nothing to do") {}
};

// The library
constexpr int TUSB_CLASS_CDC = 2;
constexpr int CDC_COMM_SUBCLASS_ABSTRACT_CONTROL_MODEL = 2;
inline bool tud_cdc_connected() { return fakeUsb.isOpen; }

extern "C" void __wrap_tud_cdc_rx_cb(uint8_t);
inline uint32_t tud_cdc_available() { return fakeUsb.arrived.size(); }
inline uint32_t tud_cdc_read(void *data, uint32_t size) {
    size = fakeUsb.arrived.copy(static_cast<char *>(data), size);
    fakeUsb.arrived.erase(0, size);

    return size;
}
inline void usbd_defer_func(void (*function)(void *), void *, bool) {
    fakeUsb.deferred = function;
}
// The library's task: it only takes a packet when it has nothing left of the last one.
inline void libraryWorks() {
    if (fakeUsb.deferred) {
        const auto function = fakeUsb.deferred;
        fakeUsb.deferred = nullptr;
        function(nullptr);
    }

    while (!fakeUsb.input.empty() && fakeUsb.arrived.empty()) {
        fakeUsb.arrived = fakeUsb.input.substr(0, 64);
        fakeUsb.input.erase(0, 64);
        __wrap_tud_cdc_rx_cb(0);
    }
}

struct USBCDC {
    void enableReboot(bool on) { fakeUsb.mayRestart = on; }
    void begin() { fakeUsb.begun = true; }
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
    static std::deque<StreamBuffer> buffers;
    buffers.push_back({size, ""});

    return &buffers.back();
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
                                   TickType_t ticks) {
    if (buffer->data.empty() && ticks > 0) {
        throw Idle();
    }

    size = buffer->data.copy(static_cast<char *>(out), size);
    buffer->data.erase(0, size);

    return size;
}
inline void xTaskNotifyGive(TaskHandle_t) {
    fakeUsb.notified += 1;
    fakeUsb.heldWhenNotified = fakeUsb.held.size();
}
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
