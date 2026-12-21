#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "haste_generated.h"

namespace haste {

// Splits the raw bytes of the pipe, or of a replay file, into verified messages.
class FrameReader {
public:
    static constexpr std::uint32_t MaxFrameSize = 16 * 1024 * 1024;

    void append(std::span<const std::uint8_t> bytes);

    // The next complete message, or nullptr if more bytes are needed. Valid until the next call on this reader.
    // Throws std::runtime_error on a corrupt frame: the stream cannot be trusted after that.
    const Haste::Protocol::Envelope* next();

private:
    std::vector<std::uint8_t> buffer_;
    std::size_t consumed_ = 0;
    // A copy of the current frame: FlatBuffers needs aligned data, and a frame can start anywhere in buffer_.
    std::vector<std::uint64_t> frame_;
};

} // namespace haste
