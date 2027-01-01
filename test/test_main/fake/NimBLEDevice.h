#pragma once

// Only what src/ble_link.h needs. test_nimble has the library's own code.

#include <cstdint>

constexpr uint16_t BLE_ATT_MTU_DFLT = 23;
struct ble_store_status_event;
class NimBLECharacteristic;
class NimBLEConnInfo;

struct NimBLEServerCallbacks {
    virtual ~NimBLEServerCallbacks() = default;
    virtual void onMTUChange(uint16_t, NimBLEConnInfo &) {}
    virtual void onAuthenticationComplete(NimBLEConnInfo &) {}
    virtual uint32_t onPassKeyDisplay() { return 0; }
    virtual void onConfirmPassKey(NimBLEConnInfo &, uint32_t) {}
};
struct NimBLECharacteristicCallbacks {
    virtual ~NimBLECharacteristicCallbacks() = default;
    virtual void onRead(NimBLECharacteristic *, NimBLEConnInfo &) {}
    virtual void onWrite(NimBLECharacteristic *, NimBLEConnInfo &) {}
    virtual void onSubscribe(NimBLECharacteristic *, NimBLEConnInfo &, uint16_t) {}
};
struct NimBLEDeviceCallbacks {
    virtual ~NimBLEDeviceCallbacks() = default;
    virtual void onPassKeyEntry(NimBLEConnInfo &) {}
    virtual int onStoreStatus(ble_store_status_event *, void *) { return 0; }
};
