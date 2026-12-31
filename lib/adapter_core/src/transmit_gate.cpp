#include "transmit_gate.h"

void TransmitGate::setClient(uint32_t client) {
    if (client != client_) {
        client_ = client;
        failed_ = false;
        close();
    }
}

CommandResult TransmitGate::allowReading(uint32_t client, bool rateProven) {
    const CommandResult result = open(client, rateProven || mayRead());

    if (result == CommandResult::Ok) {
        writeUntilUs_ = 0;
    }

    return result;
}

CommandResult TransmitGate::allowWriting(uint32_t client, uint8_t seconds,
                                         bool rateProven, uint64_t nowUs) {
    if (seconds == 0 || seconds > kMaxSeconds) {
        return CommandResult::BadValue;
    }

    const CommandResult result = open(client, rateProven);

    if (result == CommandResult::Ok) {
        writeUntilUs_ = nowUs + seconds * 1000000ULL;
    }

    return result;
}

CommandResult TransmitGate::check(CommandKind kind, uint32_t client,
                                  uint64_t nowUs) const {
    if (client != client_) {
        return CommandResult::NotAllowed;
    }

    if (failed_) {
        return CommandResult::BusFailed;
    }

    const bool allowed = changesController(kind) ? mayWrite(nowUs) : mayRead();

    return allowed ? CommandResult::Ok : CommandResult::NotAllowed;
}

CommandResult TransmitGate::open(uint32_t client, bool rateProven) {
    if (client == 0 || client != client_) {
        return CommandResult::NotAllowed;
    }

    if (failed_) {
        return CommandResult::BusFailed;
    }

    if (!rateProven) {
        return CommandResult::RateNotProven;
    }

    reading_ = true;

    return CommandResult::Ok;
}

void TransmitGate::close() {
    reading_ = false;
    writeUntilUs_ = 0;
}

void TransmitGate::busFailed() {
    close();
    failed_ = true;
}

uint8_t TransmitGate::secondsToWrite(uint64_t nowUs) const {
    return mayWrite(nowUs)
               ? static_cast<uint8_t>((writeUntilUs_ - nowUs + 999999) / 1000000)
               : 0;
}
