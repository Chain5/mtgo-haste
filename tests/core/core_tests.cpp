#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "core/game/attack_all.h"
#include "core/game/game_state.h"
#include "core/game/playable.h"
#include "core/game/sideboard.h"
#include "core/interaction/choice_list.h"
#include "core/interaction/interaction.h"
#include "core/interaction/prompt_text.h"
#include "core/layout/table_layout.h"
#include "core/stream/frame_reader.h"
#include "core/stream/frame_writer.h"
#include "core/stream/replay.h"

namespace protocol = Haste::Protocol;


namespace {

// The file argument of the modes that ctest runs (see tests/CMakeLists.txt), each a skipped test case below.
std::string fixturePath;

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

TEST_CASE("reads frames split anywhere") {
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
            REQUIRE(gameState.apply(*envelope->message_as_Update()));
            if (messageCount == 1) {
                REQUIRE(gameState.cardsById().at(10).actions.at(0)->name == "Play");
            }
        }
    }

    REQUIRE(messageCount == 2);
    REQUIRE(gameState.cardsById().size() == 1);
    REQUIRE(gameState.cardsById().at(11).source_id == 10);
    REQUIRE(gameState.cardsById().at(11).zone == protocol::Zone::Battlefield);
    REQUIRE(gameState.game().turn == 3); // not in the second update: it stays
    REQUIRE(gameState.playersBySeat().at(1).name == "Alice");
}

TEST_CASE("update replaces the whole card") {
    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(snapshotFrame(1));
    REQUIRE(gameState.apply(*frameReader.next()->message_as_Update()));

    protocol::UpdateT update;
    update.sequence = 2;
    update.cards.push_back(makeCard(10, 5, protocol::Zone::Hand)); // the same card, with no action any more
    frameReader.append(toFrame(update));
    REQUIRE(gameState.apply(*frameReader.next()->message_as_Update()));
    REQUIRE(gameState.cardsById().at(10).actions.empty());
}

TEST_CASE("refuses update after gap") {
    haste::FrameReader frameReader;
    haste::GameState gameState;

    frameReader.append(islandPlayedFrame(1));
    REQUIRE(!gameState.apply(*frameReader.next()->message_as_Update())); // no snapshot yet

    frameReader.append(snapshotFrame(1));
    REQUIRE(gameState.apply(*frameReader.next()->message_as_Update()));
    frameReader.append(islandPlayedFrame(3));
    REQUIRE(!gameState.apply(*frameReader.next()->message_as_Update()));
    REQUIRE(gameState.cardsById().contains(10)); // a refused update changes nothing

    frameReader.append(snapshotFrame(9));
    REQUIRE(gameState.apply(*frameReader.next()->message_as_Update())); // a snapshot is always good
}

haste::GameState stateOf(const protocol::UpdateT& update) {
    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(toFrame(update));
    REQUIRE(gameState.apply(*frameReader.next()->message_as_Update()));
    return gameState;
}

const haste::CardPlacement& placementOf(const haste::TableLayout& layout, std::int32_t cardId) {
    const auto placement = std::ranges::find(layout.cards, cardId, &haste::CardPlacement::cardId);
    REQUIRE(placement != layout.cards.end());
    return *placement;
}

TEST_CASE("lays out the table") {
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
    add(7, protocol::Zone::Battlefield, 2, "Creature");
    add(8, protocol::Zone::Stack, 2, "Instant");
    add(9, protocol::Zone::OpponentTriggers, 2, "Creature"); // a cascade waiting to go on the stack
    for (std::int32_t land = 100; land < 160; ++land) {
        add(land, protocol::Zone::Battlefield, 2, "Land").is_tapped = true;
    }

    constexpr float Width = 1600;
    constexpr float Height = 900;
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), Width, Height);

    REQUIRE(layout.cards.size() == update.cards.size() - 1); // a revealed card is behind its icon
    for (const haste::CardPlacement& placement : layout.cards) {
        const float halfWidth = (placement.isTapped ? placement.height : placement.width) / 2;
        const float halfHeight = (placement.isTapped ? placement.width : placement.height) / 2;
        REQUIRE(placement.x - halfWidth >= 0);
        REQUIRE(placement.x + halfWidth <= Width);
        REQUIRE(placement.y - halfHeight >= 0);
        REQUIRE(placement.y + halfHeight <= Height);
        REQUIRE(placement.x + halfWidth <= layout.chatArea.x);
        REQUIRE(placement.y - halfHeight >= layout.titleBar.height);
    }
    REQUIRE(haste::contains(layout.stackArea, placementOf(layout, 8).x, placementOf(layout, 8).y));
    REQUIRE(&placementOf(layout, 8) == &layout.cards[layout.firstStackCard]);
    REQUIRE(haste::contains(layout.stackArea, placementOf(layout, 9).x, placementOf(layout, 9).y));
    REQUIRE(haste::isInStackWindow(protocol::Zone::OpponentTriggers));
    REQUIRE_FALSE(haste::isInStackWindow(protocol::Zone::Battlefield));

    // The stack window stays where the player put it, inside the table.
    const haste::TableLayout moved = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, haste::Rect{700, 300, 200, 260});
    REQUIRE(moved.stackArea.x == 700);
    REQUIRE(moved.stackArea.y == 300);
    REQUIRE(moved.stackArea.height == 260);
    REQUIRE(haste::contains(moved.stackArea, placementOf(moved, 8).x, placementOf(moved, 8).y));
    // A narrow window too short for both cards stacks them, and still shows the top of the one behind, as in MTGO.
    REQUIRE(placementOf(moved, 9).x == placementOf(moved, 8).x);
    REQUIRE(placementOf(moved, 9).y - placementOf(moved, 8).y >= 0.1F * placementOf(moved, 8).height);
    // A wide window shows them side by side, the newest on the right.
    const haste::TableLayout wideStack = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, haste::Rect{300, 300, 600, 260});
    REQUIRE(placementOf(wideStack, 9).y == placementOf(wideStack, 8).y);
    REQUIRE(placementOf(wideStack, 9).x - placementOf(wideStack, 8).x >= placementOf(wideStack, 8).width);
    const haste::CardPlacement& newest = placementOf(wideStack, 9);
    REQUIRE(haste::contains(wideStack.stackArea, newest.x + newest.width / 2 - 1, newest.y)); // still inside the window
    const haste::TableLayout outside = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, haste::Rect{5000, -50, 200, 260});
    REQUIRE(outside.stackArea.x + outside.stackArea.width <= Width);
    REQUIRE(outside.stackArea.y >= outside.titleBar.height);
    REQUIRE(std::ranges::find(layout.piles, haste::Pile{2, haste::PileKind::Revealed}, &haste::PilePlace::pile)->cardCount == 1);
    REQUIRE(placementOf(layout, 1).y < placementOf(layout, 2).y); // the opponent is above
    REQUIRE(placementOf(layout, 2).y < placementOf(layout, 100).y); // creatures are in front of lands
    REQUIRE(placementOf(layout, 100).y < placementOf(layout, 4).y); // the hand is at the bottom
    REQUIRE(&placementOf(layout, 3) < &placementOf(layout, 2)); // the aura is drawn behind its creature
    REQUIRE(placementOf(layout, 3).x == placementOf(layout, 2).x);

    // The steps are under the two battlefields, and every card is on its own side.
    const auto bottomOf = [&](const haste::TableLayout& table, std::int32_t cardId) {
        return placementOf(table, cardId).y + placementOf(table, cardId).height / 2;
    };
    REQUIRE(bottomOf(layout, 1) <= layout.localField.y);
    REQUIRE(placementOf(layout, 2).y - placementOf(layout, 2).height / 2 >= layout.localField.y);
    REQUIRE(bottomOf(layout, 100) <= layout.stepBar.y);
    REQUIRE(layout.stepBar.y + layout.stepBar.height <= placementOf(layout, 4).y);
    REQUIRE(layout.redZone.height == 0);
    REQUIRE(layout.stepBar.x + layout.stepBar.width <= layout.chatArea.x);

    // In combat the attacker enters the red zone, the others stay out of it.
    update.game = std::make_unique<protocol::GameInfoT>();
    update.game->phase = protocol::Phase::CombatDamage;
    REQUIRE(haste::layoutTable(stateOf(update), Width, Height).redZone.height == 0); // nobody attacks
    update.cards[1]->is_attacking = true;
    const haste::TableLayout combat = haste::layoutTable(stateOf(update), Width, Height);
    const auto topOf = [&](std::int32_t cardId) { return placementOf(combat, cardId).y - placementOf(combat, cardId).height / 2; };
    const float zoneBottom = combat.redZone.y + combat.redZone.height;
    REQUIRE(topOf(2) < zoneBottom);
    REQUIRE(topOf(2) >= combat.localField.y);
    REQUIRE(topOf(7) >= zoneBottom);
    REQUIRE(bottomOf(combat, 1) <= combat.redZone.y);

    // The settings: a red zone also out of combat, no step bar.
    update.cards[1]->is_attacking = false;
    const haste::TableLayout chosen = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, {}, {true, false});
    REQUIRE(chosen.redZone.height > 0);
    REQUIRE(chosen.stepBar.height == 0);
    // Wider columns narrow the battlefields; too far, they stop.
    haste::TableOptions wide;
    wide.leftShare = 0.2F;
    wide.rightShare = 0.9F;
    const haste::TableLayout widened = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, {}, wide);
    REQUIRE(widened.localField.x == Width * 0.2F);
    REQUIRE(widened.chatArea.x >= Width * (1 - haste::MaxRightShare));
}

