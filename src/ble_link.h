#pragma once

#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "command.h"
#include "pairing_guard.h"
#include "status.h"

// The Bluetooth service. Bluetooth has its own task. That one only puts commands
// in a queue and answers questions about pairing, and everything else here is for
// loop().
//
// Only a client that is encrypted with the key of a stored bond gets or changes
// anything. The library checks the encryption, and PairingGuard checks both again.
class BleLink : PairingGuard::Owner,
                NimBLEServerCallbacks,
                NimBLECharacteristicCallbacks,
                NimBLEDeviceCallbacks {
public:
    struct RawCommand {
        // The number of the client that wrote it
        uint32_t client;
        uint8_t length;
        // One more than any valid command, so that a longer one stays invalid
        uint8_t data[kMaxCommandSize + 1];
    };

    // Two full Bluetooth LE packets. More would not be faster.
    static constexpr size_t kMaxPacketSize = 495;

    void begin();

    // Disconnects clients that aren't trusted in time, and makes sure that the next
    // one can connect. Call this often.
    void update();

    // The number of the trusted client, or 0. Another connection has another
    // number, even when it is the same phone.
    uint32_t client() { return guard_.client(); }
    // The library's number for the connection
    uint16_t connection() const { return guard_.link(); }

    // Lets one new phone pair, for a short time.
    void openPairing() { guard_.openWindow(); }
    bool pairingOpen() { return guard_.windowOpen(); }
    // True once after each new bond
    bool takePaired() { return guard_.takePaired(); }
    // Returns true when no bond is left. Can take 2 seconds.
    bool deleteBonds() { return guard_.deleteBonds(); }

    bool takeCommand(RawCommand &command);

    // The size that fits in one notification now
    size_t packetSize() const;
    bool wantsFrames() { return framesWanted_ && client() != 0; }

    // Returns false when it could not be queued. Try again later.
    bool sendFrames(const uint8_t *data, size_t size);
    // Returns false when there was no room to send it. Nobody listening is fine.
    bool answer(const uint8_t *data, size_t size);
    void publishStatus(const uint8_t (&data)[kStatusSize]);

private:
    uint64_t now() override;
    void wait() override;
    bool eraseFlash() override;
    void linkBegan() override;
    void linkEnded() override;
    void onMTUChange(uint16_t mtu, NimBLEConnInfo &info) override;
    void onAuthenticationComplete(NimBLEConnInfo &info) override;
    uint32_t onPassKeyDisplay() override;
    void onPassKeyEntry(NimBLEConnInfo &info) override;
    void onConfirmPassKey(NimBLEConnInfo &info, uint32_t pin) override;
    int onStoreStatus(ble_store_status_event *event, void *arg) override;
    void onRead(NimBLECharacteristic *characteristic,
                NimBLEConnInfo &info) override;
    void onWrite(NimBLECharacteristic *characteristic,
                 NimBLEConnInfo &info) override;
    void onSubscribe(NimBLECharacteristic *characteristic, NimBLEConnInfo &info,
                     uint16_t value) override;

    void forgetClient();

    PairingGuard guard_;
    NimBLECharacteristic *status_ = nullptr;
    NimBLECharacteristic *frames_ = nullptr;
    NimBLECharacteristic *command_ = nullptr;
    QueueHandle_t commands_ = nullptr;
    std::atomic<uint16_t> mtu_{BLE_ATT_MTU_DFLT};
    std::atomic<bool> statusWanted_{false};
    std::atomic<bool> framesWanted_{false};
    std::atomic<bool> answersWanted_{false};

    // Protects what is below. Don't call the library while holding it.
    std::mutex mutex_;
    uint8_t statusData_[kStatusSize] = {};
};
