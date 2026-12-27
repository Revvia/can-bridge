#pragma once

#include <cstddef>

#include "can_frame.h"

// The longest line, with its line break and the final zero
constexpr size_t kCandumpLineSize = 64;

// Writes one line in the format of "candump -l", which canplayer, cangaroo and
// other tools can read. The time is counted from the start of the device. out
// must have room for kCandumpLineSize. Returns the length.
size_t formatCandump(const CanFrame &frame, char *out);
