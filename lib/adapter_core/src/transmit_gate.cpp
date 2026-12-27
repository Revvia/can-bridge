#include "transmit_gate.h"

namespace {

bool matches(const AllowedFrame &allowed, const CanFrame &frame) {
    if (frame.remote || frame.id != allowed.id ||
        frame.extended != allowed.extended || frame.dlc != allowed.length ||
        frame.dlc > 8) {
        return false;
    }

    for (uint8_t i = 0; i < frame.dlc; i++) {
        if (((frame.data[i] ^ allowed.value[i]) & ~allowed.open[i]) != 0) {
            return false;
        }
    }

    return true;
}

}  // namespace

void TransmitGate::setClient(uint32_t client) {
    if (client != client_) {
        client_ = client;
        disarm();
    }
}

void TransmitGate::buttonPressed(uint64_t nowUs) {
    if (armed(nowUs)) {
        disarm();
    } else if (client_ != 0) {
        buttonUntilUs_ = nowUs + kButtonValidUs;
    }
}

CommandResult TransmitGate::arm(uint32_t client, uint8_t seconds,
                                bool rateProven, uint64_t nowUs) {
    if (count_ == 0) {
        return CommandResult::NothingAllowed;
    }

    if (seconds == 0 || seconds > kMaxSeconds) {
        return CommandResult::BadValue;
    }

    // Doesn't use up the press, so that it can be tried again.
    if (!rateProven) {
        return CommandResult::RateNotProven;
    }

    if (client == 0 || client != client_ || nowUs >= buttonUntilUs_) {
        return CommandResult::NeedsButton;
    }

    // One press is good for one time.
    buttonUntilUs_ = 0;
    openUntilUs_ = nowUs + seconds * 1000000ULL;

    return CommandResult::Ok;
}

void TransmitGate::disarm() {
    openUntilUs_ = 0;
    buttonUntilUs_ = 0;
}

bool TransmitGate::permits(const CanFrame &frame, uint64_t nowUs) const {
    if (!armed(nowUs)) {
        return false;
    }

    for (size_t i = 0; i < count_; i++) {
        if (matches(allowed_[i], frame)) {
            return true;
        }
    }

    return false;
}
