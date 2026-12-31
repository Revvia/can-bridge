#include <Arduino.h>
#include <esp_timer.h>

#include <cstring>
#include <mutex>

#include "ble_link.h"
#include "board.h"
#include "button.h"
#include "bytes.h"
#include "can_bus.h"
#include "candump.h"
#include "command.h"
#include "controller_talk.h"
#include "frame_ring.h"
#include "frame_stream.h"
#include "id_filter.h"
#include "led_events.h"
#include "led_patterns.h"
#include "loss_report.h"
#include "status.h"
#include "transmit_gate.h"
#include "version.h"

namespace {

constexpr size_t kRingCapacity = 4096;
constexpr uint64_t kStatusIntervalUs = 1000000;
constexpr int kPacketsPerLoop = 3;

using Press = Button::Press;

constexpr Version kVersion = {{2, 0, 0}, kRingCapacity, kFeatures};

CanFrame storage[kRingCapacity];
FrameRing ring(storage, kRingCapacity);
CanBus can(ring);
FrameStream stream(ring);
FrameCursor usbCursor(ring);
TransmitGate gate;
BleLink ble;
Button button;
LedPatterns led;
LedEvents ledEvents;
FilterDraft filterDraft;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

void closeGate() {
    gate.close();
    can.allowSendingUntil(0);
}

CommandResult setPermission(const Command &command, uint32_t client) {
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
            ? gate.allowReading(client, rateProven, now())
            : gate.allowWriting(client, command.seconds, rateProven, now());

    if (result == CommandResult::Ok) {
        can.allowSendingUntil(gate.openUntilUs());
    }

    return result;
}

// Ok means that the answer comes later, from sendControllerAnswer().
CommandResult askController(ControllerRequest::Kind kind, const Command &command,
                            uint32_t client) {
    const bool changes = kind == ControllerRequest::Kind::Write ||
                         kind == ControllerRequest::Kind::Restart;

    if (!(changes ? gate.mayWrite(now()) : gate.mayRead(now()))) {
        return CommandResult::NeedsButton;
    }

    if (kind == ControllerRequest::Kind::Read &&
        ble.packetSize() < kAnswerStart + kSettingsSize) {
        return CommandResult::MtuTooSmall;
    }

    ControllerRequest request;
    request.kind = kind;
    request.client = client;
    request.liveKind = command.liveKind;
    memcpy(request.settings, command.settings, kSettingsSize);

    return can.ask(request) ? CommandResult::Ok : CommandResult::Busy;
}

CommandResult execute(const Command &command, uint32_t client) {
    switch (command.kind) {
        case CommandKind::Version:
            return CommandResult::Ok;
        case CommandKind::SetBitrate: {
            if (gate.mayRead(now())) {
                return CommandResult::Busy;
            }

            // An earlier press isn't good for another bit rate.
            closeGate();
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
            usbCursor.skipToEnd();
            usbCursor.resetLost();

            return CommandResult::Ok;
        }
        case CommandKind::SetMode:
            return setPermission(command, client);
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
            return askController(ControllerRequest::Kind::Read, command, client);
        case CommandKind::ReadLive:
            return askController(ControllerRequest::Kind::Live, command, client);
        case CommandKind::WriteSettings:
            return askController(ControllerRequest::Kind::Write, command, client);
        case CommandKind::Restart:
            return askController(ControllerRequest::Kind::Restart, command, client);
    }

    return CommandResult::UnknownCommand;
}

bool isForController(CommandKind kind) {
    return kind == CommandKind::ReadSettings || kind == CommandKind::ReadLive ||
           kind == CommandKind::WriteSettings || kind == CommandKind::Restart;
}

CommandKind commandOf(ControllerRequest::Kind kind) {
    switch (kind) {
        case ControllerRequest::Kind::Read:
            return CommandKind::ReadSettings;
        case ControllerRequest::Kind::Live:
            return CommandKind::ReadLive;
        case ControllerRequest::Kind::Write:
            return CommandKind::WriteSettings;
        case ControllerRequest::Kind::Restart:
            break;
    }

    return CommandKind::Restart;
}

void sendControllerAnswer() {
    ControllerAnswer answer;

    // Not for a client that didn't ask
    if (!can.takeAnswer(answer) || answer.client != ble.client()) {
        return;
    }

    uint8_t out[kAnswerStart + sizeof(answer.data)];
    ByteWriter writer(out);
    encodeAnswer(static_cast<uint8_t>(commandOf(answer.kind)), answer.result,
                 kVersion, writer);
    memcpy(out + kAnswerStart, answer.data, answer.size);
    ble.answer(out, kAnswerStart + answer.size);
}

// Returns true when there was a command.
bool handleCommand() {
    BleLink::RawCommand raw;

    if (!ble.takeCommand(raw)) {
        return false;
    }

    // It came from a client that is gone or not trusted anymore.
    if (raw.client == 0 || raw.client != ble.client()) {
        return false;
    }

    Command command;
    CommandResult result = parseCommand(raw.data, raw.length, command);

    if (result == CommandResult::Ok) {
        result = execute(command, raw.client);

        if (result == CommandResult::Ok && isForController(command.kind)) {
            return true;
        }
    }

    uint8_t answer[kMaxAnswerSize];
    ByteWriter writer(answer);
    encodeAnswer(raw.length > 0 ? raw.data[0] : 0, result, kVersion, writer);
    ble.answer(answer, writer.size());

    return true;
}

void sendFrames() {
    static uint8_t packet[BleLink::kMaxPacketSize];

    for (int i = 0; i < kPacketsPerLoop && ble.wantsFrames(); i++) {
        const CanStats stats = can.stats();
        size_t size;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            size = stream.build(packet, ble.packetSize(), stats.lost,
                                stats.leftOut, now());
        }

        if (size == 0 || !ble.sendFrames(packet, size)) {
            return;
        }

        stream.commit();
    }
}

