#include "ble_link.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <nvs.h>

#include <algorithm>
#include <cstring>

#include "nimble/nimble/host/include/host/ble_att.h"
#include "nimble/nimble/host/include/host/ble_hs.h"

namespace {

// Revvia looks for exactly this name. Everybody near can read it: it shows that
// this is a CAN adapter, but not which vehicle or whose. The service isn't advertised.
constexpr char kName[] = "Revvia CAN Bridge";
constexpr char kService[] = "66672b05-00fb-4821-8b46-04de55caecf4";
constexpr char kStatus[] = "a7cbf861-3ae6-41d6-9f03-8ccd1135b6b8";
constexpr char kFrames[] = "2ec34966-91c5-486c-bf1b-13dad0a9e9ac";
constexpr char kCommand[] = "cfb37bcc-2fe4-41b6-89f0-cfcaa285dec1";

constexpr uint16_t kLargestMtu = 517;
constexpr uint16_t kLongestLinkPacket = 251;
constexpr size_t kNotificationHeader = 3;
// Buffers that frames must leave for answers and for Bluetooth itself
constexpr int kReservedBuffers = 6;
// The library refuses to use a passkey above 999999.
constexpr uint32_t kNoPasskey = UINT32_MAX;
// Where the library stores bonds
constexpr char kFlashSpace[] = "nimble_bond";

}  // namespace

extern "C" void ble_gatts_set_clt_cfg_perm_flags(uint8_t flags);

void BleLink::begin() {
    guard_.begin(*this);
    commands_ = xQueueCreate(4, sizeof(RawCommand));
    NimBLEDevice::init(kName);
    NimBLEDevice::setMTU(kLargestMtu);
    NimBLEDevice::setDeviceCallbacks(this);

    // No code to type in, and only LE Secure Connections: the build has no legacy
    // pairing. PairingGuard decides who may pair.
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    NimBLEDevice::setSecurityAuth(true, false, true);

    // Turning on notifications needs encryption, too.
    ble_gatts_set_clt_cfg_perm_flags(BLE_ATT_F_READ | BLE_ATT_F_READ_ENC |
                                     BLE_ATT_F_WRITE | BLE_ATT_F_WRITE_ENC);

    NimBLEServer *server = NimBLEDevice::createServer();
    server->setCallbacks(this, false);
    // update() does it, because the library doesn't in every case.
    server->advertiseOnDisconnect(false);

    NimBLEService *service = server->createService(kService);
    status_ = service->createCharacteristic(kStatus,
                                            NIMBLE_PROPERTY::READ |
                                                NIMBLE_PROPERTY::READ_ENC |
                                                NIMBLE_PROPERTY::NOTIFY,
                                            kStatusSize);
    frames_ = service->createCharacteristic(kFrames, NIMBLE_PROPERTY::NOTIFY);
    command_ = service->createCharacteristic(
        kCommand, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC |
                      NIMBLE_PROPERTY::NOTIFY);

    for (NimBLECharacteristic *characteristic : {status_, frames_, command_}) {
        characteristic->setCallbacks(this);
    }

    NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
    advertising->setName(kName);
    advertising->start();
}

void BleLink::update() {
    guard_.update();

    if (guard_.mustAdvertise()) {
        NimBLEDevice::startAdvertising();
    }
}

uint64_t BleLink::now() { return static_cast<uint64_t>(esp_timer_get_time()); }

void BleLink::wait() {
    feedLoopWDT();
    delay(10);
}

bool BleLink::eraseFlash() {
    nvs_handle_t handle;

    if (nvs_open(kFlashSpace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }

    const bool erased =
        nvs_erase_all(handle) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);

    return erased;
}

void BleLink::linkBegan() { forgetClient(); }

void BleLink::linkEnded() { forgetClient(); }

// What one client wanted must not happen with another one, or without any.
void BleLink::forgetClient() {
    // The library answers a read that doesn't begin at the start without asking
    // onRead(). So nothing may be left from another client.
    status_->setValue(nullptr, 0);
    mtu_ = BLE_ATT_MTU_DFLT;
    statusWanted_ = false;
    framesWanted_ = false;
    answersWanted_ = false;
    xQueueReset(commands_);
}

bool BleLink::takeCommand(RawCommand &command) {
    return xQueueReceive(commands_, &command, 0) == pdTRUE;
}