TEST_CASE("opens a pile") {
    protocol::UpdateT update;
    update.is_snapshot = true;
    for (std::int32_t id = 1; id <= 60; ++id) {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Graveyard));
        update.cards.back()->zone_seat = 2;
    }
    const haste::GameState gameState = stateOf(update);
    const haste::Pile graveyard{2};
    for (const float width : {900.0F, 1600.0F}) {
        const haste::TableLayout top = haste::layoutTable(gameState, width, 900, graveyard, -1);
        const haste::TableLayout bottom = haste::layoutTable(gameState, width, 900, graveyard, 1000);
        REQUIRE(top.openPile);
        REQUIRE(top.openPile->cardCount == 60);
        REQUIRE(top.openPile->firstRow == 0);
        REQUIRE(top.cards[top.openPile->firstCard].cardId == 60); // the newest first
        REQUIRE(bottom.openPile->firstRow == top.openPile->lastFirstRow);
        REQUIRE(bottom.cards.back().cardId == 1);
        for (const haste::CardPlacement& placement : top.cards) {
            const haste::Rect& area = top.openPile->area;
            REQUIRE(haste::contains(area, placement.x - placement.width / 2, placement.y - placement.height / 2));
            REQUIRE(haste::contains(area, placement.x + placement.width / 2, placement.y + placement.height / 2));
        }
    }
    REQUIRE(!haste::layoutTable(gameState, 1600, 900, haste::Pile{2, haste::PileKind::Exile}).openPile); // an empty one

    // The opponent's graveyard shows only its newest card.
    const haste::TableLayout closed = haste::layoutTable(gameState, 1600, 900);
    const haste::PilePlace& theirs = *std::ranges::find(closed.piles, graveyard, &haste::PilePlace::pile);
    REQUIRE(closed.cards.size() == 1);
    REQUIRE(closed.cards.back().cardId == 60);
    REQUIRE(theirs.shownCount == 1);
    REQUIRE(theirs.cardCount == 60);
    REQUIRE(haste::contains(theirs.fan, closed.cards.back().x, closed.cards.back().y - closed.cards.back().height / 2));

    // Ours is a list of names, the newest last.
    protocol::UpdateT ours;
    ours.is_snapshot = true;
    for (std::int32_t id = 1; id <= 60; ++id) {
        ours.cards.push_back(makeCard(id, 0, protocol::Zone::Graveyard));
        ours.cards.back()->zone_seat = 1;
    }
    const haste::TableLayout listed = haste::layoutTable(stateOf(ours), 1600, 900);
    const haste::PilePlace& list = *std::ranges::find(listed.piles, haste::Pile{1}, &haste::PilePlace::pile);
    REQUIRE(listed.cards.size() > 3);
    REQUIRE(listed.cards.size() < 60);
    REQUIRE(listed.cards.back().cardId == 60);
    REQUIRE(list.shownCount == listed.cards.size());
    for (const haste::CardPlacement& placement : listed.cards) {
        const float top = placement.y - placement.height / 2;
        REQUIRE(haste::contains(list.fan, placement.x, top));
        REQUIRE(placement.visibleHeight > 0);
        REQUIRE(top + placement.visibleHeight <= list.fan.y + list.fan.height + 0.1F); // cut at its bottom
    }

    // Every graveyard has cards of the same size, also when the column is wide: then they go in columns.
    for (std::int32_t id = 61; id <= 62; ++id) {
        ours.cards.push_back(makeCard(id, 0, protocol::Zone::Graveyard));
        ours.cards.back()->zone_seat = 2;
    }
    haste::TableOptions wide;
    wide.leftShare = haste::MaxLeftShare;
    const haste::TableLayout both = haste::layoutTable(stateOf(ours), 1600, 900, {}, 0, {}, {}, wide);
    REQUIRE(std::ranges::all_of(both.cards, [&](const haste::CardPlacement& placement) { return placement.width == both.cards[0].width; }));
    REQUIRE(std::ranges::adjacent_find(both.cards, std::ranges::not_equal_to{}, &haste::CardPlacement::x) != both.cards.end());
}

