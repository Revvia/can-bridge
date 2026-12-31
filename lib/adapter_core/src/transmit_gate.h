#pragma once

#include <cstdint>

#include "command.h"

// Whether something may be sent to the bus. It is closed after a start. Opening it
// needs a press on the device's button while a client is connected, and then a command
// from that same client.
//
// Reading stays allowed until the client is gone. Writing needs a press of its own and
// ends by itself, but reading stays allowed after it. Otherwise nobody could find out
// what the controller has then.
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
    // While something is allowed already, reading needs no press, and ends writing.
    // rateProven is whether the bit rate was just found to be right.
    CommandResult allowReading(uint32_t client, bool rateProven, uint64_t nowUs);
    CommandResult allowWriting(uint32_t client, uint8_t seconds, bool rateProven,
                               uint64_t nowUs);
    void close();

    // Whether something may be sent at all
    bool mayRead() const { return reading_; }
    bool mayWrite(uint64_t nowUs) const { return nowUs < writeUntilUs_; }
    // Writing may begin until then.
    uint64_t writeUntilUs() const { return writeUntilUs_; }
    // For a command of this client to the controller: Ok or NeedsButton
    CommandResult check(CommandKind kind, uint32_t client, uint64_t nowUs) const;
    // Rounded up, 0 when writing isn't allowed
    uint8_t secondsToWrite(uint64_t nowUs) const;

private:
    CommandResult usePress(uint32_t client, bool rateProven, uint64_t nowUs);

    uint32_t client_ = 0;
    bool reading_ = false;
    uint64_t writeUntilUs_ = 0;
    uint64_t buttonUntilUs_ = 0;
};
