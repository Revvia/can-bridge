#include "ble_link.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr char kName[] = "Revvia Adapter";
constexpr char kService[] = "66672b05-00fb-4821-8b46-04de55caecf4";
constexpr char kStatus[] = "a7cbf861-3ae6-41d6-9f03-8ccd1135b6b8";
constexpr char kFrames[] = "2ec34966-91c5-486c-bf1b-13dad0a9e9ac";
constexpr char kCommand[] = "cfb37bcc-2fe4-41b6-89f0-cfcaa285dec1";

constexpr uint16_t kLargestMtu = 517;
constexpr size_t kNotificationHeader = 3;
// Buffers that frames must leave for answers and for Bluetooth itself
constexpr int kReservedBuffers = 6;

}  // namespace

void BleLink::begin() {
    commands_ = xQueueCreate(4, sizeof(RawCommand));
    NimBLEDevice::init(kName);
    NimBLEDevice::setMTU(kLargestMtu);

    NimBLEServer *server = NimBLEDevice::createServer();
    server->setCallbacks(this, false);
    server->advertiseOnDisconnect(true);

    NimBLEService *service = server->createService(kService);
    status_ = service->createCharacteristic(
        kStatus, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    frames_ = service->createCharacteristic(kFrames, NIMBLE_PROPERTY::NOTIFY);
    command_ = service->createCharacteristic(
        kCommand, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);

    for (NimBLECharacteristic *characteristic : {status_, frames_, command_}) {
        characteristic->setCallbacks(this);
    }

    // The name and the long UUID don't fit in one packet together.
    NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
    advertising->enableScanResponse(true);
    advertising->addServiceUUID(kService);
    advertising->setName(kName);
    advertising->start();
}

bool BleLink::takeCommand(RawCommand &command) {
    return xQueueReceive(commands_, &command, 0) == pdTRUE;
}

size_t BleLink::packetSize() const {
    return std::min(mtu_ - kNotificationHeader, kMaxPacketSize);
}

bool BleLink::sendFrames(const uint8_t *data, size_t size) {
    const uint16_t connection = connection_;

    return connection != BLE_HS_CONN_HANDLE_NONE && framesWanted_ &&
           os_msys_num_free() > kReservedBuffers &&
           frames_->notify(data, size, connection);
}

void BleLink::answer(const uint8_t *data, size_t size) {
    const uint16_t connection = connection_;

    if (connection != BLE_HS_CONN_HANDLE_NONE && answersWanted_) {
        command_->notify(data, size, connection);
    }
}

void BleLink::publishStatus(const uint8_t *data, size_t size) {
    status_->setValue(data, size);
    const uint16_t connection = connection_;

    // Too long for a small MTU, but it can still be read.
    if (connection != BLE_HS_CONN_HANDLE_NONE && statusWanted_ &&
        size <= packetSize()) {
        status_->notify(data, size, connection);
    }
}

void BleLink::onConnect(NimBLEServer *server, NimBLEConnInfo &info) {
    mtu_ = BLE_ATT_MTU_DFLT;
    connection_ = info.getConnHandle();
    // 15 to 30 ms between packets, and 4 s until a silent phone is given up.
    server->updateConnParams(info.getConnHandle(), 12, 24, 0, 400);
}

void BleLink::onDisconnect(NimBLEServer *, NimBLEConnInfo &, int) {
    connection_ = BLE_HS_CONN_HANDLE_NONE;
    statusWanted_ = false;
    framesWanted_ = false;
    answersWanted_ = false;
    // What the last phone still wanted must not happen without it.
    xQueueReset(commands_);
    disconnected_ = true;
}

void BleLink::onMTUChange(uint16_t mtu, NimBLEConnInfo &) { mtu_ = mtu; }

void BleLink::onWrite(NimBLECharacteristic *characteristic, NimBLEConnInfo &) {
    if (characteristic != command_) {
        return;
    }

    const NimBLEAttValue value = characteristic->getValue();
    RawCommand command = {};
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
