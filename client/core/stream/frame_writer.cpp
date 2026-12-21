#include "core/stream/frame_writer.h"

namespace haste {

namespace protocol = Haste::Protocol;

std::vector<std::uint8_t> toFrame(const protocol::CommandT& command) {
    flatbuffers::FlatBufferBuilder builder;
    const auto message = protocol::CreateCommand(builder, &command).Union();
    builder.Finish(protocol::CreateEnvelope(builder, protocol::Message::Command, message));

    // Not FinishSizePrefixed: it aligns the message relative to the prefix, but the reader strips the prefix first.
    std::vector<std::uint8_t> frame(sizeof(std::uint32_t));
    flatbuffers::WriteScalar(frame.data(), builder.GetSize());
    frame.insert(frame.end(), builder.GetBufferPointer(), builder.GetBufferPointer() + builder.GetSize());
    return frame;
}

} // namespace haste
