#include <Arduino.h>
#include <esp_timer.h>

#include <cstdio>
#include <cstring>
#include <mutex>

#include "ble_link.h"
#include "board.h"
#include "button.h"
#include "bytes.h"
#include "can_bus.h"
#include "client_link.h"
#include "command.h"
#include "controller_talk.h"
#include "frame_ring.h"
#include "frame_stream.h"
#include "id_filter.h"
#include "led_events.h"
#include "led_patterns.h"
#include "loss_report.h"
#include "slcan.h"
#include "status.h"
#include "transmit_gate.h"
#include "usb_link.h"
#include "version.h"

namespace {

constexpr size_t kRingCapacity = 4096;
constexpr uint64_t kStatusIntervalUs = 1000000;
constexpr int kPacketsPerLoop = 3;

using Press = Button::Press;

constexpr Version kVersion = {{2, 1, 0}, kRingCapacity, kFeatures};

CanFrame storage[kRingCapacity];
FrameRing ring(storage, kRingCapacity);
CanBus can(ring);
FrameStream stream(ring);
TransmitGate gate;
BleLink ble;

class : public UsbPort {
public:
    int read() override { return Serial.read(); }
    size_t room() override { return Serial.availableForWrite(); }
    void write(const char *data, size_t size) override {
        Serial.write(data, size);
    }
} usbPort;

UsbLink usb(usbPort);
ClientLink *const links[] = {&ble, &usb};
// The one that may use the adapter, and its client. The other link can have a client
// that waits.
ClientLink *active = nullptr;
uint32_t client = 0;

// Another program on USB that only gets the frames. It changes nothing for the client.
struct {
    bool open = false;
    bool withTime = false;
    FrameCursor cursor{ring};
} slcan;

Button button;
LedPatterns led;
LedEvents ledEvents;
FilterDraft filterDraft;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

void applyGate() { can.allow(gate.mayRead(), gate.writeUntilUs()); }

void closeGate() {
    gate.close();
    applyGate();
}

CommandResult setPermission(const Command &command) {
    if (command.permission == Permission::None) {
        closeGate();

        return CommandResult::Ok;
    }

    // The controller only knows one bit rate. Once the bus is open for sending, its rate
    // is right. CanBus checks it again by itself.
    const CanStats stats = can.stats();
    const bool rateProven = stats.bitrateKbit == ControllerTalk::kBitrateKbit &&
                            (stats.rateProven || stats.normalMode);
    const CommandResult result =
        command.permission == Permission::Read
            ? gate.allowReading(client, rateProven)
            : gate.allowWriting(client, command.seconds, rateProven, now());

    if (result == CommandResult::Ok) {
        applyGate();
    }

    return result;
}

// Ok means that the answer comes later, from sendControllerAnswer().
CommandResult askController(const Command &command) {
    const CommandResult allowed = gate.check(command.kind, client, now());

    if (allowed != CommandResult::Ok) {
        return allowed;
    }

    if (command.kind == CommandKind::ReadSettings &&
        active->packetSize() < kAnswerStart + kSettingsSize) {
        return CommandResult::MtuTooSmall;
    }

    ControllerRequest request;
    request.kind = command.kind;
    request.client = client;
    request.liveKind = command.liveKind;
    memcpy(request.settings, command.settings, kSettingsSize);

    return can.ask(request) ? CommandResult::Ok : CommandResult::Busy;
}

CommandResult execute(const Command &command) {
    switch (command.kind) {
        case CommandKind::Version:
            return CommandResult::Ok;
        case CommandKind::SetBitrate: {
            if (gate.mayRead()) {
                return CommandResult::Busy;
            }

            const bool accepted = command.bitrateKbit == 0
                                      ? can.detectBitrate()
                                      : can.setBitrate(command.bitrateKbit);

            return accepted ? CommandResult::Ok : CommandResult::Busy;
        }
        case CommandKind::Start: {
            std::lock_guard<std::mutex> guard(can.mutex());
            stream.start(command.history);

            return CommandResult::Ok;
        }
        case CommandKind::Stop:
            stream.stop();

            return CommandResult::Ok;
        case CommandKind::Clear: {
            can.clear();
            std::lock_guard<std::mutex> guard(can.mutex());
            stream.reset();
            // It was asked for, so nothing of it is lost.
            slcan.cursor.skipToEnd();
            slcan.cursor.resetLost();

            return CommandResult::Ok;
        }
        case CommandKind::SetMode:
            return setPermission(command);
        case CommandKind::RecordAll:
            filterDraft.cancel();
            can.setFilter(IdFilter());

            return CommandResult::Ok;
        case CommandKind::FilterBegin:
            filterDraft.begin(command.allExceptListed);

            return CommandResult::Ok;
        case CommandKind::FilterAdd:
            return filterDraft.add(command.range) ? CommandResult::Ok
                                                  : CommandResult::BadFilter;
        case CommandKind::FilterUse: {
            IdFilter filter;

            if (!filterDraft.finish(command.count, filter)) {
                return CommandResult::BadFilter;
            }

            can.setFilter(filter);

            return CommandResult::Ok;
        }
        case CommandKind::ReadSettings:
        case CommandKind::ReadLive:
        case CommandKind::WriteSettings:
        case CommandKind::Restart:
            return askController(command);
    }

    return CommandResult::UnknownCommand;
}

void sendControllerAnswer() {
    static_assert(kAnswerStart + kLiveSize <= 20,
                  "Live values must fit into the smallest MTU");
    static ControllerAnswer answer;
    static bool isWaiting = false;
    isWaiting = can.takeAnswer(answer) || isWaiting;

    // Not for a client that didn't ask
    if (!isWaiting || active == nullptr || answer.client != active->client()) {
        isWaiting = false;
        return;
    }

    uint8_t out[kAnswerStart + sizeof(answer.data)];
    ByteWriter writer(out);
    encodeAnswer(static_cast<uint8_t>(answer.kind), answer.result, kVersion,
                 writer);
    memcpy(out + kAnswerStart, answer.data, answer.size);
    // Without a free buffer, the next loop tries again.
    isWaiting = !active->answer(out, kAnswerStart + answer.size);
}

// Whoever came first uses the adapter until the connection ends. Nothing that one client
// began goes on with the next one. Returns true when somebody came or left.
bool noticeClients() {
    static uint32_t known[2] = {};
    bool changed = false;

    for (size_t i = 0; i < 2; i++) {
        const uint32_t current = links[i]->client();
        changed = changed || current != known[i];
        known[i] = current;
    }

    if (client != 0 && (known[0] == client || known[1] == client)) {
        return changed;
    }

    const size_t first = known[0] != 0 ? 0 : 1;

    if (known[first] == client) {
        return changed;
    }

    client = known[first];
    active = client != 0 ? links[first] : nullptr;
    closeGate();
    gate.setClient(client);
    stream.stop();
    filterDraft.cancel();

    return true;
}

// Returns true when there was a command.
bool handleCommand(ClientLink &link) {
    ClientLink::RawCommand raw;

    if (!link.takeCommand(raw)) {
        return false;
    }

    // It came from a client that is gone or not trusted anymore.
    if (raw.client == 0 || raw.client != link.client()) {
        return false;
    }

    // It can have come just now.
    noticeClients();
    Command command;
    CommandResult result = parseCommand(raw.data, raw.length, command);

    if (raw.client != client) {
        result = CommandResult::InUse;
    } else if (result == CommandResult::Ok) {
        result = execute(command);

        if (result == CommandResult::Ok && isForController(command.kind)) {
            return true;
        }
    }

    uint8_t answer[kVersionAnswerSize];
    ByteWriter writer(answer);
    encodeAnswer(raw.length > 0 ? raw.data[0] : 0, result, kVersion, writer);
    // It isn't tried again: the program notices that, and can ask again.
    link.answer(answer, writer.size());

    return true;
}

void sendFrames() {
    static uint8_t packet[ClientLink::kMaxPacketSize];

    for (int i = 0; i < kPacketsPerLoop && active != nullptr && active->wantsFrames();
         i++) {
        const CanStats stats = can.stats();
        size_t size;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            size = stream.build(packet, active->packetSize(), stats.lost,
                                stats.leftOut, now());
        }

        if (size == 0 || !active->sendFrames(packet, size)) {
            return;
        }

        stream.commit();
    }
}

