#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

#include "core/frame_reader.h"
#include "core/game_state.h"

namespace protocol = Haste::Protocol;

// Not assert(): it disappears in a Release build.
#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #condition); \
            std::exit(1);                                                             \
        }                                                                             \
    } while (false)

namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes toFrame(flatbuffers::FlatBufferBuilder& builder, protocol::Message messageType, flatbuffers::Offset<void> message) {
    builder.Finish(protocol::CreateEnvelope(builder, messageType, message));
    // Not FinishSizePrefixed: it aligns the data counting the prefix, and the reader strips the prefix first.
    Bytes frame(sizeof(std::uint32_t));
    flatbuffers::WriteScalar(frame.data(), builder.GetSize());
    frame.insert(frame.end(), builder.GetBufferPointer(), builder.GetBufferPointer() + builder.GetSize());
    return frame;
}

Bytes snapshotFrame(std::uint64_t sequence) {
    flatbuffers::FlatBufferBuilder builder;
    const std::vector players{protocol::CreatePlayerDirect(builder, 1, "Alice", 20)};
    const std::vector cards{protocol::CreateCardDirect(builder, 10, 0, nullptr, 1, protocol::Zone::Hand)};
    const auto snapshot = protocol::CreateSnapshotDirect(builder, sequence, &players, &cards);
    return toFrame(builder, protocol::Message::Snapshot, snapshot.Union());
}

Bytes cardPlayedFrame(std::uint64_t sequence) {
    flatbuffers::FlatBufferBuilder builder;
    const auto card = protocol::CreateCardDirect(builder, 10, 555, "Island", 1, protocol::Zone::Battlefield);
    const auto change = protocol::CreateCardChanged(builder, card);
    const auto delta = protocol::CreateDelta(builder, sequence, protocol::Change::CardChanged, change.Union());
    return toFrame(builder, protocol::Message::Delta, delta.Union());
}

void readsFramesSplitAnywhere() {
    Bytes stream = snapshotFrame(1);
    const Bytes delta = cardPlayedFrame(2);
    stream.insert(stream.end(), delta.begin(), delta.end());

    haste::FrameReader frameReader;
    haste::GameState gameState;
    int messageCount = 0;
    for (const std::uint8_t byte : stream) {
        frameReader.append({&byte, 1});
        while (const protocol::Envelope* envelope = frameReader.next()) {
            ++messageCount;
            if (const protocol::Snapshot* snapshot = envelope->message_as_Snapshot()) {
                gameState.apply(*snapshot);
                CHECK(gameState.cards().at(10).zone == protocol::Zone::Hand);
            } else {
                CHECK(gameState.apply(*envelope->message_as_Delta()));
            }
        }
    }

    CHECK(messageCount == 2);
    CHECK(gameState.cards().size() == 1);
    CHECK(gameState.cards().at(10).zone == protocol::Zone::Battlefield);
    CHECK(gameState.cards().at(10).name == "Island");
}

void refusesDeltaAfterGap() {
    haste::FrameReader frameReader;
    haste::GameState gameState;

    frameReader.append(cardPlayedFrame(1));
    CHECK(!gameState.apply(*frameReader.next()->message_as_Delta())); // no snapshot yet

    frameReader.append(snapshotFrame(1));
    gameState.apply(*frameReader.next()->message_as_Snapshot());
    frameReader.append(cardPlayedFrame(3));
    CHECK(!gameState.apply(*frameReader.next()->message_as_Delta()));
    CHECK(gameState.cards().at(10).zone == protocol::Zone::Hand);
}

void rejectsCorruptFrames() {
    const std::vector<Bytes> corruptStreams{
        {0xFF, 0xFF, 0xFF, 0xFF},                               // impossible size
        {0, 0, 0, 0},                                           // empty frame
        {8, 0, 0, 0, 0xAB, 0xAB, 0xAB, 0xAB, 0xAB, 0xAB, 0xAB, 0xAB}, // not an Envelope
    };
    for (const Bytes& stream : corruptStreams) {
        haste::FrameReader frameReader;
        frameReader.append(stream);
        bool hasThrown = false;
        try {
            frameReader.next();
        } catch (const std::runtime_error&) {
            hasThrown = true;
        }
        CHECK(hasThrown);
    }
}

void readsFramesWrittenByCSharp(const char* path) {
    std::ifstream file(path, std::ios::binary);
    CHECK(file.is_open());
    const Bytes stream{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(stream);

    const protocol::Envelope* envelope = frameReader.next();
    CHECK(envelope != nullptr && envelope->message_as_Hello() != nullptr);
    CHECK(envelope->message_as_Hello()->protocol_version() == static_cast<std::uint16_t>(protocol::ProtocolVersion::Current));
    CHECK(envelope->message_as_Hello()->mtgo_version()->str() == "3.4.1");

    envelope = frameReader.next();
    CHECK(envelope != nullptr && envelope->message_as_Snapshot() != nullptr);
    gameState.apply(*envelope->message_as_Snapshot());
    CHECK(gameState.players().at(1).name == "Zo\xC3\xAB");

    envelope = frameReader.next();
    CHECK(envelope != nullptr && envelope->message_as_Delta() != nullptr);
    CHECK(gameState.apply(*envelope->message_as_Delta()));
    CHECK(gameState.players().at(1).life == 17);
    CHECK(frameReader.next() == nullptr);
}

} // namespace

int main(int argumentCount, char** arguments) {
    if (argumentCount == 2) {
        readsFramesWrittenByCSharp(arguments[1]);
    } else {
        readsFramesSplitAnywhere();
        refusesDeltaAfterGap();
        rejectsCorruptFrames();
    }
    std::puts("OK");
    return 0;
}