// One card with one action, and a prompt with OK.
protocol::UpdateT tableWithAction(const protocol::ActionT& action) {
    protocol::UpdateT update;
    update.is_snapshot = true;
    update.game = std::make_unique<protocol::GameInfoT>();
    update.game->prompt = std::make_unique<protocol::PromptT>();
    update.game->prompt->text = "Cast spells";
    update.game->prompt->options.push_back(std::make_unique<protocol::ActionT>());
    update.game->prompt->options.back()->name = "OK";
    update.game->prompt->options.back()->is_default = true;
    update.cards.push_back(makeCard(20, 0, protocol::Zone::Hand));
    update.cards.back()->actions.push_back(std::make_unique<protocol::ActionT>(action));
    return update;
}

std::unique_ptr<protocol::TargetSetT> targetSet(int minimum, int maximum, std::vector<std::int32_t> legalTargetIds, int mode = -1) {
    auto targetSet = std::make_unique<protocol::TargetSetT>();
    targetSet->minimum = minimum;
    targetSet->maximum = maximum;
    targetSet->legal_target_ids = std::move(legalTargetIds);
    targetSet->mode = static_cast<std::int8_t>(mode);
    return targetSet;
}

// The prompt asks this, next to OK.
haste::GameState stateWithOption(protocol::ActionT option) {
    protocol::UpdateT update = tableWithAction({});
    option.id = 1;
    update.game->prompt->options.push_back(std::make_unique<protocol::ActionT>(option));
    return stateOf(update);
}

TEST_CASE("answers the prompt") {
    const haste::GameState gameState = stateOf(tableWithAction({}));
    haste::Interaction interaction;
    REQUIRE(interaction.text(gameState) == "Cast spells");
    interaction.pressDefault(gameState);
    const auto command = interaction.takeCommand();
    REQUIRE(command);
    REQUIRE(command->card_id == 0);
    REQUIRE(command->action_id == 0);
    REQUIRE(interaction.isWaitingFor(0));
    REQUIRE_FALSE(interaction.isWaitingFor(7));

    interaction.pressDefault(gameState); // a double click: the first OK has no answer yet
    REQUIRE(!interaction.takeCommand());
    interaction.onTableChanged(gameState);
    REQUIRE(!interaction.isWaiting());
    interaction.pressDefault(gameState);
    REQUIRE(interaction.takeCommand());
    interaction.advance(haste::Interaction::AnswerTimeoutSeconds); // no answer ever came
    interaction.pressDefault(gameState);
    REQUIRE(interaction.takeCommand());
}

TEST_CASE("chooses what a click is for") {
    protocol::ActionT action;
    action.id = 4;
    const haste::GameState gameState = stateOf(tableWithAction(action));
    haste::Interaction interaction;
    interaction.clickCard(gameState, 20, haste::Interaction::Click::List);
    REQUIRE_FALSE(interaction.takeCommand());
    REQUIRE(interaction.buttons(gameState).size() == 2); // the action and Cancel
    interaction.cancel();

    protocol::UpdateT update = tableWithAction(action);
    auto mana = std::make_unique<protocol::ActionT>();
    mana->id = 1;
    mana->is_mana = true;
    update.cards.back()->actions.push_back(std::move(mana));
    update.game->prompt->options.back()->name = "Yes";
    interaction.clickCard(stateOf(update), 20, haste::Interaction::Click::Mana);
    REQUIRE(interaction.takeCommand()->action_id == 1);
    interaction.onTableChanged(stateOf(update));
    interaction.pressNamed(stateOf(update), "No");
    REQUIRE(!interaction.takeCommand());
    interaction.pressNamed(stateOf(update), "Yes");
    REQUIRE(interaction.takeCommand()->card_id == 0);
}

TEST_CASE("chooses targets") {
    protocol::ActionT cast;
    cast.target_sets.push_back(targetSet(1, 1, {7, 9}));
    cast.target_sets.push_back(targetSet(0, 2, {0, 7, 9})); // player 0 is a target too
    const haste::GameState gameState = stateOf(tableWithAction(cast));
    haste::Interaction interaction;

    interaction.clickCard(gameState, 20);
    REQUIRE(!interaction.takeCommand());
    REQUIRE(interaction.isLegalTarget(7));
    REQUIRE_FALSE(interaction.isLegalTarget(20));
    interaction.clickCard(gameState, 20); // not a target: nothing happens
    interaction.clickCard(gameState, 7); // the first set is full, on to the second
    interaction.clickPlayer(0);
    REQUIRE(interaction.timesChosen(0) == 1);
    interaction.clickPlayer(0); // changed their mind
    REQUIRE(interaction.timesChosen(0) == 0);
    interaction.clickPlayer(0);
    interaction.pressDefault(gameState); // Done
    const auto command = interaction.takeCommand();
    REQUIRE(command);
    REQUIRE(command->card_id == 20);
    REQUIRE(command->targets.size() == 2);
    REQUIRE(command->targets[0]->target_ids == std::vector<std::int32_t>{7});
    REQUIRE(command->targets[1]->target_set == 1);
    REQUIRE(command->targets[1]->target_ids == std::vector<std::int32_t>{0});

    interaction.onTableChanged(gameState);
    interaction.clickCard(gameState, 20);
    interaction.clickCard(gameState, 7);
    interaction.onTableChanged(gameState); // the table moved under the player: start again
    REQUIRE_FALSE(interaction.isLegalTarget(9));
    REQUIRE(interaction.timesChosen(7) == 0);
    REQUIRE_FALSE(interaction.takeCommand());
}

TEST_CASE("divides damage") {
    protocol::ActionT cast;
    cast.target_sets.push_back(targetSet(1, 2, {7, 8, 9}));
    cast.target_sets.back()->is_distributed = true;
    cast.target_sets.back()->must_assign_all = true;
    cast.target_sets.back()->total_to_assign = 3;
    const haste::GameState gameState = stateOf(tableWithAction(cast));
    haste::Interaction interaction;

    interaction.clickCard(gameState, 20);
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 9);
    interaction.clickCard(gameState, 8); // a third target is too many
    REQUIRE(interaction.buttons(gameState).size() == 1); // only Cancel: one is still to assign
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 7); // nothing is left
    REQUIRE(interaction.timesChosen(7) == 2);
    REQUIRE(interaction.timesChosen(8) == 0);
    interaction.pressDefault(gameState);
    REQUIRE((interaction.takeCommand()->targets.at(0)->target_ids == std::vector<std::int32_t>{7, 9, 7}));
}

