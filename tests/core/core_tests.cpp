#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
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

Bytes toFrame(const protocol::UpdateT& update) {
    flatbuffers::FlatBufferBuilder builder;
    return toFrame(builder, protocol::Message::Update, protocol::CreateUpdate(builder, &update).Union());
}

std::unique_ptr<protocol::CardT> makeCard(std::int32_t id, std::int32_t sourceId, protocol::Zone zone) {
    auto card = std::make_unique<protocol::CardT>();
    card->id = id;
    card->source_id = sourceId;
    card->name = "Island";
    card->zone = zone;
    return card;
}

// Alice has an Island in hand, which she can play.
Bytes snapshotFrame(std::uint64_t sequence) {
    protocol::UpdateT update;
    update.sequence = sequence;
    update.is_snapshot = true;
    update.game = std::make_unique<protocol::GameInfoT>();
    update.game->turn = 3;
    update.players.push_back(std::make_unique<protocol::PlayerT>());
    update.players.back()->seat = 1;
    update.players.back()->name = "Alice";
    update.cards.push_back(makeCard(10, 5, protocol::Zone::Hand));
    update.cards.back()->actions.push_back(std::make_unique<protocol::ActionT>());
    update.cards.back()->actions.back()->name = "Play";
    return toFrame(update);
}

// She plays it: like in MTGO, the card gets a new id and the old one goes away.
Bytes islandPlayedFrame(std::uint64_t sequence) {
    protocol::UpdateT update;
    update.sequence = sequence;
    update.removed_card_ids = {10};
    update.cards.push_back(makeCard(11, 10, protocol::Zone::Battlefield));
    return toFrame(update);
}

void readsFramesSplitAnywhere() {
    Bytes stream = snapshotFrame(1);
    const Bytes islandPlayed = islandPlayedFrame(2);
    stream.insert(stream.end(), islandPlayed.begin(), islandPlayed.end());

    haste::FrameReader frameReader;
    haste::GameState gameState;
    int messageCount = 0;
    for (const std::uint8_t byte : stream) {
        frameReader.append({&byte, 1});
        while (const protocol::Envelope* envelope = frameReader.next()) {
            ++messageCount;
            CHECK(gameState.apply(*envelope->message_as_Update()));
            if (messageCount == 1) {
                CHECK(gameState.cardsById().at(10).actions.at(0)->name == "Play");
            }
        }
    }

    CHECK(messageCount == 2);
    CHECK(gameState.cardsById().size() == 1);
    CHECK(gameState.cardsById().at(11).source_id == 10);
    CHECK(gameState.cardsById().at(11).zone == protocol::Zone::Battlefield);
    CHECK(gameState.game().turn == 3); // not in the second update: it stays
    CHECK(gameState.playersBySeat().at(1).name == "Alice");
}

void updateReplacesTheWholeCard() {
    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(snapshotFrame(1));
    CHECK(gameState.apply(*frameReader.next()->message_as_Update()));

    protocol::UpdateT update;
    update.sequence = 2;
    update.cards.push_back(makeCard(10, 5, protocol::Zone::Hand)); // the same card, with no action any more
    frameReader.append(toFrame(update));
    CHECK(gameState.apply(*frameReader.next()->message_as_Update()));
    CHECK(gameState.cardsById().at(10).actions.empty());
}

void refusesUpdateAfterGap() {
    haste::FrameReader frameReader;
    haste::GameState gameState;

    frameReader.append(islandPlayedFrame(1));
    CHECK(!gameState.apply(*frameReader.next()->message_as_Update())); // no snapshot yet

    frameReader.append(snapshotFrame(1));
    CHECK(gameState.apply(*frameReader.next()->message_as_Update()));
    frameReader.append(islandPlayedFrame(3));
    CHECK(!gameState.apply(*frameReader.next()->message_as_Update()));
    CHECK(gameState.cardsById().contains(10)); // a refused update changes nothing

    frameReader.append(snapshotFrame(9));
    CHECK(gameState.apply(*frameReader.next()->message_as_Update())); // a snapshot is always good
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

    for (int updateNumber = 0; updateNumber < 2; ++updateNumber) {
        envelope = frameReader.next();
        CHECK(envelope != nullptr && envelope->message_as_Update() != nullptr);
        CHECK(gameState.apply(*envelope->message_as_Update()));
    }
    CHECK(gameState.playersBySeat().at(1).name == "Zo\xC3\xAB");
    CHECK(gameState.playersBySeat().at(1).life == 17);
    CHECK(frameReader.next() == nullptr);
}

} // namespace

int main(int argumentCount, char** arguments) {
    if (argumentCount == 2) {
        readsFramesWrittenByCSharp(arguments[1]);
    } else {
        readsFramesSplitAnywhere();
        updateReplacesTheWholeCard();
        refusesUpdateAfterGap();
        rejectsCorruptFrames();
    }
    std::puts("OK");
    return 0;
}
