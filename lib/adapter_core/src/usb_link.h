#pragma once

#include <cstddef>
#include <cstdint>

#include "client_link.h"

// The serial port. Nothing of it may wait.
class UsbPort {
public:
    virtual ~UsbPort() = default;
    // The next byte, or -1
    virtual int read() = 0;
    // How many bytes can be written now
    virtual size_t room() = 0;
    virtual void write(const char *data, size_t size) = 0;
};

// What Bluetooth has, as lines of text on a serial port. docs/protocol.md has the format.
// Everything that isn't such a line is for somebody else, see takeLine().
//
// A serial port doesn't always say when the program at the other end is gone, for example not
// with WebUSB, or when the program hangs. So a client has to say something again and again,
// and the status each second is its reminder.
class UsbLink : public ClientLink {
public:
    static constexpr uint64_t kPatienceUs = 5000000;
    // Bluetooth counts its clients from 1, and never gets here.
    static constexpr uint32_t kFirstClient = 0x80000000;

    explicit UsbLink(UsbPort &port) : port_(port) {}

    // Call this often, until it returns null. Returns a line that isn't for this, which
    // is valid until the next call.
    const char *takeLine(uint64_t nowUs);

    // Ends the connection, and tells the client.
    void disconnect();
    // The same without a word, because another program uses the port now.
    void forget() { client_ = 0; }

    uint32_t client() override { return client_; }
    bool takeCommand(RawCommand &command) override;
    size_t packetSize() const override { return kMaxPacketSize; }
    bool wantsFrames() override { return client_ != 0; }
    bool sendFrames(const uint8_t *data, size_t size) override;
    bool answer(const uint8_t *data, size_t size) override;
    void publishStatus(const uint8_t (&data)[kStatusSize]) override;

private:
    static constexpr size_t kNonceSize = 4;

    bool readLine();
    void handle(uint64_t nowUs);
    void sendGreeting();
    bool send(char kind, const uint8_t *data, size_t size, size_t reserved = 0);

    UsbPort &port_;
    // '!', the kind, the longest command with one byte more, the checksum, and the end
    char line_[2 + 2 * (kMaxCommandSize + 1 + 2) + 1] = {};
    size_t size_ = 0;
    bool tooLong_ = false;

    uint32_t client_ = 0;
    uint32_t clients_ = 0;
    uint64_t heardUs_ = 0;
    // What the client has to get first. There may be no room for it yet.
    bool greet_ = false;
    bool sayGone_ = false;
    uint8_t nonce_[kNonceSize] = {};
    bool hasCommand_ = false;
    RawCommand command_ = {};
};