// The problems since the last question
uint8_t slcanFlags(const CanStats &stats) {
    static LossReport losses;
    static LossReport errors;
    uint32_t lost = stats.lost;

    {
        std::lock_guard<std::mutex> guard(can.mutex());
        slcan.cursor.catchUp();
        lost += slcan.cursor.lost();
    }

    const uint8_t flags = (losses.pending(lost) > 0 ? kSlcanLost : 0) |
                          (errors.pending(stats.busErrors) > 0 ? kSlcanBusError : 0);
    losses.reported(lost);
    errors.reported(stats.busErrors);

    return flags;
}

void openSlcan() {
    // One that a client left would hide frames.
    if (client == 0) {
        can.setFilter(IdFilter());
    }

    std::lock_guard<std::mutex> guard(can.mutex());
    slcan.cursor.skipToEnd();
    slcan.cursor.resetLost();
    slcan.open = true;
}

// Whoever uses the adapter already has its bit rate.
bool setSlcanBitrate(uint16_t kbit, const CanStats &stats) {
    if (kbit == stats.bitrateKbit && !stats.detecting && !stats.changing) {
        return true;
    }

    return client == 0 && can.setBitrate(kbit);
}

// Writes what the answer has before its end. Returns false when it isn't done.
bool executeSlcan(const SlcanCommand &command, char (&answer)[8]) {
    using Kind = SlcanCommand::Kind;
    const CanStats stats = can.stats();
    answer[0] = '\0';

    switch (command.kind) {
        case Kind::Unknown:
            return false;
        case Kind::SetBitrate:
            return !slcan.open && setSlcanBitrate(command.bitrateKbit, stats);
        case Kind::Open:
            openSlcan();
            return true;
        case Kind::Close:
            slcan.open = false;
            return true;
        case Kind::Version:
            // The hardware, and the first two numbers of the firmware
            snprintf(answer, sizeof(answer), "V10%u%u", kVersion.firmware[0],
                     kVersion.firmware[1]);
            return true;
        case Kind::SerialNumber:
            // Every adapter has the same one.
            snprintf(answer, sizeof(answer), "NRCB1");
            return true;
        case Kind::Flags:
            snprintf(answer, sizeof(answer), "F%02X", slcanFlags(stats));
            return true;
        case Kind::Timestamps:
            slcan.withTime = command.on;
            return true;
    }

    return false;
}

