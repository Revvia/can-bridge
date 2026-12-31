#include "controller_talk.h"

#include <algorithm>
#include <cstring>

namespace {

using Kind = ControllerRequest::Kind;

// The first byte of a message
constexpr uint8_t kRestart = 0x02;
constexpr uint8_t kSettings = 0x07;
constexpr uint8_t kLive = 0x09;
constexpr uint8_t kRead = 0x0a;

constexpr uint8_t kStored = 0x55;
constexpr uint8_t kRefused = 0xaa;

constexpr uint8_t kLiveFrames = 3;
constexpr uint8_t kBlockFrames = kBlockSize / 8;
// What comes before the measured values in the answer
constexpr size_t kLiveStart = 7;
static_assert(kLiveStart + kLiveSize == kLiveFrames * 8, "All of the rest");

// The checksum also covers what the usual serial message begins with.
constexpr uint8_t kLiveChecksumStart = 0xdc;

// Far from every known calibration. This only finds values that can't be one, such as
// zeros, with which the controller measures 0 V.
bool isCalibration(const uint8_t *bytes) {
    const int current = bytes[0] | (bytes[1] << 8);
    const int voltage = bytes[2] | (bytes[3] << 8);

    return current >= 5 && current <= 3000 && voltage >= 300 && voltage <= 6000;
}

}  // namespace

void ControllerTalk::begin(const ControllerRequest &request, uint64_t nowUs) {
    if (request.client != client_) {
        client_ = request.client;
        calibrated_ = false;
    }

    kind_ = request.kind;
    phase_ = Phase::Idle;
    hasAnswer_ = false;
    position_ = 0;
    receivedFrames_ = 0;
    onItsWay_ = false;
    const CommandResult result = prepare(request, nowUs);

    if (result != CommandResult::Ok) {
        finish(result, nowUs);
        return;
    }

    phase_ = Phase::Sending;
    notBeforeUs_ = std::max(nowUs, quietUntilUs_);
    deadlineUs_ = notBeforeUs_ + kOpenUs;
}

CommandResult ControllerTalk::prepare(const ControllerRequest &request,
                                      uint64_t nowUs) {
    // Two who ask at once would mix their frames.
    if (nowUs < otherUntilUs_) {
        return CommandResult::OtherAdapter;
    }

    memset(message_, 0, sizeof(message_));
    message_[1] = 0x55;
    message_[2] = 0xaa;
    message_[3] = 0xaa;
    frames_ = 1;

    switch (request.kind) {
        case Kind::Read:
            message_[0] = kRead;

            return CommandResult::Ok;
        case Kind::Live:
            if (!calibrated_) {
                return CommandResult::ReadFirst;
            }

            prepareLive(request.liveKind);

            return CommandResult::Ok;
        case Kind::Write:
            if (!calibrated_) {
                return CommandResult::ReadFirst;
            }

            if (nowUs < storingUntilUs_) {
                return CommandResult::Busy;
            }

            return prepareWrite(request.settings) ? CommandResult::Ok
                                                  : CommandResult::BadValue;
        case Kind::Restart:
            // It must not stop while it stores settings.
            if (nowUs < storingUntilUs_) {
                return CommandResult::Busy;
            }

            message_[0] = kRestart;
            message_[5] = 0xaa;

            return CommandResult::Ok;
    }

    return CommandResult::UnknownCommand;
}

void ControllerTalk::prepareLive(uint8_t kind) {
    message_[0] = kLive;
    // 55 here would be remote control.
    message_[5] = 0xaa;
    message_[8] = kind;
    message_[9] = weakFlux_;
    // 55 here would store the calibration.
    message_[10] = 0xaa;
    // Here the voltage is first, and the high byte.
    message_[11] = calibration_[3];
    message_[12] = calibration_[2];
    message_[13] = calibration_[1];
    message_[14] = calibration_[0];
    uint8_t checksum = kLiveChecksumStart;

    for (int i = 4; i < 15; i++) {
        checksum ^= message_[i];
    }

    message_[15] = checksum;
    frames_ = 2;
}

bool ControllerTalk::prepareWrite(const uint8_t (&settings)[kSettingsSize]) {
    // The controller ignores the calibration in a write, but gives it back until it is
    // restarted. With another one, the next request for live data would use that.
    uint8_t complete[kSettingsSize];
    memcpy(complete, settings, kSettingsSize);
    memcpy(complete + kCalibrationAt, calibration_, kCalibrationSize);
    frames_ = kBlockFrames;

    return encodeBlock(complete, message_);
}

bool ControllerTalk::changesController() const {
    return busy() && (kind_ == Kind::Write || kind_ == Kind::Restart);
}

bool ControllerTalk::next(uint8_t (&frame)[8], uint64_t nowUs) {
    if (phase_ != Phase::Sending || onItsWay_ || nowUs < notBeforeUs_) {
        return false;
    }

    memcpy(frame, message_ + position_ * 8, 8);
    onItsWay_ = true;
    deadlineUs_ = nowUs + kFrameUs;

    return true;
}

