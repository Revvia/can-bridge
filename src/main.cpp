#include <Arduino.h>
#include <esp_timer.h>

#include <algorithm>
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
#include "led_patterns.h"
#include "status.h"
#include "transmit_gate.h"

namespace {

constexpr uint8_t kVersion[] = {1, 0, 0};
constexpr size_t kRingCapacity = 4096;
constexpr uint64_t kStatusIntervalUs = 1000000;
constexpr int kPacketsPerLoop = 3;

// The frames that may be sent. It must stay empty until it was measured which
// frames only read from the controller. The check below makes sure that this isn't
// changed by accident.
constexpr std::array<AllowedFrame, 0> kAllowedFrames = {};
static_assert(kAllowedFrames.empty(), "Version 1 must not send anything");

CanFrame storage[kRingCapacity];
FrameRing ring(storage, kRingCapacity);
CanBus can(ring);
FrameStream stream(ring);
FrameCursor usbCursor(ring);
TransmitGate gate(kAllowedFrames.data(), kAllowedFrames.size());
BleLink ble;
Button button;
LedPatterns led;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

void closeGate() {
    gate.disarm();
    can.allowSendingUntil(0);
}

CommandResult execute(const Command &command) {
    switch (command.kind) {
        case CommandKind::Version:
            return CommandResult::Ok;
        case CommandKind::SetBitrate: {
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
            usbCursor.skipToEnd();

            return CommandResult::Ok;
        }
        case CommandKind::SetMode: {
            if (!command.transmit) {
                closeGate();

                return CommandResult::Ok;
            }

            const CommandResult result = gate.arm(command.seconds, now());

            if (result == CommandResult::Ok) {
                can.allowSendingUntil(gate.openUntilUs());
            }

            return result;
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

    Command command;
    CommandResult result = parseCommand(raw.data, raw.length, command);

    if (result == CommandResult::Ok) {
        result = execute(command);
    }

    uint8_t answer[9];
    ByteWriter writer(answer);
    writer.u8((raw.length > 0 ? raw.data[0] : 0) | 0x80);
    writer.u8(static_cast<uint8_t>(result));

    if (result == CommandResult::Ok && command.kind == CommandKind::Version) {
        for (const uint8_t part : kVersion) {
            writer.u8(part);
        }

        writer.u8(kStatusVersion);
        writer.u8(FrameStream::kFormatVersion);
        writer.u16(kRingCapacity);
    }

    ble.answer(answer, writer.size());

    return true;
}

void sendFrames() {
    static uint8_t packet[BleLink::kMaxPacketSize];

    for (int i = 0; i < kPacketsPerLoop && ble.wantsFrames(); i++) {
        const uint32_t lostEarlier = can.stats().lost;
        size_t size;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            size = stream.build(packet, ble.packetSize(), lostEarlier, now());
        }

        if (size == 0 || !ble.sendFrames(packet, size)) {
            return;
        }

        stream.commit();
    }
}

// Writes to USB only when a computer reads it and only what fits, so that this
// never waits.
void printFrames(const CanStats &stats) {
    static uint32_t reportedLost = 0;
    const uint32_t lost = usbCursor.lost() + stats.lost;

    if (!Serial) {
        std::lock_guard<std::mutex> guard(can.mutex());
        usbCursor.skipToEnd();
        reportedLost = lost;
        return;
    }

    // After clearing, the count starts again.
    reportedLost = std::min(reportedLost, lost);

    if (lost != reportedLost && Serial.availableForWrite() >=
                                    static_cast<int>(kCandumpLineSize)) {
        // Programs that read candump files skip lines like this.
        Serial.printf("# lost %lu frames\n",
                      static_cast<unsigned long>(lost - reportedLost));
        reportedLost = lost;
    }

    while (Serial.availableForWrite() >= static_cast<int>(kCandumpLineSize)) {
        CanFrame frame;

        {
            std::lock_guard<std::mutex> guard(can.mutex());
            usbCursor.catchUp();

            if (usbCursor.position() == usbCursor.end()) {
                return;
            }

            frame = ring.at(usbCursor.position());
            usbCursor.advance(1);
        }

        char line[kCandumpLineSize];
        Serial.write(line, formatCandump(frame, line));
    }
}

void updateLed(const CanStats &stats, uint64_t nowUs) {
    static CanStats last;
    static Color shown = {0, 0, 0};

    if (stats.received != last.received) {
        led.received(nowUs);
    }

    if (stats.sent != last.sent) {
        led.sent(nowUs);
    }

    // Trying other bit rates gives errors that mean nothing.
    if (!stats.detecting && (stats.busErrors != last.busErrors ||
                             stats.busOffCount != last.busOffCount)) {
        led.busError(nowUs);
    }

    last = stats;
    led.setConnected(ble.connected());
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
        ble.connected() && ble.packetSize() < FrameStream::kMinPacketSize;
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
    uint8_t out[kStatusSize];
    encodeStatus(status, out);
    ble.publishStatus(out, sizeof(out));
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

    if (button.update(digitalRead(board::kButton) == LOW, nowUs)) {
        gate.buttonPressed(nowUs);
        can.allowSendingUntil(gate.armed(nowUs) ? gate.openUntilUs() : 0);
    }

    if (ble.takeDisconnected()) {
        closeGate();
        stream.stop();
    }

    if (handleCommand()) {
        statusAtUs = nowUs;
    }

    const CanStats stats = can.stats();

    if (stats.busOffCount != busOffCount) {
        busOffCount = stats.busOffCount;
        closeGate();
    }

    sendFrames();
    printFrames(stats);
    updateLed(stats, nowUs);

    if (nowUs >= statusAtUs) {
        statusAtUs = nowUs + kStatusIntervalUs;
        publishStatus(stats, nowUs);
    }

    delay(2);
}
