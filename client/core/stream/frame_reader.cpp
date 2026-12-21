#include "core/stream/frame_reader.h"

#include <cstring>
#include <stdexcept>

namespace haste {

void FrameReader::append(std::span<const std::uint8_t> bytes) {
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(consumed_));
    consumed_ = 0;
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

const Haste::Protocol::Envelope* FrameReader::next() {
    const std::size_t available = buffer_.size() - consumed_;
    if (available < sizeof(std::uint32_t)) {
        return nullptr;
    }

    const std::uint8_t* header = buffer_.data() + consumed_;
    const auto frameSize = flatbuffers::ReadScalar<std::uint32_t>(header);
    if (frameSize == 0 || frameSize > MaxFrameSize) {
        throw std::runtime_error("Invalid frame size");
    }
    if (available - sizeof(std::uint32_t) < frameSize) {
        return nullptr;
    }

    frame_.resize((frameSize + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t));
    std::memcpy(frame_.data(), header + sizeof(std::uint32_t), frameSize);
    consumed_ += sizeof(std::uint32_t) + frameSize;

    const auto* frame = reinterpret_cast<const std::uint8_t*>(frame_.data());
    flatbuffers::Verifier verifier(frame, frameSize);
    if (!Haste::Protocol::VerifyEnvelopeBuffer(verifier)) {
        throw std::runtime_error("Corrupt message");
    }
    return Haste::Protocol::GetEnvelope(frame);
}

} // namespace haste
