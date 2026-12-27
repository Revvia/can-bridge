#include "ble_link.h"

#include <esp_timer.h>

#include <algorithm>
#include <cstring>

#include "nimble/nimble/host/include/host/ble_att.h"
#include "nimble/nimble/host/include/host/ble_hs.h"

namespace {

// Says nothing about the vehicle or its owner. The service isn't advertised, so
// that only someone who connects can learn what this is.
constexpr char kName[] = "BLE Adapter";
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

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

}  // namespace

// The library has no setting to refuse pairing. Without a bond it would accept
// anyone, and with one it would replace it. But it counts the stored bonds before
// it does anything else with a request, and an error there refuses the request.
// The linker puts this function in between (see platformio.ini).
extern "C" int __real_ble_store_util_count(int type, int *count);

extern "C" int __wrap_ble_store_util_count(int type, int *count) {
    if (!BleLink::allowPairing()) {
        return BLE_HS_EREJECT;
    }

    return __real_ble_store_util_count(type, count);
}

extern "C" void ble_gatts_set_clt_cfg_perm_flags(uint8_t flags);

BleLink *BleLink::instance_ = nullptr;

void BleLink::begin() {
    instance_ = this;
    commands_ = xQueueCreate(4, sizeof(RawCommand));
    NimBLEDevice::init(kName);
    NimBLEDevice::setMTU(kLargestMtu);
    NimBLEDevice::setDeviceCallbacks(this);

    // No code to type in, and only LE Secure Connections: the build has no legacy
    // pairing. Bonding is off until a request is allowed, so that no key could be
    // stored if a request got past allowPairing().
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
    NimBLEDevice::setSecurityAuth(false, false, true);

    // Turning on notifications needs encryption, too.
    ble_gatts_set_clt_cfg_perm_flags(BLE_ATT_F_READ | BLE_ATT_F_READ_ENC |
                                     BLE_ATT_F_WRITE | BLE_ATT_F_WRITE_ENC);

    NimBLEServer *server = NimBLEDevice::createServer();
    server->setCallbacks(this, false);
    server->advertiseOnDisconnect(true);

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
    bool disconnect;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        disconnect = pairing_.mustDisconnect(now());
    }

    const uint16_t connection = connection_;

    // Until it is gone, this repeats. The library doesn't mind.
    if (disconnect && connection != BLE_HS_CONN_HANDLE_NONE) {
        NimBLEDevice::getServer()->disconnect(connection);
    }
}

uint32_t BleLink::client() {
    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.client();
}

void BleLink::openPairing() {
    std::lock_guard<std::mutex> guard(mutex_);
    pairing_.openWindow(now());
}

bool BleLink::pairingOpen() {
    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.windowOpen(now());
}

bool BleLink::takePaired() {
    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.takePaired();
}

bool BleLink::deleteBonds() {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        pairing_.closeWindow();
        pairing_.drop();
    }

    // The library can't delete a bond while it is advertising.
    NimBLEServer *server = NimBLEDevice::getServer();
    server->advertiseOnDisconnect(false);
    NimBLEDevice::getAdvertising()->stop();
    const bool deleted =
        NimBLEDevice::deleteAllBonds() && NimBLEDevice::getNumBonds() == 0;
    server->advertiseOnDisconnect(true);

    // Otherwise it starts when the client is gone.
    if (server->getConnectedCount() == 0) {
        NimBLEDevice::startAdvertising();
    }

    return deleted;
}

bool BleLink::takeCommand(RawCommand &command) {
    return xQueueReceive(commands_, &command, 0) == pdTRUE;
}

size_t BleLink::packetSize() const {
    return std::min(mtu_ - kNotificationHeader, kMaxPacketSize);
}

bool BleLink::sendFrames(const uint8_t *data, size_t size) {
    const uint16_t connection = connection_;

    return connection != BLE_HS_CONN_HANDLE_NONE && wantsFrames() &&
           os_msys_num_free() > kReservedBuffers &&
           frames_->notify(data, size, connection);
}

void BleLink::answer(const uint8_t *data, size_t size) {
    const uint16_t connection = connection_;

    if (connection != BLE_HS_CONN_HANDLE_NONE && answersWanted_ &&
        client() != 0) {
        command_->notify(data, size, connection);
    }
}

void BleLink::publishStatus(const uint8_t (&data)[kStatusSize]) {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        memcpy(statusData_, data, kStatusSize);
    }

    const uint16_t connection = connection_;

    // Too long for a small MTU, but it can still be read.
    if (connection != BLE_HS_CONN_HANDLE_NONE && statusWanted_ &&
        kStatusSize <= packetSize() && client() != 0) {
        status_->notify(data, kStatusSize, connection);
    }
}

bool BleLink::allowPairing() {
    if (instance_ == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> guard(instance_->mutex_);
    const bool allowed = instance_->pairing_.mayPair(now());
    ble_hs_cfg.sm_bonding = allowed;

    return allowed;
}

void BleLink::onConnect(NimBLEServer *, NimBLEConnInfo &info) {
    mtu_ = BLE_ATT_MTU_DFLT;
    connection_ = info.getConnHandle();
    std::lock_guard<std::mutex> guard(mutex_);
    pairing_.connected(now());
}

void BleLink::onDisconnect(NimBLEServer *, NimBLEConnInfo &, int) {
    connection_ = BLE_HS_CONN_HANDLE_NONE;
    statusWanted_ = false;
    framesWanted_ = false;
    answersWanted_ = false;
    // What the last phone still wanted must not happen without it.
    xQueueReset(commands_);
    ble_hs_cfg.sm_bonding = false;
    std::lock_guard<std::mutex> guard(mutex_);
    pairing_.disconnected();
}

void BleLink::onMTUChange(uint16_t mtu, NimBLEConnInfo &) { mtu_ = mtu; }

// Also called when it failed. Then the link isn't encrypted.
void BleLink::onAuthenticationComplete(NimBLEConnInfo &info) {
    ble_hs_cfg.sm_bonding = false;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        const bool wasTrusted = pairing_.client() != 0;
        pairing_.secured(info.isEncrypted(), info.isBonded(),
                         info.getSecKeySize());

        if (wasTrusted || pairing_.client() == 0) {
            return;
        }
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

    {
        std::lock_guard<std::mutex> guard(mutex_);

        if (pairing_.client() != 0) {
            memcpy(data, statusData_, kStatusSize);
            size = kStatusSize;
        }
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
                          NimBLEConnInfo &, uint16_t value) {
    const bool wanted = (value & 1) != 0;

    if (characteristic == status_) {
        statusWanted_ = wanted;
    } else if (characteristic == frames_) {
        framesWanted_ = wanted;
    } else if (characteristic == command_) {
        answersWanted_ = wanted;
    }
}
