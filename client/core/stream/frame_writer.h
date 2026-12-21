#pragma once

#include <cstdint>
#include <vector>

#include "haste_generated.h"

namespace haste {

// Serializes a command into a pipe frame: a 32-bit length prefix, then the message.
std::vector<std::uint8_t> toFrame(const Haste::Protocol::CommandT& command);

} // namespace haste
