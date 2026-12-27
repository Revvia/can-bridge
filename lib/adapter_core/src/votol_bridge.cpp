#include "votol_bridge.h"

namespace {

// c9, the payload size 14, the payload, XOR of everything before, 0d
bool isRequest(const uint8_t *message, size_t length) {
    if (length != VotolBridge::kMessageSize || message[0] != 0xc9 ||
        message[1] != 0x14 || message[23] != 0x0d) {
        return false;
    }

    uint8_t check = 0;

    for (int i = 0; i < 22; i++) {
        check ^= message[i];
    }

    return check == message[22];
}

}  // namespace

VotolBridge::Result VotolBridge::toFrames(const uint8_t *message, size_t length,
                                          CanFrame (&)[kMaxFrames],
                                          size_t &count) {
    count = 0;

    return isRequest(message, length) ? Result::NotMapped : Result::BadMessage;
}

VotolBridge::Result VotolBridge::fromFrame(const CanFrame &,
                                           uint8_t (&)[kMessageSize]) {
    return Result::NotMapped;
}
