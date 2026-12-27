#pragma once

#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "command.h"

// The Bluetooth service. Bluetooth has its own task. That one only puts commands
// in a queue, and everything else here is for loop().
class BleLink : NimBLEServerCallbacks, NimBLECharacteristicCallbacks {
public:
    struct RawCommand {
        uint8_t length;
        // One more than any valid command, so that a longer one stays invalid
        uint8_t data[kMaxCommandSize + 1];
    };

    // Two full Bluetooth LE packets. More would not be faster.
    static constexpr size_t kMaxPacketSize = 495;

    void begin();

    bool connected() const { return connection_ != BLE_HS_CONN_HANDLE_NONE; }
    // True once after each connection that ended
    bool takeDisconnected() { return disconnected_.exchange(false); }
    bool takeCommand(RawCommand &command);

    // The size that fits in one notification now
    size_t packetSize() const;
    bool wantsFrames() const { return framesWanted_; }

    // Returns false when it could not be queued. Try again later.
    bool sendFrames(const uint8_t *data, size_t size);
    void answer(const uint8_t *data, size_t size);
    void publishStatus(const uint8_t *data, size_t size);

private:
    void onConnect(NimBLEServer *server, NimBLEConnInfo &info) override;
    void onDisconnect(NimBLEServer *server, NimBLEConnInfo &info,
                      int reason) override;
    void onMTUChange(uint16_t mtu, NimBLEConnInfo &info) override;
    void onWrite(NimBLECharacteristic *characteristic,
                 NimBLEConnInfo &info) override;
    void onSubscribe(NimBLECharacteristic *characteristic, NimBLEConnInfo &info,
                     uint16_t value) override;

    NimBLECharacteristic *status_ = nullptr;
    NimBLECharacteristic *frames_ = nullptr;
    NimBLECharacteristic *command_ = nullptr;
    QueueHandle_t commands_ = nullptr;
    std::atomic<uint16_t> connection_{BLE_HS_CONN_HANDLE_NONE};
    std::atomic<uint16_t> mtu_{BLE_ATT_MTU_DFLT};
    std::atomic<bool> disconnected_{false};
    std::atomic<bool> statusWanted_{false};
    std::atomic<bool> framesWanted_{false};
    std::atomic<bool> answersWanted_{false};
};