TEST_CASE("divides combat damage") {
    const auto tableOf = [](std::int32_t bearMinimum) {
        protocol::UpdateT update = tableWithAction({});
        protocol::ActionT& ok = *update.game->prompt->options.back();
        for (const std::int32_t targetId : {7, 9, 0}) { // two blockers, and the player behind them
            ok.damage.push_back(std::make_unique<protocol::DamageShareT>());
            ok.damage.back()->target_id = targetId;
            ok.damage.back()->maximum = 3;
        }
        ok.damage[0]->minimum = bearMinimum;
        ok.damage[0]->amount = 3;
        return update;
    };
    const haste::GameState gameState = stateOf(tableOf(1));
    haste::Interaction interaction;
    interaction.onTableChanged(gameState);
    using Damage = haste::Interaction::Damage;
    REQUIRE((interaction.damageOn(7) == Damage{3, true, false}));
    REQUIRE((interaction.damageOn(9) == Damage{0, false, false}));
    interaction.changeDamage(9, 1); // all of it is assigned already
    interaction.changeDamage(9, -1);
    REQUIRE(interaction.damageOn(9)->amount == 0);
    for (int click = 0; click < 5; ++click) {
        interaction.changeDamage(7, -1); // down to its minimum
    }
    REQUIRE((interaction.damageOn(7) == Damage{1, false, true}));
    REQUIRE(interaction.buttons(gameState).empty()); // not all of it is assigned
    interaction.changeDamage(0, 1);
    interaction.onTableChanged(gameState); // a clock or another card: the same question
    interaction.changeDamage(9, 1);
    REQUIRE((interaction.damageOn(0) == Damage{1, true, false}));
    REQUIRE(interaction.damageOn(9)->amount == 1);
    interaction.pressDefault(gameState);
    const auto command = interaction.takeCommand();
    REQUIRE(command);
    REQUIRE(command->targets.size() == 1);
    std::vector<std::int32_t> targetIds = command->targets[0]->target_ids;
    std::ranges::sort(targetIds);
    REQUIRE((targetIds == std::vector<std::int32_t>{0, 7, 9}));

    interaction.onTableChanged(stateOf(tableOf(0))); // the next attacker starts from its own proposal
    REQUIRE(interaction.damageOn(7)->amount == 3);
    interaction.onTableChanged(stateOf(tableWithAction({})));
    REQUIRE(!interaction.damageOn(7));

    const haste::Rect area = haste::layoutDamage(haste::CardPlacement{7, 100, 100, 60, 80, true});
    REQUIRE(haste::damageArrowAt(area, 75, 100) == -1);
    REQUIRE(haste::damageArrowAt(area, 125, 100) == 1);
    REQUIRE(haste::damageArrowAt(area, 100, 100) == 0);
    REQUIRE(haste::damageArrowAt(area, 75, 130) == 0);
}

// Whether a card with this cost is playable, with these mana abilities on the table, one card each, and this pool.
bool isPlayable(const char* manaCost, const std::vector<std::vector<const char*>>& manaCards, int greenInPool = 0,
                const char* name = "Cast") {
    protocol::ActionT cast;
    cast.name = name;
    cast.mana_cost = manaCost;
    protocol::UpdateT update = tableWithAction(cast);
    std::int32_t cardId = 100;
    for (const std::vector<const char*>& abilities : manaCards) {
        update.cards.push_back(makeCard(cardId++, 0, protocol::Zone::Battlefield));
        for (const char* ability : abilities) {
            update.cards.back()->actions.push_back(std::make_unique<protocol::ActionT>());
            update.cards.back()->actions.back()->name = ability;
            update.cards.back()->actions.back()->is_mana = true;
            update.cards.back()->actions.back()->mana_cost = ability[1] == '1' ? "1" : "";
        }
    }
    update.players.push_back(std::make_unique<protocol::PlayerT>());
    update.players.back()->seat = 1;
    update.players.back()->is_local = true;
    update.players.back()->mana.push_back(std::make_unique<protocol::ManaT>());
    update.players.back()->mana.back()->color = protocol::Color::Green;
    update.players.back()->mana.back()->amount = greenInPool;
    const auto cardIds = haste::playableCardIds(stateOf(update));
    REQUIRE(cardIds.size() == (cardIds.contains(20) ? 1 : 0)); // what only gives mana is never there
    return cardIds.contains(20);
}

TEST_CASE("knows what can be paid") {
    const std::vector<const char*> forest = {"{T}: Add {G}."};
    const std::vector<const char*> mountain = {"{T}: Add {R}."};
    const std::vector<const char*> both = {"{T}: Add {R}.", "{T}: Add {G}."};
    const std::vector<const char*> filter = {"{1}, {T}: Add {R}.", "{1}, {T}: Add {G}."};

    REQUIRE_FALSE(isPlayable("1G", {}));
    REQUIRE_FALSE(isPlayable("1G", {forest}));
    REQUIRE(isPlayable("1G", {forest, mountain}));
    REQUIRE_FALSE(isPlayable("1G", {mountain, mountain}));
    REQUIRE(isPlayable("1G", {forest}, 1));
    REQUIRE(isPlayable("RG", {both, forest}));
    REQUIRE_FALSE(isPlayable("RR", {both, forest})); // a land with two colors is one mana
    REQUIRE(isPlayable("3", {{"{T}: Add {CC}."}, forest}));
    REQUIRE_FALSE(isPlayable("C", {forest}));
    REQUIRE(isPlayable("R", {forest, filter}));
    REQUIRE_FALSE(isPlayable("1R", {forest, filter}));
    REQUIRE_FALSE(isPlayable("R", {filter}));
    REQUIRE(isPlayable("#rg-", {forest}));
    REQUIRE_FALSE(isPlayable("#wu-", {forest}));
    REQUIRE(isPlayable("#gp-", {}));
    REQUIRE(isPlayable("XR", {mountain}));
    REQUIRE_FALSE(isPlayable("a", {forest}));
    REQUIRE(isPlayable("B", {{"{T}: Add one mana of any color."}}));
    REQUIRE(isPlayable("", {}));
    REQUIRE(isPlayable("?", {})); // when not sure, it is
    REQUIRE(!isPlayable("", {}, 0, "Clear \"always yield\" choice."));
}

TEST_CASE("chooses modes") {
    protocol::ActionT cast;
    for (const std::uint8_t index : {0, 1}) {
        cast.modes.push_back(std::make_unique<protocol::ModeT>());
        cast.modes.back()->index = index;
        cast.target_sets.push_back(targetSet(1, 1, {7}, index));
    }
    cast.mode_minimum = cast.mode_maximum = 1;
    const haste::GameState gameState = stateOf(tableWithAction(cast));
    haste::Interaction interaction;

    interaction.clickCard(gameState, 20);
    interaction.press(gameState, 1);
    interaction.clickCard(gameState, 7);
    const auto command = interaction.takeCommand();
    REQUIRE(command);
    REQUIRE(command->modes == std::vector<std::uint8_t>{1});
    REQUIRE(command->targets.size() == 1);
    REQUIRE(command->targets[0]->target_set == 1); // the other mode asks nothing
}

