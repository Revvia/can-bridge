#pragma once

#include <cstddef>
#include <cstdint>

#include "command.h"
#include "status.h"

// A way for a program to use the adapter: Bluetooth or USB. Each has one client at a
// time. main.cpp decides which of them may use the adapter.
class ClientLink {
public:
    struct RawCommand {
        // The number of the client that wrote it
        uint32_t client;
        uint8_t length;
        // One more than any valid command, so that a longer one stays invalid
        uint8_t data[kMaxCommandSize + 1];
    };

    // Two full Bluetooth LE packets. More would not be faster.
    static constexpr size_t kMaxPacketSize = 495;

    virtual ~ClientLink() = default;

    // The number of the trusted client, or 0. Every connection has another number, also
    // on the other link.
    virtual uint32_t client() = 0;
    virtual bool takeCommand(RawCommand &command) = 0;

    // The size that fits in one packet now
    virtual size_t packetSize() const = 0;
    virtual bool wantsFrames() = 0;

    // Returns false when there is no room. Try again later.
    virtual bool sendFrames(const uint8_t *data, size_t size) = 0;
    // Returns false when there was no room to send it. Nobody listening is fine.
    virtual bool answer(const uint8_t *data, size_t size) = 0;
    virtual void publishStatus(const uint8_t (&data)[kStatusSize]) = 0;
};