void ControllerTalk::sent(uint64_t nowUs) {
    if (phase_ != Phase::Sending || !onItsWay_) {
        return;
    }

    onItsWay_ = false;

    if (isLastFrame()) {
        phase_ = Phase::Waiting;
        deadlineUs_ =
            nowUs + (kind_ == Kind::Write ? kWriteAnswerUs : kAnswerUs);
        return;
    }

    notBeforeUs_ = kind_ == Kind::Write && position_ == 0 ? nowUs + kGapUs : nowUs;
    deadlineUs_ = notBeforeUs_ + kFrameUs;
    position_ += 1;
}

void ControllerTalk::received(const CanFrame &frame, uint64_t nowUs) {
    if (frame.extended || frame.remote) {
        return;
    }

    if (frame.id == kRequestId) {
        otherUntilUs_ = nowUs + kOtherUs;

        if (busy()) {
            finish(CommandResult::OtherAdapter, nowUs);
        }
    } else if (frame.id == kAnswerId && frame.dlc == 8 && busy()) {
        collect(frame, nowUs);
    }
}

void ControllerTalk::collect(const CanFrame &frame, uint64_t nowUs) {
    // The answer can be noticed before it is known that the last frame was sent.
    const bool asked = phase_ == Phase::Waiting || (onItsWay_ && isLastFrame());

    if (kind_ == Kind::Write) {
        // It refuses at once, and accepts after the last frame.
        if (frame.data[0] == kRefused && (asked || position_ > 0)) {
            finish(CommandResult::Refused, nowUs);
        } else if (frame.data[0] == kStored && asked) {
            weakFlux_ = message_[kBlockStart + kWeakFluxAt];
            finish(CommandResult::Ok, nowUs);
        }

        return;
    }

    if (!asked) {
        return;
    }

    if (kind_ == Kind::Restart) {
        if (frame.data[0] == kRestart && frame.data[1] == 0x55) {
            finish(CommandResult::Ok, nowUs);
        }

        return;
    }

    const bool isRead = kind_ == Kind::Read;

    if (receivedFrames_ == 0) {
        if (frame.data[0] != (isRead ? kSettings : kLive) ||
            !looksLikeCommand(frame.data)) {
            return;
        }

        deadlineUs_ = nowUs + (isRead ? kBlockUs : kAnswerUs);
        phase_ = Phase::Waiting;
        onItsWay_ = false;
    }

    memcpy(received_ + receivedFrames_ * 8, frame.data, 8);
    receivedFrames_ += 1;

    if (isRead && receivedFrames_ == kBlockFrames) {
        finishRead(nowUs);
    } else if (!isRead && receivedFrames_ == kLiveFrames) {
        finish(CommandResult::Ok, nowUs);
    }
}

void ControllerTalk::finishRead(uint64_t nowUs) {
    if (!isBlock(received_)) {
        finish(CommandResult::Damaged, nowUs);
        return;
    }

    const uint8_t *settings = received_ + kBlockStart;
    memcpy(calibration_, settings + kCalibrationAt, kCalibrationSize);
    weakFlux_ = settings[kWeakFluxAt];
    calibrated_ = isCalibration(calibration_);
    finish(CommandResult::Ok, nowUs);
}

void ControllerTalk::finish(CommandResult result, uint64_t nowUs) {
    const bool wasBegun = begun();
    phase_ = Phase::Idle;
    onItsWay_ = false;
    answer_ = ControllerAnswer();
    answer_.client = client_;
    answer_.kind = kind_;
    answer_.result = result;
    hasAnswer_ = true;

    if (kind_ == Kind::Write && wasBegun) {
        if (result == CommandResult::Ok ||
            result == CommandResult::NotAnswered) {
            storingUntilUs_ = nowUs + kStoringUs;
        }

        if (result != CommandResult::Ok) {
            quietUntilUs_ = nowUs + kQuietUs;
        }
    }

    if (result != CommandResult::Ok) {
        return;
    }

    if (kind_ == Kind::Read) {
        answer_.size = kSettingsSize;
        memcpy(answer_.data, received_ + kBlockStart, kSettingsSize);
    } else if (kind_ == Kind::Live) {
        answer_.size = kLiveSize;
        memcpy(answer_.data, received_ + kLiveStart, kLiveSize);
    }
}

void ControllerTalk::giveUp(uint64_t nowUs) {
    if (receivedFrames_ > 0) {
        finish(CommandResult::Damaged, nowUs);
    } else if (phase_ == Phase::Waiting || (onItsWay_ && isLastFrame())) {
        // The controller may have got everything.
        finish(CommandResult::NotAnswered, nowUs);
    } else {
        finish(CommandResult::NotSent, nowUs);
    }
}

void ControllerTalk::busClosed(uint64_t nowUs) {
    // Before the first frame, the bus still has to be opened for sending.
    if (begun()) {
        giveUp(nowUs);
    }
}

void ControllerTalk::update(uint64_t nowUs) {
    if (busy() && nowUs >= deadlineUs_) {
        giveUp(nowUs);
    }
}

bool ControllerTalk::takeAnswer(ControllerAnswer &answer) {
    if (!hasAnswer_) {
        return false;
    }

    answer = answer_;
    hasAnswer_ = false;

    return true;
}