// Choose three, the first up to three times with a target each, the second once, for two.
TEST_CASE("chooses the same mode twice") {
    protocol::ActionT cast;
    for (const std::uint8_t index : {0, 1}) {
        cast.modes.push_back(std::make_unique<protocol::ModeT>());
        cast.modes.back()->index = index;
        cast.modes.back()->text = index == 0 ? "Bounce" : "Draw";
    }
    cast.modes[0]->maximum = 3;
    cast.modes[1]->weight = 2;
    cast.target_sets.push_back(targetSet(1, 1, {7, 9}, 0));
    cast.target_sets.push_back(targetSet(1, 1, {8}));
    cast.mode_minimum = 2;
    cast.mode_maximum = 3;
    const haste::GameState gameState = stateOf(tableWithAction(cast));
    haste::Interaction interaction;

    interaction.clickCard(gameState, 20);
    interaction.press(gameState, 0);
    interaction.press(gameState, 0);
    REQUIRE(interaction.buttons(gameState)[0].text == "[x2] Bounce");
    interaction.press(gameState, 1); // it weighs two, and there is room for one
    REQUIRE(interaction.buttons(gameState)[1].text == "Draw");
    interaction.press(gameState, 0);
    interaction.press(gameState, 0); // once more than allowed: from zero
    REQUIRE(interaction.buttons(gameState)[0].text == "Bounce");
    interaction.press(gameState, 0);
    interaction.press(gameState, 0);
    interaction.pressDefault(gameState);
    interaction.clickCard(gameState, 8); // what is asked whatever the modes comes first
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 9);
    const auto command = interaction.takeCommand();
    REQUIRE(command);
    REQUIRE((command->modes == std::vector<std::uint8_t>{0, 0}));
    REQUIRE(command->targets.size() == 3);
    REQUIRE(command->targets[0]->target_set == 1);
    REQUIRE(command->targets[1]->target_set == 0);
    REQUIRE(command->targets[2]->target_set == 0);
    REQUIRE(command->targets[1]->target_ids.front() == 7);
    REQUIRE(command->targets[2]->target_ids.front() == 9);
}

TEST_CASE("puts cards in order") {
    protocol::UpdateT update = tableWithAction({});
    update.game->prompt->options.back()->ordered_ids = {7, 8, 9};
    const haste::GameState gameState = stateOf(update);
    haste::Interaction interaction;
    interaction.onTableChanged(gameState);
    REQUIRE(interaction.orderOf(7) == 1);
    REQUIRE(interaction.orderOf(9) == 3);
    REQUIRE(interaction.orderOf(20) == 0);
    interaction.clickCard(gameState, 9);
    interaction.clickCard(gameState, 8);
    interaction.onTableChanged(gameState); // a clock or another card: the same question
    REQUIRE(interaction.orderOf(9) == 1);
    REQUIRE(interaction.orderOf(8) == 2);
    REQUIRE(interaction.orderOf(7) == 3);
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 8); // all clicked: this one starts again
    REQUIRE(interaction.orderOf(8) == 1);
    REQUIRE(interaction.orderOf(9) == 2);
    interaction.pressDefault(gameState);
    REQUIRE((interaction.takeCommand()->targets.at(0)->target_ids == std::vector<std::int32_t>{8, 9, 7}));
}

TEST_CASE("chooses from a list") {
    protocol::ActionT option;
    option.name = "Creature type";
    option.choices.assign(30, "Elf");
    const haste::GameState withList = stateWithOption(option);
    haste::Interaction interaction;
    interaction.onTableChanged(withList);
    REQUIRE(interaction.listedChoice() != nullptr);
    REQUIRE(interaction.buttons(withList).size() == 1); // only Cancel
    interaction.cancel();
    REQUIRE(interaction.listedChoice() == nullptr);
    REQUIRE(interaction.buttons(withList).size() == 2); // OK and Choose
    interaction.press(withList, 1);
    interaction.choose(29);
    const auto command = interaction.takeCommand();
    REQUIRE(command);
    REQUIRE(command->action_id == 1);
    REQUIRE(command->choice == 29);

    option.choices.clear();
    option.number = std::make_unique<protocol::NumberRangeT>();
    interaction.onTableChanged(stateWithOption(option));
    REQUIRE(interaction.listedChoice()->number);
    interaction.choose(100);
    REQUIRE(interaction.takeCommand()->choice == 100);
    interaction.choose(5); // nothing is asked any more
    REQUIRE(!interaction.takeCommand());

    protocol::UpdateT update = tableWithAction({});
    update.cards.back()->subtypes = {"Goblin", "Wizard"};
    const haste::ChoiceList choiceList({"Angel", "Lim-D\xC3\xBBl", "Wizard", "Hobgoblin", "Goblin"}, stateOf(update));
    REQUIRE((choiceList.find("", 3) == std::vector<std::size_t>{2, 4, 0}));
    REQUIRE((choiceList.find("goblin", 9) == std::vector<std::size_t>{4, 3}));
    REQUIRE((choiceList.find("DUL", 9) == std::vector<std::size_t>{1}));
    REQUIRE(choiceList.find("elf", 9).empty());
}

TEST_CASE("confirms its own target") {
    protocol::ActionT cast;
    cast.target_sets.push_back(targetSet(1, 1, {7, 20}));
    cast.target_sets.back()->confirms_own = true;
    protocol::UpdateT update = tableWithAction(cast);
    update.cards.push_back(makeCard(7, 0, protocol::Zone::Battlefield));
    update.cards.back()->controller_seat = 2;
    update.cards.front()->controller_seat = 1;
    update.players.push_back(std::make_unique<protocol::PlayerT>());
    update.players.back()->seat = 1;
    update.players.back()->is_local = true;
    const haste::GameState gameState = stateOf(update);
    haste::Interaction interaction;

    interaction.clickCard(gameState, 20);
    interaction.clickCard(gameState, 20);
    REQUIRE_FALSE(interaction.takeCommand());
    REQUIRE(interaction.text(gameState) == "Do you want to target your own Island?");
    interaction.press(gameState, 0);
    REQUIRE(interaction.takeCommand()->targets.at(0)->target_ids.front() == 20);
    interaction.onTableChanged(gameState);
    interaction.clickCard(gameState, 20);
    interaction.clickCard(gameState, 7); // the opponent's: no question
    REQUIRE(interaction.takeCommand());
}

TEST_CASE("leaves to MTGO what it cannot do") {
    protocol::UpdateT update = tableWithAction({});
    update.game->prompt->options.push_back(std::make_unique<protocol::ActionT>());
    update.game->prompt->options.back()->must_use_mtgo = true;
    const haste::GameState gameState = stateOf(update);
    haste::Interaction interaction;
    interaction.pressDefault(gameState); // OK alone would confirm what the player cannot see here
    REQUIRE(interaction.buttons(gameState).empty());
    REQUIRE_FALSE(interaction.takeCommand());
}

