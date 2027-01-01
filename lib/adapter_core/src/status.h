#pragma once

#include <cstddef>
#include <cstdint>

#include "can_frame.h"

enum class BusState : uint8_t {
    Closed = 0,  // The CAN hardware did not start. Tries again every second.
    Running = 1,
    BusOff = 2,
};

struct Status {
    bool streaming = false;
    // Something may be sent now
    bool maySend = false;
    bool mtuTooSmall = false;
    bool detecting = false;
    // Read back from the hardware when the bus was opened
    bool silent = false;
    BusState bus = BusState::Closed;
    bool normalMode = false;
    uint16_t bitrateKbit = 0;
    uint8_t txErrors = 0;
    uint8_t rxErrors = 0;
    uint16_t busOffCount = 0;
    uint32_t received = 0;
    uint32_t sent = 0;
    uint32_t busErrors = 0;
    uint32_t lostInDriver = 0;
    uint32_t lostInStream = 0;
    uint64_t uptimeUs = 0;
    FilterMode filterMode = FilterMode::Everything;
    // Ranges in the ID filter
    uint8_t filterSize = 0;
    uint32_t leftOut = 0;
    // How long settings may still be written
    uint8_t secondsToWrite = 0;
    // Another client uses the adapter, and not the one that gets this.
    bool inUse = false;
};

// docs/protocol.md has the format. New fields only go to the end.
constexpr uint8_t kStatusVersion = 1;
constexpr size_t kStatusSize = 44;

void encodeStatus(const Status &status, uint8_t (&out)[kStatusSize]);
