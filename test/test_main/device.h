#pragma once

// The whole firmware on a computer: src/main.cpp with the CAN code, an imitated CAN bus
// with the controller of a Metacycle, and a phone in place of the Bluetooth library.

#include <deque>
#include <string>

// PlatformIO doesn't build src/ for tests. Both files have their own now().
#define now canNow
#include "../../src/can_bus.cpp"
#undef now
#include "../../src/main.cpp"
#include "../recorded.h"

// What is in place of Bluetooth
struct FakePhone {
    // The number of the client, or 0
    uint32_t client = 0;
    // The library's number for the connection
    uint16_t connection = PairingGuard::kNoLink;
    std::deque<ClientLink::RawCommand> commands;
    std::vector<std::vector<uint8_t>> answers;
    std::vector<std::vector<uint8_t>> frames;
    std::vector<uint8_t> status;
};

inline FakePhone phone;

uint32_t PairingGuard::client() { return phone.client; }
void PairingGuard::openWindow() { phone.client = 0; }
bool PairingGuard::windowOpen() {
    // Something that loop() calls each time
    link_ = phone.connection;

    return false;
}
bool PairingGuard::takePaired() { return false; }
bool PairingGuard::deleteBonds() {
    phone.client = 0;

    return true;
}

// What is at the other end of the USB cable
struct FakeComputer {
    // A program has the port open.
    bool isOpen = true;
    std::deque<char> input;
    std::string output;
    // Nobody reads.
    bool stuck = false;
    size_t unread = 0;
    // Something was written without room for it, and lost.
    bool overflowed = false;
    int writes = 0;
    // What happens meanwhile
    void (*onWrite)() = nullptr;
};

inline FakeComputer computer;

void UsbSerial::begin() {}
bool UsbSerial::connected() const { return computer.isOpen; }
int UsbSerial::read() {
    if (computer.input.empty()) {
        return -1;
    }

    const auto byte = static_cast<uint8_t>(computer.input.front());
    computer.input.pop_front();

    return byte;
}
size_t UsbSerial::room() const { return kSize - computer.unread; }
void UsbSerial::write(const char *data, size_t size) {
    if (!computer.isOpen) {
        return;
    }

    computer.overflowed = computer.overflowed || size > room();
    computer.output.append(data, size);
    computer.writes += 1;

    if (computer.onWrite) {
        computer.onWrite();
    }
    computer.unread += computer.stuck ? size : 0;
}

void BleLink::begin() { framesWanted_ = true; }
void BleLink::update() {}
bool BleLink::takeCommand(RawCommand &command) {
    if (phone.commands.empty()) {
        return false;
    }

    command = phone.commands.front();
    phone.commands.pop_front();

    return true;
}
size_t BleLink::packetSize() const { return 244; }
bool BleLink::sendFrames(const uint8_t *data, size_t size) {
    phone.frames.emplace_back(data, data + size);

    return true;
}
bool BleLink::answer(const uint8_t *data, size_t size) {
    phone.answers.emplace_back(data, data + size);

    return true;
}
void BleLink::publishStatus(const uint8_t (&data)[kStatusSize]) {
    phone.status.assign(data, data + kStatusSize);
}
uint64_t BleLink::now() { return hardware.nowUs; }
void BleLink::wait() {}
bool BleLink::eraseFlash() { return true; }
void BleLink::linkBegan() {}
void BleLink::linkEnded() {}
void BleLink::onMTUChange(uint16_t, NimBLEConnInfo &) {}
void BleLink::onAuthenticationComplete(NimBLEConnInfo &) {}
uint32_t BleLink::onPassKeyDisplay() { return 0; }
void BleLink::onPassKeyEntry(NimBLEConnInfo &) {}
void BleLink::onConfirmPassKey(NimBLEConnInfo &, uint32_t) {}
int BleLink::onStoreStatus(ble_store_status_event *, void *) { return 0; }
void BleLink::onRead(NimBLECharacteristic *, NimBLEConnInfo &) {}
void BleLink::onWrite(NimBLECharacteristic *, NimBLEConnInfo &) {}
void BleLink::onSubscribe(NimBLECharacteristic *, NimBLEConnInfo &, uint16_t) {}

void delay(uint32_t ms) {
    const uint64_t end = hardware.nowUs + ms * 1000;

    while (hardware.nowUs < end) {
        can.step();
    }
}

// The controller. It keeps what is written, and begins with what was recorded.
struct FakeController {
    uint8_t block[kBlockSize];
    uint8_t incoming[kBlockSize];
    size_t received = 0;
    int writes = 0;
    int restarts = 0;
    int reads = 0;

    FakeController() { memcpy(block, kRecordedRead, kBlockSize); }

    static void send(const uint8_t *data) {
        twai_message_t message = {false, false, false, 0x3fe, 8, {}};
        memcpy(message.data, data, 8);
        hardware.waiting.push_back(message);
    }

    void hear(const uint8_t *data) {
        if (received > 0 || data[0] == 0x07) {
            memcpy(incoming + received, data, 8);
            received += 8;

            if (received == kBlockSize) {
                received = 0;
                writes += 1;
                // Everything but the calibration
                memcpy(block + kBlockStart, incoming + kBlockStart, kCalibrationAt);
                const uint16_t sum = crc16(block + kBlockStart, kSettingsSize);
                block[kBlockStart + kSettingsSize] = sum & 0xff;
                block[kBlockStart + kSettingsSize + 1] = sum >> 8;
                send(kRecordedWriteAnswer);
            }

            return;
        }

        if (data[0] == 0x0a) {
            reads += 1;

            for (size_t i = 0; i < kBlockSize; i += 8) {
                send(block + i);
            }
        } else if (data[0] == 0x00) {
            for (const auto &frame : kRecordedLiveAnswer) {
                send(frame);
            }
        } else if (data[0] == 0x02) {
            restarts += 1;
            send(kRecordedRestartAnswer);
        }
    }
};

inline FakeController controller;

inline void startDevice() {
    hardware.onSent = [](const twai_message_t &message) {
        controller.hear(message.data);
    };
    setup();
}
