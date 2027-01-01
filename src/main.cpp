#include <Arduino.h>
#include <esp_timer.h>

#include <cstdio>
#include <cstring>
#include <iterator>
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
#include "usb_serial.h"
#include "version.h"

namespace {

constexpr size_t kRingCapacity = 4096;
constexpr uint64_t kStatusIntervalUs = 1000000;
constexpr int kPacketsPerLoop = 3;
constexpr int kUsbBytesPerLoop = 1024;
constexpr size_t kSlcanLinesAtOnce = 16;
// Each time around the loop, far more than a bus can have. Without an end, a bus that is as
// fast as USB would stop everything else.
constexpr int kSlcanWritesPerLoop = 16;
// Frames leave room for this many answers.
constexpr size_t kSlcanAnswers = 16;
// When nobody took a frame for so long, the other program on USB is probably gone.
constexpr uint64_t kSlcanPatienceUs = 5000000;
// When no frame went out for so long, nobody on the bus confirms them. The longest frame takes
// 16 ms at 10 kbit/s.
constexpr uint64_t kSendPatienceUs = 100000;
// What a program wrote before it closed the port can arrive this much later.
constexpr uint64_t kLastInputUs = 50000;

using Press = Button::Press;

constexpr Version kVersion = {{2, 2, 0}, kRingCapacity, kFeatures};

CanFrame storage[kRingCapacity];
FrameRing ring(storage, kRingCapacity);
CanBus can(ring);
FrameStream stream(ring);
TransmitGate gate;
BleLink ble;
UsbSerial serial;

class : public UsbPort {
public:
    // How many more bytes this round of loop() takes. A program that floods the port must
    // not hold up the rest.
    int budget = 0;

    int read() override { return budget-- > 0 ? serial.read() : -1; }
    size_t room() override { return serial.room(); }
    void write(const char *data, size_t size) override { serial.write(data, size); }
} usbPort;

UsbLink usb(usbPort);
ClientLink *const links[] = {&ble, &usb};
// The one that may use the adapter, and its client. The other link can have a client
// that waits.
ClientLink *active = nullptr;
uint32_t client = 0;

// Another program on USB. When it only listens, it changes nothing for the client. When it
// may send, it uses the adapter like a client.
struct {
    bool open = false;
    // Only listening, and whether the next Open is for that
    bool silent = false;
    bool opensSilent = false;
    // The bit rate isn't the one that it asked for: it was refused, or a client changed it.
    // Most programs don't notice that.
    bool wrongBitrate = false;
    // Until then, something can still arrive from a program that closed the port.
    uint64_t thereUntilUs = 0;
    bool withTime = false;
    FrameCursor cursor{ring};
    // When there was room for a frame
    uint64_t roomAtUs = 0;
    // What F said last
    LossReport overtaken;
    LossReport lostInDriver;
    LossReport busErrors;
    // Frames that it wanted to send while too many waited, since it asked with F
    bool sendFull = false;
    // When there was room for a frame to send. Each one that goes out makes some.
    uint64_t sendRoomAtUs = 0;

    // Begins with the next frame, and without losses. Call it with the lock.
    void skip() {
        cursor.skipToEnd();
        cursor.resetLost();
        overtaken = LossReport();
    }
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

    // The controller only knows one bit rate. CanBus checks it again by itself.
    const CanStats stats = can.stats();
    const bool rateProven = stats.bitrateKbit == ControllerTalk::kBitrateKbit &&
                            stats.rateProven;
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