// Also for some answers after it
bool hasRoomForLine() {
    return Serial.availableForWrite() >= static_cast<int>(3 * kSlcanLineSize);
}

void handleUsb(uint64_t nowUs) {
    while (const char *line = usb.takeLine(nowUs)) {
        const SlcanCommand command = parseSlcan(line);

        if (command.kind != SlcanCommand::Kind::Unknown) {
            // Another program has the port now.
            usb.forget();
            noticeClients();
        } else if (usb.client() != 0) {
            continue;
        }

        char answer[8];
        const bool done = executeSlcan(command, answer);

        // Without room, nobody reads it.
        if (hasRoomForLine()) {
            Serial.print(answer);
            Serial.write(done ? kSlcanOk : kSlcanFailed);
        }
    }

    if (usb.client() != 0) {
        slcan.open = false;
    }
}

// Not yet seen on a device: the library must only use the numbers 0 and 1.
void printConnection() {
    static uint16_t shown = PairingGuard::kNoLink;
    const uint16_t connection = ble.connection();

    // Other programs don't expect this.
    if (connection == shown || slcan.open || usb.client() != 0 || !Serial ||
        !hasRoomForLine()) {
        return;
    }

    shown = connection;

    if (connection != PairingGuard::kNoLink) {
        Serial.printf("# Bluetooth connection %u\r\n", connection);
    }
}

// Writes only what fits, so that this never waits.
void printFrames() {
    while (slcan.open && hasRoomForLine()) {
        CanFrame frame;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            slcan.cursor.catchUp();

            if (slcan.cursor.position() == slcan.cursor.end()) {
                return;
            }

            frame = ring.at(slcan.cursor.position());
            slcan.cursor.advance(1);
        }

        char line[kSlcanLineSize];
        Serial.write(line, formatSlcan(frame, slcan.withTime, line));
    }
}

