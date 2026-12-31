#pragma once

#include <cstdint>

#include "command.h"

// Whether something may be sent to the bus. It is closed after a start. A command from
// the connected client opens it. Only a paired phone can be that client.
//
// Reading stays allowed until the client is gone. Writing ends by itself, but reading
// stays allowed after it. Otherwise nobody could find out what the controller has then.
//
// Clients are numbered. A number is never used again, and 0 means that no
// trusted client is connected.
class TransmitGate {
public:
    static constexpr uint8_t kMaxSeconds = 60;

    // Closes the gate when it is a different one.
    void setClient(uint32_t client);
    // Also ends writing. rateProven is whether the bit rate was just found to be right.
    // Once reading is allowed, that isn't needed again.
    CommandResult allowReading(uint32_t client, bool rateProven);
    CommandResult allowWriting(uint32_t client, uint8_t seconds, bool rateProven,
                               uint64_t nowUs);
    void close();
    // Too many errors on the bus. A program that just asks again would disturb the bus
    // without an end, so this client can't open it anymore.
    void busFailed();

    // Whether something may be sent at all
    bool mayRead() const { return reading_; }
    bool mayWrite(uint64_t nowUs) const { return nowUs < writeUntilUs_; }
    // Writing may begin until then.
    uint64_t writeUntilUs() const { return writeUntilUs_; }
    // For a command of this client to the controller: Ok, NotAllowed
    // or BusFailed
    CommandResult check(CommandKind kind, uint32_t client, uint64_t nowUs) const;
    // Rounded up, 0 when writing isn't allowed
    uint8_t secondsToWrite(uint64_t nowUs) const;

private:
    CommandResult open(uint32_t client, bool rateProven);

    uint32_t client_ = 0;
    bool failed_ = false;
    bool reading_ = false;
    uint64_t writeUntilUs_ = 0;
};
