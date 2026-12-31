#include "transmit_gate.h"

void TransmitGate::setClient(uint32_t client) {
    if (client != client_) {
        client_ = client;
        close();
    }
}

void TransmitGate::buttonPressed(uint64_t nowUs) {
    if (mayWrite(nowUs)) {
        close();
    } else if (client_ != 0) {
        buttonUntilUs_ = nowUs + kButtonValidUs;
    }
}

CommandResult TransmitGate::allowReading(uint32_t client, bool rateProven,
                                         uint64_t nowUs) {
    // Only takes something away, so it needs no press.
    const CommandResult result = client != 0 && client == client_ && mayRead()
                                     ? CommandResult::Ok
                                     : usePress(client, rateProven, nowUs);

    if (result == CommandResult::Ok) {
        reading_ = true;
        writeUntilUs_ = 0;
    }

    return result;
}

CommandResult TransmitGate::allowWriting(uint32_t client, uint8_t seconds,
                                         bool rateProven, uint64_t nowUs) {
    if (seconds == 0 || seconds > kMaxSeconds) {
        return CommandResult::BadValue;
    }

    const CommandResult result = usePress(client, rateProven, nowUs);

    if (result == CommandResult::Ok) {
        reading_ = true;
        writeUntilUs_ = nowUs + seconds * 1000000ULL;
    }

    return result;
}

CommandResult TransmitGate::check(CommandKind kind, uint32_t client,
                                  uint64_t nowUs) const {
    const bool allowed = changesController(kind) ? mayWrite(nowUs) : mayRead();

    return allowed && client == client_ ? CommandResult::Ok
                                        : CommandResult::NeedsButton;
}

CommandResult TransmitGate::usePress(uint32_t client, bool rateProven,
                                     uint64_t nowUs) {
    // Doesn't use up the press, so that it can be tried again.
    if (!rateProven) {
        return CommandResult::RateNotProven;
    }

    if (client == 0 || client != client_ || nowUs >= buttonUntilUs_) {
        return CommandResult::NeedsButton;
    }

    // One press is good for one time.
    buttonUntilUs_ = 0;

    return CommandResult::Ok;
}

void TransmitGate::close() {
    reading_ = false;
    writeUntilUs_ = 0;
    buttonUntilUs_ = 0;
}

uint8_t TransmitGate::secondsToWrite(uint64_t nowUs) const {
    return mayWrite(nowUs)
               ? static_cast<uint8_t>((writeUntilUs_ - nowUs + 999999) / 1000000)
               : 0;
}
