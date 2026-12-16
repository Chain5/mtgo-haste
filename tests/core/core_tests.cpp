#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

#include "core/frame_reader.h"
#include "core/game_state.h"
#include "core/prompt_text.h"
#include "core/replay.h"
#include "core/table_layout.h"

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

haste::GameState stateOf(const protocol::UpdateT& update) {
    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(toFrame(update));
    CHECK(gameState.apply(*frameReader.next()->message_as_Update()));
    return gameState;
}

const haste::CardPlacement& placementOf(const haste::TableLayout& layout, std::int32_t cardId) {
    const auto placement = std::ranges::find(layout.cards, cardId, &haste::CardPlacement::cardId);
    CHECK(placement != layout.cards.end());
    return *placement;
}

void laysOutTheTable() {
    protocol::UpdateT update;
    update.is_snapshot = true;
    for (const std::uint8_t seat : {1, 2}) {
        update.players.push_back(std::make_unique<protocol::PlayerT>());
        update.players.back()->seat = seat;
        update.players.back()->is_local = seat == 2;
    }
    const auto add = [&](std::int32_t id, protocol::Zone zone, std::uint8_t seat, const char* types) -> protocol::CardT& {
        update.cards.push_back(makeCard(id, 0, zone));
        update.cards.back()->controller_seat = seat;
        update.cards.back()->zone_seat = zone == protocol::Zone::Battlefield ? 0 : seat;
        update.cards.back()->types = types;
        return *update.cards.back();
    };
    add(1, protocol::Zone::Battlefield, 1, "Creature");
    add(2, protocol::Zone::Battlefield, 2, "Artifact, Creature");
    add(3, protocol::Zone::Battlefield, 2, "Enchantment").attached_to_id = 2;
    add(4, protocol::Zone::Hand, 2, "Instant");
    add(5, protocol::Zone::Library, 2, "Land");
    add(6, protocol::Zone::Revealed, 2, "Creature");
    for (std::int32_t land = 100; land < 160; ++land) {
        add(land, protocol::Zone::Battlefield, 2, "Land").is_tapped = true;
    }

    constexpr float Width = 1600;
    constexpr float Height = 900;
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), Width, Height);

    CHECK(layout.cards.size() == update.cards.size());
    for (const haste::CardPlacement& placement : layout.cards) {
        const float halfWidth = (placement.isTapped ? placement.height : placement.width) / 2;
        const float halfHeight = (placement.isTapped ? placement.width : placement.height) / 2;
        CHECK(placement.x - halfWidth >= 0 && placement.x + halfWidth <= Width);
        CHECK(placement.y - halfHeight >= 0 && placement.y + halfHeight <= Height);
        CHECK(placement.cardId == 6 || placement.x + halfWidth <= layout.stackArea.x); // sixty lands do not cover the stack
    }
    CHECK(placementOf(layout, 6).x > layout.stackArea.x); // a revealed card does not cover the game
    CHECK(placementOf(layout, 1).y < placementOf(layout, 2).y); // the opponent is above
    CHECK(placementOf(layout, 2).y < placementOf(layout, 100).y); // creatures are in front of lands
    CHECK(placementOf(layout, 100).y < placementOf(layout, 4).y); // the hand is at the bottom
    CHECK(&placementOf(layout, 3) < &placementOf(layout, 2)); // the aura is drawn behind its creature
    CHECK(placementOf(layout, 3).x == placementOf(layout, 2).x);
}

void replaysAtThePaceOfTheGame() {
    Bytes stream;
    for (const std::uint32_t elapsedMs : {0, 100, 60'100}) {
        protocol::UpdateT update;
        update.elapsed_ms = elapsedMs;
        const Bytes frame = toFrame(update);
        stream.insert(stream.end(), frame.begin(), frame.end());
    }

    haste::Replay replay(stream);
    CHECK(replay.next() != nullptr);
    CHECK(replay.next() == nullptr);
    replay.advance(100);
    CHECK(replay.next() != nullptr);
    replay.advance(haste::Replay::MaxPauseMs - 1);
    CHECK(replay.next() == nullptr);
    replay.advance(1); // a minute of thinking is cut short
    CHECK(replay.next() != nullptr);
    CHECK(replay.next() == nullptr);
}

void cleansThePromptText() {
    CHECK(haste::toPlainText("Scry 2. @i(Click a card.)@i") == "Scry 2. (Click a card.)");
    CHECK(haste::toPlainText("Pay {6G} for me@home") == "Pay {6G} for me@home");
}

// A recording made by the agent: every update must follow the one before.
void playsRecording(const char* path) {
    std::ifstream file(path, std::ios::binary);
    CHECK(file.is_open());
    const Bytes stream{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(stream);
    int updateCount = 0;
    while (const protocol::Envelope* envelope = frameReader.next()) {
        if (const protocol::Update* update = envelope->message_as_Update()) {
            CHECK(gameState.apply(*update));
            for (const haste::CardPlacement& placement : haste::layoutTable(gameState, 1600, 900).cards) {
                CHECK(gameState.cardsById().contains(placement.cardId));
                CHECK(std::isfinite(placement.x) && std::isfinite(placement.y));
            }
            ++updateCount;
        }
    }
    std::printf("%d updates, %zu cards at the end\n", updateCount, gameState.cardsById().size());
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
    if (argumentCount == 3 && std::string_view(arguments[1]) == "--recording") {
        playsRecording(arguments[2]);
    } else if (argumentCount == 2) {
        readsFramesWrittenByCSharp(arguments[1]);
    } else {
        readsFramesSplitAnywhere();
        updateReplacesTheWholeCard();
        refusesUpdateAfterGap();
        rejectsCorruptFrames();
        laysOutTheTable();
        replaysAtThePaceOfTheGame();
        cleansThePromptText();
    }
    std::puts("OK");
    return 0;
}
