#pragma once

#include <driver/twai.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstdint>
#include <mutex>

#include "bitrate.h"
#include "bitrate_detector.h"
#include "can_frame.h"
#include "frame_ring.h"
#include "status.h"
#include "transmit_gate.h"

struct CanStats {
    BusState state = BusState::Closed;
    bool silent = false;
    bool normalMode = false;
    bool detecting = false;
    uint16_t bitrateKbit = kDefaultBitrateKbit;
    uint8_t txErrors = 0;
    uint8_t rxErrors = 0;
    uint16_t busOffCount = 0;
    uint32_t received = 0;
    uint32_t sent = 0;
    uint32_t busErrors = 0;
    uint32_t lost = 0;
};

// Records the bus from its own task.
//
// Being silent does not depend on the CAN controller's listen-only mode alone,
// because the ESP32-S3 has a bug: it still sends error frames in that mode.
// Espressif's fix for that is turned off in Arduino's SDK. So while listening:
// - the controller's output goes to a pin that isn't connected to anything, and
//   the transceiver's input is an ordinary pin that is kept high (recessive)
// - the fix is applied here and read back from the hardware
class CanBus {
public:
    explicit CanBus(FrameRing &ring) : ring_(ring) {}

    // Call this first after the start. Keeps the transceiver silent.
    static void parkTransmitPin();

    void begin();

    // Protects the ring. Hold it only briefly.
    std::mutex &mutex() { return mutex_; }

    CanStats stats();
    bool setBitrate(uint16_t kbit);
    bool detectBitrate();
    // Also clears the ring.
    void clear();

    // The bus is only opened for sending until this time. The CAN task closes
    // it then without being told. 0 closes it now.
    void allowSendingUntil(uint64_t timeUs);

    // The only way to send. Refuses everything that the gate doesn't permit.
    // Nothing calls this in version 1.
    bool send(const CanFrame &frame, const TransmitGate &gate);

private:
    struct Request {
        enum class Kind : uint8_t { SetBitrate, Detect, Send } kind;
        uint16_t bitrateKbit;
        CanFrame frame;
    };

    static void run(void *self);
    void step();
    void handleRequests(uint64_t nowUs);
    void transmit(const CanFrame &frame);
    void receive();
    void checkDriver(uint64_t nowUs);
    void countProblems(const twai_status_info_t &info);
    void detect(uint64_t nowUs);
    bool open(bool normal);
    void close(BusState reason);
    void record(CanFrame frame, bool sent);

    FrameRing &ring_;
    QueueHandle_t requests_ = nullptr;

    // Shared, protected by mutex_
    std::mutex mutex_;
    CanStats stats_;
    uint64_t sendingUntilUs_ = 0;

    // Only used by the task
    BitrateDetector detector_;
    uint16_t bitrateKbit_ = kDefaultBitrateKbit;
    bool open_ = false;
    bool normal_ = false;
    bool sending_ = false;
    CanFrame sendingFrame_;
    uint64_t retryAtUs_ = 0;
    uint32_t receivedHere_ = 0;
    // The driver's counters, which start again each time it is opened
    uint32_t driverLost_ = 0;
    uint32_t driverErrors_ = 0;
};
