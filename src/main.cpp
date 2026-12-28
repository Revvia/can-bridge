#include <Arduino.h>
#include <esp_timer.h>

#include <array>
#include <mutex>

#include "ble_link.h"
#include "board.h"
#include "button.h"
#include "bytes.h"
#include "can_bus.h"
#include "candump.h"
#include "command.h"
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

// The frames that may be sent. It must stay empty until it was measured which
// frames only read from the controller. The check below makes sure that this isn't
// changed by accident.
constexpr std::array<AllowedFrame, 0> kAllowedFrames = {};
static_assert(kAllowedFrames.empty(), "Version 1 must not send anything");

constexpr Version kVersion = {
    {1, 0, 0},
    kRingCapacity,
    kFindsBitrate | kSendsHistory | (kAllowedFrames.empty() ? 0u : kCanSend),
};

CanFrame storage[kRingCapacity];
FrameRing ring(storage, kRingCapacity);
CanBus can(ring);
FrameStream stream(ring);
FrameCursor usbCursor(ring);
TransmitGate gate(kAllowedFrames.data(), kAllowedFrames.size());
BleLink ble;
Button button;
LedPatterns led;
LedEvents ledEvents;
FilterDraft filterDraft;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

void closeGate() {
    gate.disarm();
    can.allowSendingUntil(0);
}

CommandResult execute(const Command &command, uint32_t client) {
    switch (command.kind) {
        case CommandKind::Version:
            return CommandResult::Ok;
        case CommandKind::SetBitrate: {
            if (gate.armed(now())) {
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
        case CommandKind::SetMode: {
            if (!command.transmit) {
                closeGate();

                return CommandResult::Ok;
            }

            // CanBus checks the bit rate again by itself.
            const CommandResult result = gate.arm(
                client, command.seconds, can.stats().rateProven, now());

            if (result == CommandResult::Ok) {
                can.allowSendingUntil(gate.openUntilUs());
            }

            return result;
        }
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
    }

    return CommandResult::UnknownCommand;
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
    }

    uint8_t answer[2 + kVersionSize];
    static_assert(sizeof(answer) <= 20, "Must fit into the smallest MTU");
    ByteWriter writer(answer);
    writer.u8((raw.length > 0 ? raw.data[0] : 0) | 0x80);
    writer.u8(static_cast<uint8_t>(result));

    if (result == CommandResult::Ok && command.kind == CommandKind::Version) {
        encodeVersion(kVersion, writer);
    }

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
    counts.sent = stats.sent;
    counts.problems = stats.busErrors + stats.busOffCount;
    counts.detecting = stats.detecting;
    ledEvents.update(counts, led, nowUs);

    if (ble.takePaired()) {
        led.paired(nowUs);
    }

    led.setConnected(ble.client() != 0);
    // Already while the button is held, to show that it was long enough
    led.setPairing(button.heldLong() || ble.pairingOpen());
    led.setArmed(gate.armed(nowUs));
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
    status.armed = gate.armed(nowUs);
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
            if (!gate.armed(nowUs)) {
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

    const CanStats stats = can.stats();

    if (stats.busOffCount != busOffCount) {
        busOffCount = stats.busOffCount;
        closeGate();
    }

    sendFrames();
    printConnection();
    printFrames(stats);
    updateLed(stats, nowUs);

    if (nowUs >= statusAtUs) {
        statusAtUs = nowUs + kStatusIntervalUs;
        publishStatus(stats, nowUs);
    }

    delay(2);
}
