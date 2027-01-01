#include "usb_link.h"

#include <cstring>

#include "settings_block.h"
#include "version.h"

namespace {

constexpr char kStart = '!';
constexpr size_t kChecksumSize = 2;
// Room that frames must leave for answers, the longest of which has the settings
constexpr size_t kReserved = 512;
// What a line has besides the content: see send()
constexpr size_t kLineExtra = 3 + 2 * kChecksumSize + 1;
static_assert(kReserved >= 2 * (kAnswerStart + kSettingsSize) + kLineExtra,
              "An answer with settings must fit");

// From a client
constexpr char kHello = 'H';
constexpr char kCommand = 'C';
constexpr char kStillHere = 'K';
constexpr char kBye = 'B';
// To the client. No letter is the same as one above, because a terminal can send back
// what it gets. That must not keep a connection, or begin one.
constexpr char kGreeting = 'G';
constexpr char kAnswer = 'A';
constexpr char kStatus = 'S';
constexpr char kFrames = 'F';
constexpr char kGone = 'X';

int fromHex(char digit) {
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }

    return digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : -1;
}

char *writeHex(char *out, uint8_t byte) {
    constexpr char kDigits[] = "0123456789ABCDEF";
    *out++ = kDigits[byte >> 4];
    *out++ = kDigits[byte & 0x0f];

    return out;
}

}  // namespace

// Returns true when a line is complete. An empty one isn't worth it.
bool UsbLink::readLine() {
    for (int byte = port_.read(); byte >= 0; byte = port_.read()) {
        if (byte != '\r' && byte != '\n') {
            if (size_ + 1 < sizeof(line_)) {
                line_[size_++] = static_cast<char>(byte);
            } else {
                tooLong_ = true;
            }

            continue;
        }

        line_[size_] = '\0';
        const bool isLine = size_ > 0 && !tooLong_;
        size_ = 0;
        tooLong_ = false;

        if (isLine) {
            return true;
        }
    }

    return false;
}

const char *UsbLink::takeLine(uint64_t nowUs) {
    if (client_ != 0 && nowUs - heardUs_ > kPatienceUs) {
        forget();
    }

    // The rest waits in the port's own memory until the command is taken.
    while (!hasCommand_ && readLine()) {
        if (line_[0] != kStart) {
            return line_;
        }

        handle(nowUs);
    }

    sendGreeting();

    return nullptr;
}

void UsbLink::handle(uint64_t nowUs) {
    const size_t length = strlen(line_);
    // The kind, the content and the checksum
    uint8_t message[1 + kMaxCommandSize + 1 + kChecksumSize];
    size_t size = 0;

    if (length < 2 + 2 * kChecksumSize || length % 2 != 0) {
        return;
    }

    message[size++] = static_cast<uint8_t>(line_[1]);

    for (size_t i = 2; i < length; i += 2) {
        const int high = fromHex(line_[i]);
        const int low = fromHex(line_[i + 1]);

        if (high < 0 || low < 0) {
            return;
        }

        message[size++] = static_cast<uint8_t>(high << 4 | low);
    }

    size -= kChecksumSize;

    if (crc16(message, size) != (message[size] | message[size + 1] << 8)) {
        return;
    }

    const uint8_t *content = message + 1;
    size -= 1;
    const char kind = static_cast<char>(message[0]);

    if (kind == kHello && size == kNonceSize) {
        clients_ += 1;
        client_ = kFirstClient | clients_;
        memcpy(nonce_, content, kNonceSize);
        greet_ = true;
        sayGone_ = false;
    } else if (kind == kBye) {
        forget();
    } else if (kind != kCommand && kind != kStillHere) {
        return;
    } else if (client_ == 0) {
        sayGone_ = true;
    } else if (kind == kCommand) {
        command_ = {};
        command_.client = client_;
        command_.length = static_cast<uint8_t>(size);
        memcpy(command_.data, content, size);
        hasCommand_ = true;
    }

    heardUs_ = nowUs;
}

void UsbLink::sendGreeting() {
    if (sayGone_ && send(kGone, nullptr, 0)) {
        sayGone_ = false;
    }

    if (greet_ && client_ != 0 && send(kGreeting, nonce_, kNonceSize)) {
        greet_ = false;
    }
}

void UsbLink::disconnect() {
    sayGone_ = sayGone_ || client_ != 0;
    forget();
}

bool UsbLink::takeCommand(RawCommand &command) {
    if (!hasCommand_) {
        return false;
    }

    command = command_;
    hasCommand_ = false;

    return true;
}

bool UsbLink::sendFrames(const uint8_t *data, size_t size) {
    return client_ != 0 && !greet_ && send(kFrames, data, size, kReserved);
}

bool UsbLink::answer(const uint8_t *data, size_t size) {
    return client_ == 0 || send(kAnswer, data, size);
}

void UsbLink::publishStatus(const uint8_t (&data)[kStatusSize]) {
    // The next one comes soon.
    if (client_ != 0 && !greet_) {
        send(kStatus, data, kStatusSize);
    }
}

// Writes a line completely or not at all. While no program has the port open, nothing is
// kept. The next one can get the end of an old line, and notices that by the checksum.
bool UsbLink::send(char kind, const uint8_t *data, size_t size, size_t reserved) {
    static char line[2 * kMaxPacketSize + kLineExtra];
    static uint8_t message[1 + kMaxPacketSize];
    const size_t length = 2 * size + kLineExtra;

    if (size > kMaxPacketSize || port_.room() < length + reserved) {
        return false;
    }

    message[0] = static_cast<uint8_t>(kind);

    if (size > 0) {
        memcpy(message + 1, data, size);
    }

    const uint16_t checksum = crc16(message, size + 1);
    char *out = line;
    // Ends what was there before, such as half a line for another program.
    *out++ = '\r';
    *out++ = kStart;
    *out++ = kind;

    for (size_t i = 0; i < size; i++) {
        out = writeHex(out, data[i]);
    }

    out = writeHex(out, static_cast<uint8_t>(checksum));
    out = writeHex(out, static_cast<uint8_t>(checksum >> 8));
    *out++ = '\r';
    port_.write(line, out - line);

    return true;
}
