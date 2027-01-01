#pragma once

#include <driver/twai.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstdint>
#include <mutex>

#include "bitrate.h"
#include "bitrate_detector.h"
#include "can_frame.h"
#include "command.h"
#include "frame_ring.h"
#include "id_filter.h"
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
    uint32_t received = 0;
    uint32_t sent = 0;
    uint32_t busErrors = 0;
    uint32_t lost = 0;
    // Received, but the ID filter didn't want them
    uint32_t leftOut = 0;
    FilterMode filterMode = FilterMode::Everything;
    uint8_t filterSize = 0;
};

// What happened to the frames of sendAll()
struct SendResult {
    CommandResult result = CommandResult::Ok;
    // How many of them were on the bus
    uint8_t sent = 0;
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

    // As with other CAN adapters, whoever may send chooses the frames and is responsible for
    // the bit rate. While this is on, the bus is open normally. What still waits when it is
    // turned off gets a moment to go out.
    void allowSending(bool allowed);
    // Returns false when that isn't allowed, or when too many frames wait.
    bool send(const CanFrame &frame);
    bool hasRoomToSend();
    // Sends these in this order. Anything but Ok means that none of them will be sent. After Ok,
    // takeSendResult() returns true once, and until then, no others are taken. When one of
    // them can't be sent for kPatienceUs, none of the ones after it is.
    CommandResult sendAll(const FrameToSend *frames, uint8_t count);
    bool takeSendResult(SendResult &result);

    // What the task does again and again. Public for the tests.
    void step();

private:
    struct Request {
        enum class Kind : uint8_t { SetBitrate, Detect } kind;
        uint16_t bitrateKbit;
    };

    enum class Mode : uint8_t { Silent, Normal };

    // In the driver, and before it
    static constexpr uint32_t kDriverQueue = 32;
    static constexpr uint32_t kOutbox = 256;
    // The longest frame takes 16 ms at 10 kbit/s.
    static constexpr uint64_t kPatienceUs = 200000;

    static void run(void *self);
    bool requestRate(const Request &request);
    Mode wantedMode(uint64_t nowUs);
    bool handleRequests(uint64_t nowUs);
    void sendWaiting();
    bool mustPause(const FrameToSend &next);
    void countSent();
    void checkSendAll();
    void dropWaiting();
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
    // When it isn't allowed anymore, what waits may still go out until then.
    uint64_t lastFramesUntilUs_ = 0;
    // From sendAll() until all of its frames are sent or lost, and then until somebody took
    // the result
    bool sendsAll_ = false;
    bool hasSendResult_ = false;
    uint8_t toSend_ = 0;
    SendResult sendResult_;
    // When one of them was sent, or had to pause
    uint64_t movedUs_ = 0;
    IdFilter filter_;

    // Only used by the task
    BitrateDetector detector_;
    uint16_t bitrateKbit_ = kDefaultBitrateKbit;
    bool open_ = false;
    Mode mode_ = Mode::Silent;
    uint64_t lastSentUs_ = 0;
    // Given to the driver, the oldest first
    CanFrame inDriver_[kDriverQueue];
    uint32_t firstInDriver_ = 0;
    uint32_t countInDriver_ = 0;
    uint64_t retryAtUs_ = 0;
    uint32_t receivedHere_ = 0;
    // The driver's counters, which start again each time it is opened
    uint32_t driverLost_ = 0;
    uint32_t driverErrors_ = 0;
};
