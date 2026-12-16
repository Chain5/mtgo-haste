#pragma once

#include <cstdint>
#include <vector>

#include "haste_generated.h"

namespace haste {

// The frame to write on the pipe: the length, then the message.
std::vector<std::uint8_t> toFrame(const Haste::Protocol::CommandT& command);

} // namespace haste