TEST_CASE("finds what is under the mouse") {
    haste::TableLayout layout;
    layout.cards = {{1, 100, 100, 60, 80, false}, {2, 120, 100, 60, 80, true}};
    REQUIRE(haste::cardAt(layout, 75, 100) == 1);
    REQUIRE(haste::cardAt(layout, 110, 100) == 2); // the one on top
    REQUIRE(haste::cardAt(layout, 120, 135) == 1); // above a tapped card, which is lower than it is wide
    REQUIRE(haste::cardAt(layout, 300, 300) == 0);
    layout.openPile = {{}, {0, 0, 200, 200}, 1, 1};
    REQUIRE(haste::cardAt(layout, 75, 100) == 0);
    REQUIRE(haste::cardAt(layout, 110, 100) == 2); // the open pile hides the table

    const haste::Rect area = {1300, 500, 300, 350};
    for (const std::size_t count : {1, 3, 25}) {
        const std::vector<haste::Rect> buttons = haste::layoutButtons(area, count);
        REQUIRE(buttons.size() == count);
        for (const haste::Rect& button : buttons) {
            REQUIRE(haste::contains(area, button.x, button.y));
            REQUIRE(haste::contains(area, button.x + button.width - 1, button.y + button.height - 1));
            REQUIRE(std::ranges::count_if(buttons, [&](const haste::Rect& other) { return haste::contains(other, button.x, button.y); }) == 1);
        }
    }
}

TEST_CASE("keeps the preview in the window") {
    const haste::Rect inNarrowWindow = haste::layoutPreview({1, 450, 800, 100, 140}, 0.73F, 900, 1600);
    REQUIRE(!haste::contains(inNarrowWindow, 450, 800));
    for (const float ratio : {0.73F, 1.4F}) {
        for (const haste::CardPlacement& placement : {haste::CardPlacement{1, 50, 20, 100, 140}, {1, 1550, 880, 100, 140, true}}) {
            const haste::Rect preview = haste::layoutPreview(placement, ratio, 1600, 900);
            REQUIRE(preview.x >= 0);
            REQUIRE(preview.x + preview.width <= 1600);
            REQUIRE(preview.y >= 0);
            REQUIRE(preview.y + preview.height <= 900);
            REQUIRE(!haste::contains(preview, placement.x, placement.y));
        }
    }
    // Over a card of the hand, it stays above it.
    const haste::Rect above = haste::layoutPreview({1, 30, 800, 100, 140}, 0.73F, 1600, 900, 0.85F, true);
    REQUIRE(above.x >= 0);
    REQUIRE(above.y >= 0);
    REQUIRE(above.y + above.height <= 800 - 70);
    REQUIRE(above.height > 0);
}

// Read back by tests/agent.
TEST_CASE("writesCommand" * doctest::skip()) {
    const char* path = fixturePath.c_str();
    protocol::CommandT command;
    command.sequence = 5;
    command.card_id = 20;
    command.targets.push_back(std::make_unique<protocol::TargetChoiceT>());
    command.targets.back()->target_ids = {7, 7, 9};
    const Bytes frame = haste::toFrame(command);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(frame.size()));
}

TEST_CASE("replays at the pace of the game") {
    Bytes stream;
    for (const std::uint32_t elapsedMs : {0, 100, 60'100}) {
        protocol::UpdateT update;
        update.elapsed_ms = elapsedMs;
        const Bytes frame = toFrame(update);
        stream.insert(stream.end(), frame.begin(), frame.end());
    }

    haste::Replay replay(stream);
    REQUIRE(replay.next() != nullptr);
    REQUIRE(replay.next() == nullptr);
    replay.advance(100);
    REQUIRE(replay.next() != nullptr);
    replay.advance(haste::Replay::MaxPauseMs - 1);
    REQUIRE(replay.next() == nullptr);
    replay.advance(1); // a minute of thinking is cut short
    REQUIRE(replay.next() != nullptr);
    REQUIRE(replay.next() == nullptr);
}

TEST_CASE("cleans the prompt text") {
    REQUIRE(haste::toPlainText("Scry 2. @i(Click a card.)@i") == "Scry 2. (Click a card.)");
    REQUIRE(haste::toPlainText("Pay {6G} for me@home") == "Pay {6G} for me@home");
    REQUIRE((haste::splitText("{2G}: Draw\n1") == std::vector<haste::TextPiece>{{"2", '2'}, {"G", 'G'}, {": "}, {"Draw"}, {"\n"}, {"1"}}));
    REQUIRE((haste::splitText("{#rg-} {x") == std::vector<haste::TextPiece>{{"#rg-", 0x2372672D}, {" "}, {"{x"}})); // a lone { is text
    using Kind = haste::LogPiece::Kind;
    REQUIRE((haste::splitLog("@PAlice casts @[Shock@:1234,56:@] targeting @PBob. @i(x)@i")
           == std::vector<haste::LogPiece>{{"Alice", Kind::Player}, {" casts "}, {"Shock", Kind::Card}, {" targeting "}, {"Bob.", Kind::Player}, {" (x)"}}));
    REQUIRE((haste::splitLog("me@home @[broken") == std::vector<haste::LogPiece>{{"me@home @[broken"}}));
}

// A recording made by the agent: every update must follow the one before.
TEST_CASE("playsRecording" * doctest::skip()) {
    const char* path = fixturePath.c_str();
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.is_open());
    const Bytes stream{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(stream);
    int updateCount = 0;
    while (const protocol::Envelope* envelope = frameReader.next()) {
        if (const protocol::Update* update = envelope->message_as_Update()) {
            REQUIRE(gameState.apply(*update));
            for (const haste::CardPlacement& placement : haste::layoutTable(gameState, 1600, 900).cards) {
                REQUIRE(gameState.cardsById().contains(placement.cardId));
                REQUIRE(std::isfinite(placement.x));
                REQUIRE(std::isfinite(placement.y));
            }
            ++updateCount;
        }
    }
    std::printf("%d updates, %zu cards at the end\n", updateCount, gameState.cardsById().size());
}

TEST_CASE("rejects corrupt frames") {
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
        REQUIRE(hasThrown);
    }
}

TEST_CASE("readsFramesWrittenByCSharp" * doctest::skip()) {
    const char* path = fixturePath.c_str();
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.is_open());
    const Bytes stream{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};

    haste::FrameReader frameReader;
    haste::GameState gameState;
    frameReader.append(stream);

    const protocol::Envelope* envelope = frameReader.next();
    REQUIRE(envelope != nullptr);
    REQUIRE(envelope->message_as_Hello() != nullptr);
    REQUIRE(envelope->message_as_Hello()->protocol_version() == static_cast<std::uint16_t>(protocol::ProtocolVersion::Current));
    REQUIRE(envelope->message_as_Hello()->mtgo_version()->str() == "3.4.1");

    for (int updateNumber = 0; updateNumber < 2; ++updateNumber) {
        envelope = frameReader.next();
        REQUIRE(envelope != nullptr);
        REQUIRE(envelope->message_as_Update() != nullptr);
        REQUIRE(gameState.apply(*envelope->message_as_Update()));
    }
    REQUIRE(gameState.playersBySeat().at(1).name == "Zo\xC3\xAB");
    REQUIRE(gameState.playersBySeat().at(1).life == 17);
    REQUIRE(frameReader.next() == nullptr);
}

