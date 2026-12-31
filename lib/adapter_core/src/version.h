#pragma once

#include <cstddef>
#include <cstdint>

#include "bytes.h"
#include "command.h"

// What an adapter may or may not have. docs/protocol.md explains the bits. New ones
// get the next free bit, and no bit is ever used for something else.
enum Feature : uint32_t {
    kFindsBitrate = 1u << 0,
    kSendsHistory = 1u << 1,
    // This firmware is able to send. The status says whether it is allowed now.
    kCanSend = 1u << 2,
    // It has the commands for a Votol controller.
    kTalksToVotol = 1u << 3,
};

constexpr uint32_t kFeatures =
    kFindsBitrate | kSendsHistory | kCanSend | kTalksToVotol;

struct Version {
    uint8_t firmware[3] = {};
    // Frames that fit in the memory
    uint16_t memory = 0;
    // Bits of Feature
    uint32_t features = 0;
};

// Every answer begins with the command and the result.
constexpr size_t kAnswerStart = 2;
// The longest answer except for settings, which is the one with the version. New fields
// only go to the end.
constexpr size_t kMaxAnswerSize = 14;
static_assert(kMaxAnswerSize <= 20, "Must fit into the smallest MTU");

// Answers the command that began with this byte. Only a successful version command
// gets the version.
void encodeAnswer(uint8_t firstByte, CommandResult result,
                  const Version &version, ByteWriter &writer);