void updateLed(const CanStats &stats, uint64_t nowUs) {
    static Color shown = {0, 0, 0};

    BusCounts counts;
    counts.received = stats.received;
    counts.sent = stats.sentChanges;
    counts.problems = stats.busErrors + stats.busOffCount;
    counts.detecting = stats.detecting;
    ledEvents.update(counts, led, nowUs);

    if (ble.takePaired()) {
        led.paired(nowUs);
    }

    led.setConnected(client != 0 || (slcan.open && Serial));
    // Already while the button is held, to show that it was long enough
    led.setPairing(button.heldLong() || ble.pairingOpen());
    led.setMayWrite(gate.mayWrite(nowUs));
    // It is closed for a moment when the bit rate changes.
    static uint64_t runningUs = 0;
    runningUs = stats.state == BusState::Running ? nowUs : runningUs;
    led.setBroken(stats.state == BusState::Closed && nowUs - runningUs > 500000);
    const Color color = led.at(nowUs);

    if (color != shown) {
        neopixelWrite(board::kLed, color.red, color.green, color.blue);
        shown = color;
    }
}

void publishStatus(const CanStats &stats, uint64_t nowUs) {
    Status status;
    status.streaming = stream.active();
    status.maySend = gate.mayRead();
    status.secondsToWrite = gate.secondsToWrite(nowUs);
    status.detecting = stats.detecting;
    status.silent = stats.silent;
    status.bus = stats.state;
    status.normalMode = stats.normalMode;
    status.bitrateKbit = stats.bitrateKbit;
    status.txErrors = stats.txErrors;
    status.rxErrors = stats.rxErrors;
    status.busOffCount = stats.busOffCount;
    status.received = stats.received;
    status.sent = stats.sent;
    status.busErrors = stats.busErrors;
    status.lostInDriver = stats.lost;
    status.lostInStream = stream.lost();
    status.uptimeUs = nowUs;
    status.filterMode = stats.filterMode;
    status.filterSize = stats.filterSize;
    status.leftOut = stats.leftOut;

    for (ClientLink *link : links) {
        status.mtuTooSmall =
            link->client() != 0 && link->packetSize() < FrameStream::kMinPacketSize;
        status.inUse = client != 0 && link != active;
        uint8_t out[kStatusSize];
        encodeStatus(status, out);
        link->publishStatus(out);
    }
}

void handleButton(uint64_t nowUs) {
    switch (button.update(digitalRead(board::kButton) == LOW, nowUs)) {
        case Press::None:
            return;
        case Press::Long:
            closeGate();
            usb.disconnect();
            ble.openPairing();
            return;
        case Press::VeryLong:
            closeGate();
            usb.disconnect();

            // That can take a while, so nowUs is too old for the LED.
            if (ble.deleteBonds()) {
                led.bondsDeleted(now());
            } else {
                led.busError(now());
            }
    }
}

}  // namespace

void setup() {
    CanBus::parkTransmitPin();
    pinMode(board::kButton, INPUT_PULLUP);
    neopixelWrite(board::kLed, 0, 0, 0);
    Serial.setTxBufferSize(4096);
    Serial.setRxBufferSize(1024);
    Serial.setTxTimeoutMs(0);
    Serial.begin();
    can.begin();
    ble.begin();
    enableLoopWDT();
}

void loop() {
    static uint64_t statusAtUs = 0;
    static uint32_t busOffTotal = 0;
    const uint64_t nowUs = now();

    ble.update();

    handleUsb(nowUs);

    // The status must not say what the last client did.
    if (noticeClients()) {
        statusAtUs = nowUs;
    }

    handleButton(nowUs);

    for (ClientLink *link : links) {
        if (handleCommand(*link)) {
            statusAtUs = nowUs;
        }
    }

    sendControllerAnswer();
    const CanStats stats = can.stats();

    // CanBus stopped sending by itself then.
    if (stats.busOffTotal != busOffTotal) {
        busOffTotal = stats.busOffTotal;
        gate.busFailed();
        applyGate();
    }

    sendFrames();
    printConnection();
    printFrames();
    updateLed(stats, nowUs);

    // After a command it waits a moment for the new bit rate, so that it isn't old.
    if (nowUs >= statusAtUs && !stats.changing) {
        statusAtUs = nowUs + kStatusIntervalUs;
        publishStatus(stats, nowUs);
    }

    delay(2);
}