TEST_CASE("orders the hand") {
    protocol::UpdateT update;
    update.is_snapshot = true;
    for (std::int32_t id = 10; id <= 12; ++id) {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Hand));
        update.cards.back()->zone_seat = 1;
    }
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), 1600, 900, {}, 0, {12, 10});
    REQUIRE(placementOf(layout, 12).x < placementOf(layout, 10).x);
    REQUIRE(placementOf(layout, 10).x < placementOf(layout, 11).x); // just drawn: last
}

// An aura on a land of the opponent's first row stays on the battlefield, under the title bar.
TEST_CASE("keeps auras in the row") {
    protocol::UpdateT update;
    update.is_snapshot = true;
    update.cards.push_back(makeCard(1, 0, protocol::Zone::Battlefield));
    update.cards.back()->controller_seat = 2;
    update.cards.back()->types = "Land";
    for (std::int32_t id = 2; id <= 3; ++id) {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Battlefield));
        update.cards.back()->controller_seat = 2;
        update.cards.back()->types = "Enchantment, Aura";
        update.cards.back()->attached_to_id = 1;
    }
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), 1600, 900);
    for (const std::int32_t cardId : {1, 2, 3}) {
        const haste::CardPlacement& placement = placementOf(layout, cardId);
        REQUIRE(placement.y - placement.height / 2 >= layout.opponentField.y);
        REQUIRE(placement.y + placement.height / 2 <= layout.localField.y);
    }
    REQUIRE(placementOf(layout, 2).y < placementOf(layout, 1).y);
    REQUIRE(placementOf(layout, 3).y < placementOf(layout, 1).y);
}

TEST_CASE("groups lands") {
    protocol::UpdateT update;
    update.is_snapshot = true;
    for (std::int32_t id = 1; id <= 4; ++id) {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Battlefield));
        update.cards.back()->controller_seat = 1;
        update.cards.back()->types = "Land, Basic";
        update.cards.back()->name = "Island";
    }
    update.cards[1]->is_tapped = update.cards[3]->is_tapped = true;
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), 1600, 900);
    const auto x = [&](std::int32_t cardId) { return placementOf(layout, cardId).x; };
    const float width = placementOf(layout, 1).width;
    REQUIRE(std::abs(x(1) - x(3)) < width / 2);
    REQUIRE(std::abs(x(2) - x(4)) < width / 2); // each with its own
    REQUIRE(std::abs(x(1) - x(2)) > width);
    REQUIRE(std::abs(x(3) - x(4)) > width);
}

TEST_CASE("groups creatures") {
    protocol::UpdateT update;
    update.is_snapshot = true;
    for (std::int32_t id = 1; id <= 5; ++id) {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Battlefield));
        protocol::CardT& card = *update.cards.back();
        card.controller_seat = 1;
        card.types = "Creature";
        card.name = "Goblin";
        card.power = card.toughness = 1;
    }
    update.cards[2]->power = 2;
    update.cards[3]->counters.push_back(std::make_unique<protocol::CounterT>());
    update.cards[4]->is_attacking = true;
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), 1600, 900);
    const auto distance = [&](std::int32_t cardId) { return std::abs(placementOf(layout, cardId).x - placementOf(layout, 1).x); };
    const float width = placementOf(layout, 1).width;
    REQUIRE(distance(2) < width / 2);
    REQUIRE(distance(3) > width / 2);
    REQUIRE(distance(4) > width / 2);
    REQUIRE(distance(5) > width / 2);
}

TEST_CASE("changes the deck") {
    protocol::SideboardingT message;
    message.minimum_main = 4;
    message.maximum_sideboard = 2;
    message.seconds_left = 90;
    const auto add = [&](std::int32_t catalogId, int mainCount, int sideboardCount) {
        auto card = std::make_unique<protocol::DeckCardT>();
        card->catalog_id = catalogId;
        card->main_count = mainCount;
        card->sideboard_count = sideboardCount;
        message.cards.push_back(std::move(card));
    };
    add(20, 0, 2);
    add(30, 4, 0);
    haste::Sideboard sideboard;
    const auto apply = [&] {
        flatbuffers::FlatBufferBuilder builder;
        builder.Finish(protocol::CreateSideboarding(builder, &message));
        sideboard.apply(*flatbuffers::GetRoot<protocol::Sideboarding>(builder.GetBufferPointer()));
    };
    apply();
    REQUIRE(sideboard.isOpen());
    REQUIRE_FALSE(sideboard.hasChanged());
    REQUIRE(sideboard.problem().empty());
    REQUIRE(sideboard.secondsLeft() == 90);

    sideboard.toSideboard(1);
    REQUIRE(sideboard.mainCount() == 3);
    REQUIRE(sideboard.sideboardCount() == 3);
    REQUIRE_FALSE(sideboard.problem().empty());
    sideboard.toMain(0, 5); // no more than there are
    REQUIRE(sideboard.mainCount() == 5);
    REQUIRE(sideboard.sideboardCount() == 1);
    REQUIRE(sideboard.problem().empty());

    message.seconds_left = 60;
    apply(); // the same deck again: what was moved stays
    REQUIRE(sideboard.mainCount() == 5);
    REQUIRE(sideboard.hasChanged());
    REQUIRE(sideboard.secondsLeft() == 60);

    REQUIRE((sideboard.submit().main_deck_ids == std::vector<std::int32_t>{20, 20, 30, 30, 30}));
    sideboard.toMain(1);
    REQUIRE(sideboard.isSubmitted());
    REQUIRE(sideboard.mainCount() == 5);
    sideboard.onRefused("No");
    sideboard.undoChanges();
    REQUIRE_FALSE(sideboard.isSubmitted());
    REQUIRE_FALSE(sideboard.hasChanged());

    message.cards.clear();
    apply();
    REQUIRE(!sideboard.isOpen());
}

TEST_CASE("lines up the blockers") {
    protocol::UpdateT update;
    update.is_snapshot = true;
    update.game = std::make_unique<protocol::GameInfoT>();
    update.game->phase = protocol::Phase::DeclareBlockers;
    const auto add = [&](std::int32_t id, std::uint8_t seat) -> protocol::CardT& {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Battlefield));
        update.cards.back()->controller_seat = seat;
        update.cards.back()->types = "Creature";
        update.cards.back()->name = "Bear " + std::to_string(id);
        return *update.cards.back();
    };
    const auto block = [&](std::int32_t blockerId, std::int32_t attackerId) {
        protocol::CardT& blocker = add(blockerId, 1);
        blocker.is_blocking = true;
        blocker.associations.push_back(std::make_unique<protocol::AssociationT>());
        blocker.associations.back()->kind = "BlockingTarget";
        blocker.associations.back()->target_id = attackerId;
    };
    for (std::int32_t id = 1; id <= 4; ++id) {
        add(id, 1); // who does not block, on the left of the blockers
    }
    add(10, 2).is_attacking = true;
    add(11, 2).is_attacking = true;
    add(12, 2);
    block(20, 11);
    block(21, 10);
    block(22, 10);
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), 1600, 900);
    const auto x = [&](std::int32_t cardId) { return placementOf(layout, cardId).x; };
    const float width = placementOf(layout, 10).width;
    REQUIRE(std::abs(x(20) - x(11)) < 1);
    REQUIRE(std::abs((x(21) + x(22)) / 2 - x(10)) < 1);
    REQUIRE(std::abs(x(21) - x(22)) >= width); // side by side
}

