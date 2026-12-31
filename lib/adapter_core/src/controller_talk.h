#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"
#include "command.h"
#include "settings_block.h"

// The measured values in an answer. docs/controller.md describes them.
constexpr size_t kLiveSize = 17;

// What a client can want from a Votol controller. There is nothing else, so a client
// can't choose frames.
struct ControllerRequest {
    // One that is for the controller
    CommandKind kind = CommandKind::ReadSettings;
    // The number of the client that wants it
    uint32_t client = 0;
    uint8_t liveKind = 0;                  // ReadLive
    uint8_t settings[kSettingsSize] = {};  // WriteSettings
};

struct ControllerAnswer {
    uint32_t client = 0;
    CommandKind kind = CommandKind::ReadSettings;
    CommandResult result = CommandResult::Ok;
    // For ReadSettings the settings, for ReadLive what the controller measured
    uint8_t size = 0;
    uint8_t data[kSettingsSize] = {};
};

// One conversation at a time with a Votol controller, on its ID. This only makes and
// understands frames; CanBus sends them. docs/controller.md has the messages and where
// they are from.
//
// It never makes a frame for remote control, for storing a calibration, or for a
// firmware update, and it keeps the frames of settings from looking like a command.
class ControllerTalk {
public:
    static constexpr uint32_t kRequestId = 0x3ff;
    static constexpr uint32_t kAnswerId = 0x3fe;
    static constexpr uint16_t kBitrateKbit = 250;

    // For the bus to open, before the first frame
    static constexpr uint64_t kOpenUs = 1500000;
    // For one frame to get onto the bus, and for all of them
    static constexpr uint64_t kFrameUs = 150000;
    static constexpr uint64_t kMessageUs = 600000;
    static constexpr uint64_t kAnswerUs = 300000;
    static constexpr uint64_t kBlockUs = 500000;
    static constexpr uint64_t kWriteAnswerUs = 1500000;
    // After the first frame of a write, like the usual blue adapter
    static constexpr uint64_t kGapUs = 3000;
    // The controller takes everything within 0.5 s as the rest of an unfinished message,
    // even the calibration of a request for live data.
    static constexpr uint64_t kQuietUs = 800000;
    // It confirms a write before it stores it.
    static constexpr uint64_t kStoringUs = 3500000;
    // How long somebody else who asks the controller is remembered
    static constexpr uint64_t kOtherUs = 1500000;

    // Only when it isn't busy. An answer always follows.
    void begin(const ControllerRequest &request, uint64_t nowUs);
    bool busy() const { return phase_ != Phase::Idle; }
    // The kind of the request, while it is busy
    CommandKind kind() const { return kind_; }

    // Returns true when this frame has to be sent now, with kRequestId. Then sent()
    // must follow, or notSent() when it can't be sent.
    bool next(uint8_t (&frame)[8], uint64_t nowUs);
    void sent(uint64_t nowUs);
    void notSent(uint64_t nowUs);
    // Every frame from the bus
    void received(const CanFrame &frame, uint64_t nowUs);
    // Ends a request that hasn't begun. Half of one would only be worse.
    void cancel(uint64_t nowUs);
    // Whatever was on its way is lost.
    void busClosed(uint64_t nowUs);
    // The controller may have got a part of it.
    bool begun() const {
        return phase_ == Phase::Waiting ||
               (phase_ == Phase::Sending && (position_ > 0 || onItsWay_));
    }
    // Call this often. Ends what takes too long.
    void update(uint64_t nowUs);

    // Returns true once for each request.
    bool takeAnswer(ControllerAnswer &answer);

private:
    enum class Phase : uint8_t { Idle, Sending, Waiting };

    CommandResult prepare(const ControllerRequest &request, uint64_t nowUs);
    void prepareLive(uint8_t kind);
    bool prepareWrite(const uint8_t (&settings)[kSettingsSize]);
    bool isLastFrame() const { return position_ + 1 == frames_; }
    // The controller may have got everything.
    bool complete() const {
        return phase_ == Phase::Waiting || (onItsWay_ && isLastFrame());
    }
    void collect(const CanFrame &frame, uint64_t nowUs);
    void finishRead(uint64_t nowUs);
    void finish(CommandResult result, uint64_t nowUs);
    void giveUp(uint64_t nowUs);

    Phase phase_ = Phase::Idle;
    CommandKind kind_ = CommandKind::ReadSettings;
    uint8_t message_[kBlockSize] = {};
    uint8_t frames_ = 0;
    uint8_t position_ = 0;
    // A frame was given out, and nobody said yet that it is on the bus.
    bool onItsWay_ = false;
    uint64_t notBeforeUs_ = 0;
    uint64_t deadlineUs_ = 0;
    // For all frames
    uint64_t messageUntilUs_ = 0;
    uint8_t received_[kBlockSize] = {};
    uint8_t receivedFrames_ = 0;

    bool hasAnswer_ = false;
    ControllerAnswer answer_;

    // From the last settings that this client read. The controller uses what is in a
    // request for live data at once, so nobody else may choose it.
    uint32_t client_ = 0;
    bool calibrated_ = false;
    uint8_t calibration_[kCalibrationSize] = {};
    uint8_t weakFlux_ = 0;

    uint64_t quietUntilUs_ = 0;
    uint64_t storingUntilUs_ = 0;
    uint64_t otherUntilUs_ = 0;
};
