#pragma once

#include <cstdint>

#include "command.h"

// Whether something may be sent to the bus. It is closed after a start. Opening it
// needs a press on the device's button while a client is connected, and then a command
// from that same client.
//
// Reading stays allowed until the client is gone. Writing needs a press of its own,
// ends by itself, and also allows reading.
//
// Clients are numbered. A number is never used again, and 0 means that no
// trusted client is connected.
class TransmitGate {
public:
    static constexpr uint8_t kMaxSeconds = 60;
    static constexpr uint64_t kButtonValidUs = 15000000;

    // Closes the gate when it is a different one.
    void setClient(uint32_t client);
    // Pressing the button while writing is allowed closes the gate.
    void buttonPressed(uint64_t nowUs);
    // rateProven is whether the bit rate was just found to be right.
    CommandResult allowReading(uint32_t client, bool rateProven, uint64_t nowUs);
    CommandResult allowWriting(uint32_t client, uint8_t seconds, bool rateProven,
                               uint64_t nowUs);
    void close();

    bool mayRead(uint64_t nowUs) const { return reading_ || mayWrite(nowUs); }
    bool mayWrite(uint64_t nowUs) const { return nowUs < writeUntilUs_; }
    // The bus may be open for sending until then.
    uint64_t openUntilUs() const {
        return reading_ ? UINT64_MAX : writeUntilUs_;
    }
    // Rounded up, 0 when writing isn't allowed
    uint8_t secondsToWrite(uint64_t nowUs) const;

private:
    CommandResult usePress(uint32_t client, bool rateProven, uint64_t nowUs);

    uint32_t client_ = 0;
    bool reading_ = false;
    uint64_t writeUntilUs_ = 0;
    uint64_t buttonUntilUs_ = 0;
};