TEST_CASE("attack all chooses the next attacker") {
    protocol::UpdateT update;
    update.sequence = 1;
    update.is_snapshot = true;
    update.game = std::make_unique<protocol::GameInfoT>();
    for (const auto& [seat, name] : {std::pair<std::uint8_t, const char*>{1, "Alice"}, {2, "Bob"}}) {
        update.players.push_back(std::make_unique<protocol::PlayerT>());
        update.players.back()->seat = seat;
        update.players.back()->name = name;
    }
    const auto addCreature = [&](std::int32_t id, const char* attack, std::uint32_t actionId) -> protocol::CardT& {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Battlefield));
        update.cards.back()->actions.push_back(std::make_unique<protocol::ActionT>());
        update.cards.back()->actions.back()->name = attack;
        update.cards.back()->actions.back()->id = actionId;
        return *update.cards.back();
    };
    addCreature(1, "Attack Jace, the Mind Sculptor", 4); // a planeswalker
    addCreature(2, "Attack Bob", 5).actions.back()->confirm_text = "Pay {2}?"; // has a cost: the player decides
    addCreature(3, "Attack Bob", 6).actions.back()->must_use_mtgo = true;
    addCreature(4, "Attack Bob", 7).is_attacking = true;
    REQUIRE(haste::nextAttacker(stateOf(update)) == haste::Attack{1, 4}); // only the planeswalker attack is left

    addCreature(5, "Attack Bob", 8);
    const haste::GameState gameState = stateOf(update);
    REQUIRE(haste::nextAttacker(gameState) == haste::Attack{5, 8}); // a player comes before a planeswalker
    REQUIRE(haste::canStillAttack(gameState.cardsById().at(5)));
    REQUIRE_FALSE(haste::canStillAttack(*makeCard(6, 0, protocol::Zone::Battlefield)));
}

TEST_CASE("cancel attacks chooses the next attacker to withdraw") {
    protocol::UpdateT update;
    update.sequence = 1;
    update.is_snapshot = true;
    update.game = std::make_unique<protocol::GameInfoT>();
    const auto addCreature = [&](std::int32_t id, const char* actionName, bool isAttacking) -> protocol::CardT& {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Battlefield));
        update.cards.back()->is_attacking = isAttacking;
        update.cards.back()->actions.push_back(std::make_unique<protocol::ActionT>());
        update.cards.back()->actions.back()->name = actionName;
        update.cards.back()->actions.back()->id = static_cast<std::uint32_t>(id);
        return *update.cards.back();
    };
    addCreature(1, "Attack Bob", false); // not attacking: nothing to cancel
    addCreature(2, "Don't attack", true).actions.back()->must_use_mtgo = true;
    REQUIRE_FALSE(haste::nextWithdrawal(stateOf(update)));

    addCreature(3, "Don't attack", true);
    const haste::GameState gameState = stateOf(update);
    REQUIRE(haste::nextWithdrawal(gameState) == haste::Attack{3, 3});
    REQUIRE(haste::canStillWithdraw(gameState.cardsById().at(3)));
    REQUIRE_FALSE(haste::canStillWithdraw(gameState.cardsById().at(1)));
}

TEST_CASE("runs the clicks made while waiting") {
    protocol::ActionT action;
    action.id = 4;
    const haste::GameState gameState = stateOf(tableWithAction(action));
    haste::Interaction interaction;
    interaction.clickCard(gameState, 20);
    REQUIRE(interaction.takeCommand());

    interaction.advance(1); // later than a double click
    interaction.clickCard(gameState, 20); // MTGO has not answered yet: queued, not lost
    REQUIRE_FALSE(interaction.takeCommand());
    REQUIRE(interaction.isQueued(20));
    interaction.clickCard(gameState, 20); // a double click: ignored
    interaction.onTableChanged(gameState);
    REQUIRE(interaction.takeCommand()->action_id == 4);
    REQUIRE_FALSE(interaction.isQueued(20));
    interaction.onTableChanged(gameState);
    REQUIRE_FALSE(interaction.takeCommand()); // the double click was not queued

    interaction.advance(1);
    interaction.clickCard(gameState, 20); // nothing is waiting: sent right away
    REQUIRE(interaction.takeCommand());
    interaction.advance(1);
    interaction.clickCard(gameState, 20);
    REQUIRE(interaction.isQueued(20));
    interaction.onRefused("No");
    interaction.onTableChanged(gameState);
    REQUIRE_FALSE(interaction.takeCommand()); // a refusal drops the queue
}

TEST_CASE("a second click on the same card waits for its actions") {
    protocol::ActionT action;
    action.id = 4;
    const haste::GameState gameState = stateOf(tableWithAction(action));
    protocol::UpdateT busyUpdate = tableWithAction(action);
    busyUpdate.cards.back()->actions.clear(); // as MTGO shows an attacker until the server confirms it
    const haste::GameState busyState = stateOf(busyUpdate);
    haste::Interaction interaction;
    interaction.clickCard(gameState, 20);
    REQUIRE(interaction.takeCommand());
    interaction.advance(1);
    interaction.clickCard(gameState, 20);

    interaction.onTableChanged(busyState);
    REQUIRE_FALSE(interaction.takeCommand());
    REQUIRE(interaction.isQueued(20));
    REQUIRE(interaction.isWaiting());
    interaction.onTableChanged(gameState); // the server confirmed: the card can act again
    REQUIRE(interaction.takeCommand()->action_id == 4);

    interaction.advance(1);
    interaction.clickCard(gameState, 20);
    interaction.onTableChanged(busyState);
    interaction.advance(haste::Interaction::AnswerTimeoutSeconds); // the actions never came back
    REQUIRE_FALSE(interaction.isQueued(20));
    interaction.onTableChanged(gameState);
    REQUIRE_FALSE(interaction.takeCommand());
}

} // namespace

int main(int argumentCount, char** arguments) {
    doctest::Context context;
    const auto runOnly = [&](const char* testCase, const char* path) {
        fixturePath = path;
        context.setOption("test-case", testCase);
        context.setOption("no-skip", true);
    };
    if (argumentCount == 3 && std::string_view(arguments[1]) == "--recording") {
        runOnly("playsRecording", arguments[2]);
    } else if (argumentCount == 3 && std::string_view(arguments[1]) == "--write-command") {
        runOnly("writesCommand", arguments[2]);
    } else if (argumentCount == 2 && arguments[1][0] != '-') {
        runOnly("readsFramesWrittenByCSharp", arguments[1]);
    } else {
        context.applyCommandLine(argumentCount, arguments);
    }
    return context.run();
}
