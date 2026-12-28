#pragma once

#include <cstddef>
#include <cstdint>

#include "bytes.h"

// What an adapter may or may not have. docs/protocol.md explains the bits. New ones
// get the next free bit, and no bit is ever used for something else.
enum Feature : uint32_t {
    kFindsBitrate = 1u << 0,
    kSendsHistory = 1u << 1,
    // This firmware is able to send. The status says whether it is allowed now.
    kCanSend = 1u << 2,
};

struct Version {
    uint8_t firmware[3] = {};
    // Frames that fit in the memory
    uint16_t memory = 0;
    // Bits of Feature
    uint32_t features = 0;
};

// What follows the result in the answer. New fields only go to the end.
constexpr size_t kVersionSize = 12;

void encodeVersion(const Version &version, ByteWriter &writer);