size_t BleLink::packetSize() const {
    return std::min(mtu_ - kNotificationHeader, kMaxPacketSize);
}

bool BleLink::sendFrames(const uint8_t *data, size_t size) {
    const uint16_t connection = guard_.link();

    return connection != PairingGuard::kNoLink && wantsFrames() &&
           os_msys_num_free() > kReservedBuffers &&
           frames_->notify(data, size, connection);
}

bool BleLink::answer(const uint8_t *data, size_t size) {
    const uint16_t connection = guard_.link();

    if (connection == PairingGuard::kNoLink || !answersWanted_ ||
        client() == 0) {
        return true;
    }

    return command_->notify(data, size, connection);
}

void BleLink::publishStatus(const uint8_t (&data)[kStatusSize]) {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        memcpy(statusData_, data, kStatusSize);
    }

    const uint16_t connection = guard_.link();

    // Too long for a small MTU, but it can still be read.
    if (connection != PairingGuard::kNoLink && statusWanted_ &&
        kStatusSize <= packetSize() && client() != 0) {
        status_->notify(data, kStatusSize, connection);
    }
}

void BleLink::onMTUChange(uint16_t mtu, NimBLEConnInfo &info) {
    if (info.getConnHandle() == guard_.link()) {
        mtu_ = mtu;
    }
}

// Also called when it failed
void BleLink::onAuthenticationComplete(NimBLEConnInfo &info) {
    if (!guard_.encryptionChanged(info.getConnHandle())) {
        return;
    }

    // More speed for the frames, only now so that it can't get in the way of
    // pairing. The phone decides about all of this.
    NimBLEServer *server = NimBLEDevice::getServer();
    const uint16_t connection = info.getConnHandle();
    // 15 to 30 ms between packets, and 4 s until a silent phone is given up.
    server->updateConnParams(connection, 12, 24, 0, 400);
    server->setDataLen(connection, kLongestLinkPacket);
    server->updatePhy(connection, BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK,
                      0);
}

// These can't happen with the settings above. If they did, the library's answers
// would be 123456 and yes.
uint32_t BleLink::onPassKeyDisplay() { return kNoPasskey; }

void BleLink::onPassKeyEntry(NimBLEConnInfo &) {}

void BleLink::onConfirmPassKey(NimBLEConnInfo &info, uint32_t) {
    NimBLEDevice::injectConfirmPasskey(info, false);
}

// There is no room for another bond. The library would delete the oldest one, even
// for a phone that then fails to pair.
int BleLink::onStoreStatus(ble_store_status_event *, void *) {
    return BLE_HS_ESTORE_CAP;
}

// Called before the first part of the status is read. The other parts then come
// from the same copy, so they always fit together.
void BleLink::onRead(NimBLECharacteristic *characteristic, NimBLEConnInfo &) {
    if (characteristic != status_) {
        return;
    }

    uint8_t data[kStatusSize];
    size_t size = 0;

    if (client() != 0) {
        std::lock_guard<std::mutex> guard(mutex_);
        memcpy(data, statusData_, kStatusSize);
        size = kStatusSize;
    }

    status_->setValue(data, size);
}

void BleLink::onWrite(NimBLECharacteristic *characteristic,
                      NimBLEConnInfo &info) {
    RawCommand command = {};
    command.client = client();

    if (characteristic != command_ || command.client == 0 ||
        !info.isEncrypted() || !info.isBonded()) {
        return;
    }

    const NimBLEAttValue value = characteristic->getValue();
    command.length = std::min<size_t>(value.length(), sizeof(command.data));
    memcpy(command.data, value.data(), command.length);

    // A client gets one answer per command and has to wait for it. When it
    // doesn't, the queue is full at some point and this one has no answer.
    xQueueSend(commands_, &command, 0);
}

void BleLink::onSubscribe(NimBLECharacteristic *characteristic,
                          NimBLEConnInfo &info, uint16_t value) {
    if (info.getConnHandle() != guard_.link()) {
        return;
    }

    const bool wanted = (value & 1) != 0;

    if (characteristic == status_) {
        statusWanted_ = wanted;
    } else if (characteristic == frames_) {
        framesWanted_ = wanted;
    } else if (characteristic == command_) {
        answersWanted_ = wanted;
    }
}
