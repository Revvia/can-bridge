#pragma once

#include <driver/twai.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstdint>
#include <mutex>

#include "bitrate.h"
#include "bitrate_detector.h"
#include "can_frame.h"
#include "controller_talk.h"
#include "frame_ring.h"
#include "id_filter.h"
#include "rate_proof.h"
#include "status.h"

struct CanStats {
    BusState state = BusState::Closed;
    bool silent = false;
    bool normalMode = false;
    bool detecting = false;
    // A new bit rate or a search was accepted, but the task hasn't begun it yet.
    bool changing = false;
    uint16_t bitrateKbit = kDefaultBitrateKbit;
    uint8_t txErrors = 0;
    uint8_t rxErrors = 0;
    uint16_t busOffCount = 0;
    // The same since the start. clear() doesn't change it.
    uint32_t busOffTotal = 0;
    uint32_t received = 0;
    uint32_t sent = 0;
    // Of the sent ones, those that write settings or restart the controller
    uint32_t sentChanges = 0;
    uint32_t busErrors = 0;
    uint32_t lost = 0;
    // Received, but the ID filter didn't want them
    uint32_t leftOut = 0;
    FilterMode filterMode = FilterMode::Everything;
    uint8_t filterSize = 0;
    // Enough frames without an error just now, or before it was opened for the controller.
    // Needed for that.
    bool rateProven = false;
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

    // From the next frame on. This only chooses what is kept in memory. The CAN
    // hardware doesn't know about it, so the bus isn't touched, and finding the
    // bit rate still sees every frame.
    void setFilter(const IdFilter &filter);

    // The bus is only opened for sending while that is allowed, and only when the bit
    // rate is proven. Changing the bit rate and bus-off also end it. A write or a
    // restart can wait, and must have begun before writeUntilUs. What has begun may go
    // on after that, because half of a write is worse. When nothing is allowed,
    // everything ends, also a waiting request, and also when something is allowed again
    // right after that.
    void allow(bool sending, uint64_t writeUntilUs);

    // The only way to send. The caller checks whether the client may do this. Frames
    // are only made in ControllerTalk, and always have its ID. Returns false when
    // another request isn't finished. Otherwise there is always an answer later.
    bool ask(const ControllerRequest &request);
    bool takeAnswer(ControllerAnswer &answer);

    // For programs that may send whatever they like, as with other CAN adapters. While this
    // is on, the bus is open normally, at any bit rate and without a proof for it. What
    // still waits when it is turned off gets a moment to go out.
    void allowAnyFrame(bool allowed);
    // Returns false when that isn't allowed, or when too many frames wait.
    bool send(const CanFrame &frame);
    bool hasRoomToSend();

    // What the task does again and again. Public for the tests.
    void step();

private:
    struct Request {
        enum class Kind : uint8_t { SetBitrate, Detect } kind;
        uint16_t bitrateKbit;
    };

    enum class Mode : uint8_t {
        Silent,
        // Only ControllerTalk sends.
        Controller,
        // Only send() sends.
        AnyFrame,
    };

    // In the driver, and before it
    static constexpr uint32_t kDriverQueue = 32;
    static constexpr uint32_t kOutbox = 256;

    static void run(void *self);
    bool requestRate(const Request &request);
    Mode wantedMode(uint64_t nowUs);
    bool handleRequests(uint64_t nowUs);
    void talk(uint64_t nowUs);
    void transmit(const uint8_t (&data)[8]);
    void sendWaiting();
    void checkSent();
    void countSent();
    void receive();
    void checkDriver(uint64_t nowUs);
    void countProblems(const twai_status_info_t &info);
    void detect(uint64_t nowUs);
    bool open(Mode mode);
    void close(BusState reason);
    void record(CanFrame frame, bool sent);

    FrameRing &ring_;
    QueueHandle_t requests_ = nullptr;
    QueueHandle_t outbox_ = nullptr;

    // Shared, protected by mutex_
    std::mutex mutex_;
    CanStats stats_;
    bool sendingAllowed_ = false;
    uint64_t writeUntilUs_ = 0;
    bool anyFrameAllowed_ = false;
    // What waits may still go out until then.
    uint64_t anyFrameUntilUs_ = 0;
    // A waiting request has to end.
    bool cancel_ = false;
    IdFilter filter_;
    // Set until the task takes it
    bool hasRequest_ = false;
    ControllerRequest request_;
    // From ask() until takeAnswer()
    bool asked_ = false;
    bool hasAnswer_ = false;
    ControllerAnswer answer_;

    // Only used by the task
    BitrateDetector detector_;
    ControllerTalk talk_;
    RateProof proof_;
    uint16_t bitrateKbit_ = kDefaultBitrateKbit;
    bool open_ = false;
    Mode mode_ = Mode::Silent;
    bool sending_ = false;
    CanFrame sendingFrame_;
    // Given to the driver in AnyFrame, the oldest first
    CanFrame inDriver_[kDriverQueue];
    uint32_t firstInDriver_ = 0;
    uint32_t countInDriver_ = 0;
    uint64_t retryAtUs_ = 0;
    uint32_t receivedHere_ = 0;
    // The driver's counters, which start again each time it is opened
    uint32_t driverLost_ = 0;
    uint32_t driverErrors_ = 0;
};