bool hasRoomForLine() {
    return Serial.availableForWrite() >= static_cast<int>(kCandumpLineSize);
}

// Programs that read candump files skip lines that begin with #. None of them may be
// longer than kCandumpLineSize.
const char *filterRemark(FilterMode mode) {
    switch (mode) {
        case FilterMode::Everything:
            return "# ID filter off: everything is recorded\n";
        case FilterMode::OnlyListed:
            return "# ID filter on: only the listed IDs are recorded\n";
        case FilterMode::AllExceptListed:
            return "# ID filter on: all except the listed IDs are recorded\n";
    }

    return "";
}

// Not yet seen on a device: the library must only use the numbers 0 and 1.
void printConnection() {
    static uint16_t shown = PairingGuard::kNoLink;
    const uint16_t connection = ble.connection();

    if (connection == shown || !Serial || !hasRoomForLine()) {
        return;
    }

    shown = connection;

    if (connection != PairingGuard::kNoLink) {
        Serial.printf("# Bluetooth connection %u\n", connection);
    }
}

// Writes to USB only when a computer reads it and only what fits, so that this
// never waits.
void printFrames(const CanStats &stats) {
    static LossReport lossReport;
    static FilterMode filterMode = FilterMode::Everything;
    const uint32_t lost = usbCursor.lost() + stats.lost;

    if (!Serial) {
        std::lock_guard<std::mutex> guard(can.mutex());
        usbCursor.skipToEnd();
        lossReport.reported(lost);
        filterMode = FilterMode::Everything;
        return;
    }

    const uint32_t newLost = lossReport.pending(lost);

    if (newLost > 0 && hasRoomForLine()) {
        Serial.printf("# lost %lu frames\n",
                      static_cast<unsigned long>(newLost));
        lossReport.reported(lost);
    }

    while (hasRoomForLine()) {
        CanFrame frame;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            usbCursor.catchUp();

            if (usbCursor.position() == usbCursor.end()) {
                return;
            }

            frame = ring.at(usbCursor.position());

            if (frame.filterMode == filterMode) {
                usbCursor.advance(1);
            }
        }

        // The frame itself comes in the next round.
        if (frame.filterMode != filterMode) {
            filterMode = frame.filterMode;
            Serial.print(filterRemark(filterMode));
            continue;
        }

        char line[kCandumpLineSize];
        Serial.write(line, formatCandump(frame, line));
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

    led.setConnected(ble.client() != 0);
    // Already while the button is held, to show that it was long enough
    led.setPairing(button.heldLong() || ble.pairingOpen());
    led.setArmed(gate.mayWrite(nowUs));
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
    status.maySend = gate.mayRead(nowUs);
    status.secondsToWrite = gate.secondsToWrite(nowUs);
    status.mtuTooSmall =
        ble.client() != 0 && ble.packetSize() < FrameStream::kMinPacketSize;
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
    uint8_t out[kStatusSize];
    encodeStatus(status, out);
    ble.publishStatus(out);
}

void handleButton(uint64_t nowUs) {
    switch (button.update(digitalRead(board::kButton) == LOW, nowUs)) {
        case Press::None:
            return;
        case Press::Short:
            gate.buttonPressed(nowUs);

            // A press opens nothing. It only allows the command that does.
            if (!gate.mayRead(nowUs)) {
                can.allowSendingUntil(0);
            }

            return;
        case Press::Long:
            closeGate();
            ble.openPairing();
            return;
        case Press::VeryLong:
            closeGate();

            // That can take a while, so nowUs is too old for the LED.
            if (ble.deleteBonds()) {
                led.bondsDeleted(now());
            } else {
                led.busError(now());
            }
    }
}

// Nothing that one client began goes on with the next one.
void noticeOtherClient() {
    static uint32_t lastClient = 0;
    const uint32_t client = ble.client();

    if (client != lastClient) {
        lastClient = client;
        closeGate();
        gate.setClient(client);
        stream.stop();
        filterDraft.cancel();
    }
}

}  // namespace

void setup() {
    CanBus::parkTransmitPin();
    pinMode(board::kButton, INPUT_PULLUP);
    neopixelWrite(board::kLed, 0, 0, 0);
    Serial.setTxBufferSize(4096);
    Serial.setTxTimeoutMs(0);
    Serial.begin();
    can.begin();
    ble.begin();
    enableLoopWDT();
}

void loop() {
    static uint64_t statusAtUs = 0;
    static uint16_t busOffCount = 0;
    const uint64_t nowUs = now();

    ble.update();
    noticeOtherClient();
    handleButton(nowUs);

    if (handleCommand()) {
        statusAtUs = nowUs;
    }

    sendControllerAnswer();
    const CanStats stats = can.stats();

    if (stats.busOffCount != busOffCount) {
        busOffCount = stats.busOffCount;
        closeGate();
    }

    sendFrames();
    printConnection();
    printFrames(stats);
    updateLed(stats, nowUs);

    // After a command it waits a moment for the new bit rate, so that it isn't old.
    if (nowUs >= statusAtUs && !stats.changing) {
        statusAtUs = nowUs + kStatusIntervalUs;
        publishStatus(stats, nowUs);
    }

    delay(2);
}