            slcan.wrongBitrate = true;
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
            slcan.skip();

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

bool isSlcanRead(uint64_t nowUs) {
    return slcan.open && serial.connected() && nowUs - slcan.roomAtUs < kSlcanPatienceUs;
}

// Also when it doesn't read: some programs only send.
bool slcanWantsToSend() {
    return slcan.open && !slcan.silent && !slcan.wrongBitrate;
}

bool slcanMaySend() { return client == 0 && slcanWantsToSend(); }

// Whoever came first uses the adapter until the connection ends. Nothing that one client
// began goes on with the next one. Returns true when somebody came or left.
bool noticeClients() {
    static uint32_t known[std::size(links)] = {};
    static bool wasTaken = false;
    bool changed = false;

    for (size_t i = 0; i < std::size(links); i++) {
        const uint32_t current = links[i]->client();
        changed = changed || current != known[i];
        known[i] = current;
    }

    if (active != nullptr && active->client() == client) {
        return changed;
    }

    const bool taken = slcanWantsToSend();
    changed = changed || taken != wasTaken;
    wasTaken = taken;

    if (active == nullptr && !changed) {
        return false;
    }

    client = 0;
    active = nullptr;

    for (size_t i = 0; i < std::size(links) && client == 0 && !taken; i++) {
        client = known[i];
        active = client != 0 ? links[i] : nullptr;
    }

    closeGate();
    gate.setClient(client);
    stream.stop();
    filterDraft.cancel();

    // The other program didn't ask for the filter that is left.
    if (client == 0 && slcan.open) {
        can.setFilter(IdFilter());
    }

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

// The problems since the last question, or since it was opened
uint8_t slcanFlags(const CanStats &stats) {
    uint32_t overtaken;

    {
        std::lock_guard<std::mutex> guard(can.mutex());

        if (slcan.open) {
            slcan.cursor.catchUp();
        }

        overtaken = slcan.cursor.lost();
    }

    const bool lost = slcan.overtaken.pending(overtaken) > 0 ||
                      slcan.lostInDriver.pending(stats.lost) > 0;
    const bool errors = slcan.busErrors.pending(stats.busErrors) > 0;
    const bool sendFull = slcan.sendFull;
    slcan.sendFull = false;
    slcan.overtaken.reported(overtaken);
    slcan.lostInDriver.reported(stats.lost);
    slcan.busErrors.reported(stats.busErrors);

    return (sendFull ? kSlcanSendFull : 0) | (lost ? kSlcanLost : 0) |
           (errors ? kSlcanBusError : 0);
}

// Call this after every change of slcan.
void applySlcan() {
    noticeClients();
    can.allowAnyFrame(slcanMaySend());
}

void closeSlcan() {
    slcan.open = false;
    applySlcan();
}

void openSlcan(bool silent, const CanStats &stats) {
    // One that a client left would hide frames.
    if (client == 0) {
        can.setFilter(IdFilter());
    }

    {
        std::lock_guard<std::mutex> guard(can.mutex());
        slcan.skip();
    }

    slcan.lostInDriver.reported(stats.lost);
    slcan.busErrors.reported(stats.busErrors);
    slcan.sendFull = false;
    slcan.roomAtUs = now();
    slcan.silent = silent;
    slcan.open = true;
    applySlcan();
}

bool sendSlcan(const CanFrame &frame) {
    if (!slcanMaySend()) {
        return false;
    }

    CanFrame own = frame;
    own.fromSlcan = true;
    const bool sent = can.send(own);
    slcan.sendFull = slcan.sendFull || !sent;

    return sent;
}

// Whoever uses the adapter already has its bit rate.
bool setSlcanBitrate(uint16_t kbit, const CanStats &stats) {
    const bool isSame = kbit == stats.bitrateKbit && !stats.detecting && !stats.changing;
    const bool done = isSame || (kbit != 0 && client == 0 && can.setBitrate(kbit));
    slcan.wrongBitrate = !done;
    applySlcan();

    return done;
}

// Whether the next line should wait on USB, so that a program that sends faster than the bus
// is slowed down instead of losing frames.
bool mustSlcanWait(uint64_t nowUs) {
    if (!slcanMaySend() || can.hasRoomToSend()) {
        slcan.sendRoomAtUs = nowUs;
        return false;
    }

    return nowUs - slcan.sendRoomAtUs < kSendPatienceUs;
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
            return setSlcanBitrate(command.bitrateKbit, stats);
        case Kind::Open:
            // It would disturb the bus. Only listening is fine.
            if (slcan.wrongBitrate && !slcan.opensSilent) {
                closeSlcan();
                return false;
            }

            openSlcan(slcan.opensSilent, stats);
            return true;
        case Kind::Listen:
            openSlcan(true, stats);
            return true;
        case Kind::SetSilent:
            if (slcan.open) {
                return false;
            }

            slcan.opensSilent = command.on;
            return true;
        case Kind::Close:
            closeSlcan();
            return true;
        case Kind::Send:
            snprintf(answer, sizeof(answer), command.frame.extended ? "Z" : "z");
            return sendSlcan(command.frame);
        case Kind::Version:
            // The hardware, and the first two numbers of the firmware. Each has one digit.
            snprintf(answer, sizeof(answer), "V10%X%X", kVersion.firmware[0],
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
    return serial.room() >= 3 * kSlcanLineSize;
}

bool hasRoomForFrames() {
    return serial.room() >= (kSlcanAnswers + 1) * kSlcanLineSize;
}

void handleUsb(uint64_t nowUs) {
    usbPort.budget = kUsbBytesPerLoop;
    bool isWaiting = false;

    if (serial.connected()) {
        slcan.thereUntilUs = nowUs + kLastInputUs;
    }

    while (!(isWaiting = mustSlcanWait(nowUs))) {
        const char *line = usb.takeLine(nowUs);

        if (line == nullptr) {
            break;
        }

        slcan.thereUntilUs = nowUs + kLastInputUs;
        const SlcanCommand command = parseSlcan(line);

        // A frame is no sign of another program: it has to open the bus first.
        if (command.kind != SlcanCommand::Kind::Unknown &&
            command.kind != SlcanCommand::Kind::Send) {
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
            serial.write(answer, done ? strlen(answer) : 0);
            serial.write(done ? &kSlcanOk : &kSlcanFailed, 1);
        }
    }

    if (slcan.open && usb.client() != 0) {
        closeSlcan();
    }

    // The program is gone. The next one that opens the port may want to send at another bit
    // rate, or nothing at all, so it has to say that first.
    if (!isWaiting && nowUs >= slcan.thereUntilUs) {
        slcan.silent = true;
        slcan.opensSilent = false;
        slcan.wrongBitrate = false;
        slcan.withTime = false;
    }
}

// Not yet seen on a device: the library must only use the numbers 0 and 1.
void printConnection() {
    static uint16_t shown = PairingGuard::kNoLink;
    const uint16_t connection = ble.connection();

    // Other programs don't expect this.
    if (connection == shown || slcan.open || usb.client() != 0 || !serial.connected() ||
        !hasRoomForLine()) {
        return;
    }

    shown = connection;

    if (connection != PairingGuard::kNoLink) {
        char line[40];
        const int size =
            snprintf(line, sizeof(line), "# Bluetooth connection %u\r\n", connection);
        serial.write(line, size);
    }
}

// Writes only what fits, so that this never waits.
void printFrames(uint64_t nowUs) {
    if (hasRoomForFrames()) {
        slcan.roomAtUs = nowUs;
    }

    for (int i = 0; i < kSlcanWritesPerLoop && slcan.open && hasRoomForFrames(); i++) {
        CanFrame frames[kSlcanLinesAtOnce];
        const size_t room = serial.room() / kSlcanLineSize - kSlcanAnswers;
        size_t count = 0;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            slcan.cursor.catchUp();

            while (count < std::min(room, kSlcanLinesAtOnce) &&
                   slcan.cursor.position() != slcan.cursor.end()) {
                frames[count++] = ring.at(slcan.cursor.position());
                slcan.cursor.advance(1);
            }
        }

        if (count == 0) {
            return;
        }

        // Each write wakes another task, which is too slow for every single line.
        char lines[kSlcanLinesAtOnce * kSlcanLineSize];
        size_t size = 0;

        for (size_t j = 0; j < count; j++) {
            if (!frames[j].fromSlcan) {
                size += formatSlcan(frames[j], slcan.withTime, lines + size);
            }
        }

        serial.write(lines, size);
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

    led.setConnected(client != 0 || isSlcanRead(nowUs));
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
        status.inUse = slcanMaySend() || (client != 0 && link != active);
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
    serial.begin();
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

    // Also changes when a phone comes or goes, or when the other program closes the port.
    can.allowAnyFrame(slcanMaySend());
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
    printFrames(nowUs);
    updateLed(stats, nowUs);

    // After a command it waits a moment for the new bit rate, so that it isn't old.
    if (nowUs >= statusAtUs && !stats.changing) {
        statusAtUs = nowUs + kStatusIntervalUs;
        publishStatus(stats, nowUs);
    }

    delay(2);
}
