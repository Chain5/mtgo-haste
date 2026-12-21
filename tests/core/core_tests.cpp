#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

#include "core/choice_list.h"
#include "core/playable.h"
#include "core/frame_reader.h"
#include "core/frame_writer.h"
#include "core/game_state.h"
#include "core/interaction.h"
#include "core/prompt_text.h"
#include "core/replay.h"
#include "core/sideboard.h"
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
    add(7, protocol::Zone::Battlefield, 2, "Creature");
    add(8, protocol::Zone::Stack, 2, "Instant");
    add(9, protocol::Zone::OpponentTriggers, 2, "Creature"); // a cascade waiting to go on the stack
    for (std::int32_t land = 100; land < 160; ++land) {
        add(land, protocol::Zone::Battlefield, 2, "Land").is_tapped = true;
    }

    constexpr float Width = 1600;
    constexpr float Height = 900;
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), Width, Height);

    CHECK(layout.cards.size() == update.cards.size() - 1); // a revealed card is behind its icon
    for (const haste::CardPlacement& placement : layout.cards) {
        const float halfWidth = (placement.isTapped ? placement.height : placement.width) / 2;
        const float halfHeight = (placement.isTapped ? placement.width : placement.height) / 2;
        CHECK(placement.x - halfWidth >= 0 && placement.x + halfWidth <= Width);
        CHECK(placement.y - halfHeight >= 0 && placement.y + halfHeight <= Height);
        CHECK(placement.x + halfWidth <= layout.chatArea.x && placement.y - halfHeight >= layout.titleBar.height);
    }
    CHECK(haste::contains(layout.stackArea, placementOf(layout, 8).x, placementOf(layout, 8).y));
    CHECK(&placementOf(layout, 8) == &layout.cards[layout.firstStackCard]);
    CHECK(haste::contains(layout.stackArea, placementOf(layout, 9).x, placementOf(layout, 9).y));
    CHECK(haste::isInStackWindow(protocol::Zone::OpponentTriggers) && !haste::isInStackWindow(protocol::Zone::Battlefield));

    // The stack window stays where the player put it, inside the table.
    const haste::TableLayout moved = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, haste::Rect{700, 300, 200, 260});
    CHECK(moved.stackArea.x == 700 && moved.stackArea.y == 300 && moved.stackArea.height == 260);
    CHECK(haste::contains(moved.stackArea, placementOf(moved, 8).x, placementOf(moved, 8).y));
    const haste::TableLayout outside = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, haste::Rect{5000, -50, 200, 260});
    CHECK(outside.stackArea.x + outside.stackArea.width <= Width && outside.stackArea.y >= outside.titleBar.height);
    CHECK(std::ranges::find(layout.piles, haste::Pile{2, haste::PileKind::Revealed}, &haste::PilePlace::pile)->cardCount == 1);
    CHECK(placementOf(layout, 1).y < placementOf(layout, 2).y); // the opponent is above
    CHECK(placementOf(layout, 2).y < placementOf(layout, 100).y); // creatures are in front of lands
    CHECK(placementOf(layout, 100).y < placementOf(layout, 4).y); // the hand is at the bottom
    CHECK(&placementOf(layout, 3) < &placementOf(layout, 2)); // the aura is drawn behind its creature
    CHECK(placementOf(layout, 3).x == placementOf(layout, 2).x);

    // The steps are under the two battlefields, and every card is on its own side.
    const auto bottomOf = [&](const haste::TableLayout& table, std::int32_t cardId) {
        return placementOf(table, cardId).y + placementOf(table, cardId).height / 2;
    };
    CHECK(bottomOf(layout, 1) <= layout.localField.y && placementOf(layout, 2).y - placementOf(layout, 2).height / 2 >= layout.localField.y);
    CHECK(bottomOf(layout, 100) <= layout.stepBar.y && layout.stepBar.y + layout.stepBar.height <= placementOf(layout, 4).y);
    CHECK(layout.redZone.height == 0 && layout.stepBar.x + layout.stepBar.width <= layout.chatArea.x);

    // In combat the attacker enters the red zone, the others stay out of it.
    update.game = std::make_unique<protocol::GameInfoT>();
    update.game->phase = protocol::Phase::CombatDamage;
    CHECK(haste::layoutTable(stateOf(update), Width, Height).redZone.height == 0); // nobody attacks
    update.cards[1]->is_attacking = true;
    const haste::TableLayout combat = haste::layoutTable(stateOf(update), Width, Height);
    const auto topOf = [&](std::int32_t cardId) { return placementOf(combat, cardId).y - placementOf(combat, cardId).height / 2; };
    const float zoneBottom = combat.redZone.y + combat.redZone.height;
    CHECK(topOf(2) < zoneBottom && topOf(2) >= combat.localField.y && topOf(7) >= zoneBottom);
    CHECK(bottomOf(combat, 1) <= combat.redZone.y);

    // The settings: a red zone also out of combat, no step bar.
    update.cards[1]->is_attacking = false;
    const haste::TableLayout chosen = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, {}, {true, false});
    CHECK(chosen.redZone.height > 0 && chosen.stepBar.height == 0);
    // Wider columns narrow the battlefields; too far, they stop.
    haste::TableOptions wide;
    wide.leftShare = 0.2F;
    wide.rightShare = 0.9F;
    const haste::TableLayout widened = haste::layoutTable(stateOf(update), Width, Height, {}, 0, {}, {}, wide);
    CHECK(widened.localField.x == Width * 0.2F && widened.chatArea.x >= Width * (1 - haste::MaxRightShare));
}

void opensAPile() {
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
        CHECK(top.openPile && top.openPile->cardCount == 60 && top.openPile->firstRow == 0);
        CHECK(top.cards[top.openPile->firstCard].cardId == 60); // the newest first
        CHECK(bottom.openPile->firstRow == top.openPile->lastFirstRow && bottom.cards.back().cardId == 1);
        for (const haste::CardPlacement& placement : top.cards) {
            const haste::Rect& area = top.openPile->area;
            CHECK(haste::contains(area, placement.x - placement.width / 2, placement.y - placement.height / 2));
            CHECK(haste::contains(area, placement.x + placement.width / 2, placement.y + placement.height / 2));
        }
    }
    CHECK(!haste::layoutTable(gameState, 1600, 900, haste::Pile{2, haste::PileKind::Exile}).openPile); // an empty one

    // The opponent's graveyard shows only its newest card.
    const haste::TableLayout closed = haste::layoutTable(gameState, 1600, 900);
    const haste::PilePlace& theirs = *std::ranges::find(closed.piles, graveyard, &haste::PilePlace::pile);
    CHECK(closed.cards.size() == 1 && closed.cards.back().cardId == 60 && theirs.shownCount == 1 && theirs.cardCount == 60);
    CHECK(haste::contains(theirs.fan, closed.cards.back().x, closed.cards.back().y - closed.cards.back().height / 2));

    // Ours is a list of names, the newest last.
    protocol::UpdateT ours;
    ours.is_snapshot = true;
    for (std::int32_t id = 1; id <= 60; ++id) {
        ours.cards.push_back(makeCard(id, 0, protocol::Zone::Graveyard));
        ours.cards.back()->zone_seat = 1;
    }
    const haste::TableLayout listed = haste::layoutTable(stateOf(ours), 1600, 900);
    const haste::PilePlace& list = *std::ranges::find(listed.piles, haste::Pile{1}, &haste::PilePlace::pile);
    CHECK(listed.cards.size() > 3 && listed.cards.size() < 60 && listed.cards.back().cardId == 60 && list.shownCount == listed.cards.size());
    for (const haste::CardPlacement& placement : listed.cards) {
        const float top = placement.y - placement.height / 2;
        CHECK(haste::contains(list.fan, placement.x, top));
        CHECK(placement.visibleHeight > 0 && top + placement.visibleHeight <= list.fan.y + list.fan.height + 0.1F); // cut at its bottom
    }

    // Every graveyard has cards of the same size, also when the column is wide: then they go in columns.
    for (std::int32_t id = 61; id <= 62; ++id) {
        ours.cards.push_back(makeCard(id, 0, protocol::Zone::Graveyard));
        ours.cards.back()->zone_seat = 2;
    }
    haste::TableOptions wide;
    wide.leftShare = haste::MaxLeftShare;
    const haste::TableLayout both = haste::layoutTable(stateOf(ours), 1600, 900, {}, 0, {}, {}, wide);
    CHECK(std::ranges::all_of(both.cards, [&](const haste::CardPlacement& placement) { return placement.width == both.cards[0].width; }));
    CHECK(std::ranges::adjacent_find(both.cards, std::ranges::not_equal_to{}, &haste::CardPlacement::x) != both.cards.end());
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

void answersThePrompt() {
    const haste::GameState gameState = stateOf(tableWithAction({}));
    haste::Interaction interaction;
    CHECK(interaction.text(gameState) == "Cast spells");
    interaction.pressDefault(gameState);
    const auto command = interaction.takeCommand();
    CHECK(command && command->card_id == 0 && command->action_id == 0);
    CHECK(interaction.isWaitingFor(0) && !interaction.isWaitingFor(7));

    interaction.pressDefault(gameState); // a double click: the first OK has no answer yet
    CHECK(!interaction.takeCommand());
    interaction.onTableChanged(gameState);
    CHECK(!interaction.isWaiting());
    interaction.pressDefault(gameState);
    CHECK(interaction.takeCommand());
    interaction.advance(haste::Interaction::AnswerTimeoutSeconds); // no answer ever came
    interaction.pressDefault(gameState);
    CHECK(interaction.takeCommand());
}

void choosesWhatAClickIsFor() {
    protocol::ActionT action;
    action.id = 4;
    const haste::GameState gameState = stateOf(tableWithAction(action));
    haste::Interaction interaction;
    interaction.clickCard(gameState, 20, haste::Interaction::Click::List);
    CHECK(!interaction.takeCommand() && interaction.buttons(gameState).size() == 2); // the action and Cancel
    interaction.cancel();

    protocol::UpdateT update = tableWithAction(action);
    auto mana = std::make_unique<protocol::ActionT>();
    mana->id = 1;
    mana->is_mana = true;
    update.cards.back()->actions.push_back(std::move(mana));
    update.game->prompt->options.back()->name = "Yes";
    interaction.clickCard(stateOf(update), 20, haste::Interaction::Click::Mana);
    CHECK(interaction.takeCommand()->action_id == 1);
    interaction.onTableChanged(stateOf(update));
    interaction.pressNamed(stateOf(update), "No");
    CHECK(!interaction.takeCommand());
    interaction.pressNamed(stateOf(update), "Yes");
    CHECK(interaction.takeCommand()->card_id == 0);
}

void choosesTargets() {
    protocol::ActionT cast;
    cast.target_sets.push_back(targetSet(1, 1, {7, 9}));
    cast.target_sets.push_back(targetSet(0, 2, {0, 7, 9})); // player 0 is a target too
    const haste::GameState gameState = stateOf(tableWithAction(cast));
    haste::Interaction interaction;

    interaction.clickCard(gameState, 20);
    CHECK(!interaction.takeCommand());
    CHECK(interaction.isLegalTarget(7) && !interaction.isLegalTarget(20));
    interaction.clickCard(gameState, 20); // not a target: nothing happens
    interaction.clickCard(gameState, 7); // the first set is full, on to the second
    interaction.clickPlayer(0);
    CHECK(interaction.timesChosen(0) == 1);
    interaction.clickPlayer(0); // changed their mind
    CHECK(interaction.timesChosen(0) == 0);
    interaction.clickPlayer(0);
    interaction.pressDefault(gameState); // Done
    const auto command = interaction.takeCommand();
    CHECK(command && command->card_id == 20 && command->targets.size() == 2);
    CHECK(command->targets[0]->target_ids == std::vector<std::int32_t>{7});
    CHECK(command->targets[1]->target_set == 1 && command->targets[1]->target_ids == std::vector<std::int32_t>{0});

    interaction.onTableChanged(gameState);
    interaction.clickCard(gameState, 20);
    interaction.clickCard(gameState, 7);
    interaction.onTableChanged(gameState); // the table moved under the player: start again
    CHECK(!interaction.isLegalTarget(9) && interaction.timesChosen(7) == 0 && !interaction.takeCommand());
}

void dividesDamage() {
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
    CHECK(interaction.buttons(gameState).size() == 1); // only Cancel: one is still to assign
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 7); // nothing is left
    CHECK(interaction.timesChosen(7) == 2 && interaction.timesChosen(8) == 0);
    interaction.pressDefault(gameState);
    CHECK((interaction.takeCommand()->targets.at(0)->target_ids == std::vector<std::int32_t>{7, 9, 7}));
}

void dividesCombatDamage() {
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
    CHECK((interaction.damageOn(7) == Damage{3, true, false}) && (interaction.damageOn(9) == Damage{0, false, false}));
    interaction.changeDamage(9, 1); // all of it is assigned already
    interaction.changeDamage(9, -1);
    CHECK(interaction.damageOn(9)->amount == 0);
    for (int click = 0; click < 5; ++click) {
        interaction.changeDamage(7, -1); // down to its minimum
    }
    CHECK((interaction.damageOn(7) == Damage{1, false, true}));
    CHECK(interaction.buttons(gameState).empty()); // not all of it is assigned
    interaction.changeDamage(0, 1);
    interaction.onTableChanged(gameState); // a clock or another card: the same question
    interaction.changeDamage(9, 1);
    CHECK((interaction.damageOn(0) == Damage{1, true, false}) && interaction.damageOn(9)->amount == 1);
    interaction.pressDefault(gameState);
    const auto command = interaction.takeCommand();
    CHECK(command && command->targets.size() == 1);
    std::vector<std::int32_t> targetIds = command->targets[0]->target_ids;
    std::ranges::sort(targetIds);
    CHECK((targetIds == std::vector<std::int32_t>{0, 7, 9}));

    interaction.onTableChanged(stateOf(tableOf(0))); // the next attacker starts from its own proposal
    CHECK(interaction.damageOn(7)->amount == 3);
    interaction.onTableChanged(stateOf(tableWithAction({})));
    CHECK(!interaction.damageOn(7));

    const haste::Rect area = haste::layoutDamage(haste::CardPlacement{7, 100, 100, 60, 80, true});
    CHECK(haste::damageArrowAt(area, 75, 100) == -1 && haste::damageArrowAt(area, 125, 100) == 1);
    CHECK(haste::damageArrowAt(area, 100, 100) == 0 && haste::damageArrowAt(area, 75, 130) == 0);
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
    CHECK(cardIds.size() == (cardIds.contains(20) ? 1 : 0)); // what only gives mana is never there
    return cardIds.contains(20);
}

void knowsWhatCanBePaid() {
    const std::vector<const char*> forest = {"{T}: Add {G}."};
    const std::vector<const char*> mountain = {"{T}: Add {R}."};
    const std::vector<const char*> both = {"{T}: Add {R}.", "{T}: Add {G}."};
    const std::vector<const char*> filter = {"{1}, {T}: Add {R}.", "{1}, {T}: Add {G}."};

    CHECK(!isPlayable("1G", {}) && !isPlayable("1G", {forest}) && isPlayable("1G", {forest, mountain}));
    CHECK(!isPlayable("1G", {mountain, mountain}) && isPlayable("1G", {forest}, 1));
    CHECK(isPlayable("RG", {both, forest}) && !isPlayable("RR", {both, forest})); // a land with two colors is one mana
    CHECK(isPlayable("3", {{"{T}: Add {CC}."}, forest}) && !isPlayable("C", {forest}));
    CHECK(isPlayable("R", {forest, filter}) && !isPlayable("1R", {forest, filter}) && !isPlayable("R", {filter}));
    CHECK(isPlayable("#rg-", {forest}) && !isPlayable("#wu-", {forest}) && isPlayable("#gp-", {}));
    CHECK(isPlayable("XR", {mountain}) && !isPlayable("a", {forest}) && isPlayable("B", {{"{T}: Add one mana of any color."}}));
    CHECK(isPlayable("", {}) && isPlayable("?", {})); // when not sure, it is
    CHECK(!isPlayable("", {}, 0, "Clear \"always yield\" choice."));
}

void choosesModes() {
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
    CHECK(command && command->modes == std::vector<std::uint8_t>{1});
    CHECK(command->targets.size() == 1 && command->targets[0]->target_set == 1); // the other mode asks nothing
}

// Choose three, the first up to three times with a target each, the second once, for two.
void choosesTheSameModeTwice() {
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
    CHECK(interaction.buttons(gameState)[0].text == "[x2] Bounce");
    interaction.press(gameState, 1); // it weighs two, and there is room for one
    CHECK(interaction.buttons(gameState)[1].text == "Draw");
    interaction.press(gameState, 0);
    interaction.press(gameState, 0); // once more than allowed: from zero
    CHECK(interaction.buttons(gameState)[0].text == "Bounce");
    interaction.press(gameState, 0);
    interaction.press(gameState, 0);
    interaction.pressDefault(gameState);
    interaction.clickCard(gameState, 8); // what is asked whatever the modes comes first
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 9);
    const auto command = interaction.takeCommand();
    CHECK(command && (command->modes == std::vector<std::uint8_t>{0, 0}) && command->targets.size() == 3);
    CHECK(command->targets[0]->target_set == 1 && command->targets[1]->target_set == 0 && command->targets[2]->target_set == 0);
    CHECK(command->targets[1]->target_ids.front() == 7 && command->targets[2]->target_ids.front() == 9);
}

void putsCardsInOrder() {
    protocol::UpdateT update = tableWithAction({});
    update.game->prompt->options.back()->ordered_ids = {7, 8, 9};
    const haste::GameState gameState = stateOf(update);
    haste::Interaction interaction;
    interaction.onTableChanged(gameState);
    CHECK(interaction.orderOf(7) == 1 && interaction.orderOf(9) == 3 && interaction.orderOf(20) == 0);
    interaction.clickCard(gameState, 9);
    interaction.clickCard(gameState, 8);
    interaction.onTableChanged(gameState); // a clock or another card: the same question
    CHECK(interaction.orderOf(9) == 1 && interaction.orderOf(8) == 2 && interaction.orderOf(7) == 3);
    interaction.clickCard(gameState, 7);
    interaction.clickCard(gameState, 8); // all clicked: this one starts again
    CHECK(interaction.orderOf(8) == 1 && interaction.orderOf(9) == 2);
    interaction.pressDefault(gameState);
    CHECK((interaction.takeCommand()->targets.at(0)->target_ids == std::vector<std::int32_t>{8, 9, 7}));
}

void choosesFromAList() {
    protocol::ActionT option;
    option.name = "Creature type";
    option.choices.assign(30, "Elf");
    const haste::GameState withList = stateWithOption(option);
    haste::Interaction interaction;
    interaction.onTableChanged(withList);
    CHECK(interaction.listedChoice() != nullptr && interaction.buttons(withList).size() == 1); // only Cancel
    interaction.cancel();
    CHECK(interaction.listedChoice() == nullptr && interaction.buttons(withList).size() == 2); // OK and Choose
    interaction.press(withList, 1);
    interaction.choose(29);
    const auto command = interaction.takeCommand();
    CHECK(command && command->action_id == 1 && command->choice == 29);

    option.choices.clear();
    option.number = std::make_unique<protocol::NumberRangeT>();
    interaction.onTableChanged(stateWithOption(option));
    CHECK(interaction.listedChoice()->number);
    interaction.choose(100);
    CHECK(interaction.takeCommand()->choice == 100);
    interaction.choose(5); // nothing is asked any more
    CHECK(!interaction.takeCommand());

    protocol::UpdateT update = tableWithAction({});
    update.cards.back()->subtypes = {"Goblin", "Wizard"};
    const haste::ChoiceList choiceList({"Angel", "Lim-D\xC3\xBBl", "Wizard", "Hobgoblin", "Goblin"}, stateOf(update));
    CHECK((choiceList.find("", 3) == std::vector<std::size_t>{2, 4, 0}));
    CHECK((choiceList.find("goblin", 9) == std::vector<std::size_t>{4, 3}));
    CHECK((choiceList.find("DUL", 9) == std::vector<std::size_t>{1}) && choiceList.find("elf", 9).empty());
}

void confirmsItsOwnTarget() {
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
    CHECK(!interaction.takeCommand() && interaction.text(gameState) == "Do you want to target your own Island?");
    interaction.press(gameState, 0);
    CHECK(interaction.takeCommand()->targets.at(0)->target_ids.front() == 20);
    interaction.onTableChanged(gameState);
    interaction.clickCard(gameState, 20);
    interaction.clickCard(gameState, 7); // the opponent's: no question
    CHECK(interaction.takeCommand());
}

void leavesToMtgoWhatItCannotDo() {
    protocol::UpdateT update = tableWithAction({});
    update.game->prompt->options.push_back(std::make_unique<protocol::ActionT>());
    update.game->prompt->options.back()->must_use_mtgo = true;
    const haste::GameState gameState = stateOf(update);
    haste::Interaction interaction;
    interaction.pressDefault(gameState); // OK alone would confirm what the player cannot see here
    CHECK(interaction.buttons(gameState).empty() && !interaction.takeCommand());
}

void findsWhatIsUnderTheMouse() {
    haste::TableLayout layout;
    layout.cards = {{1, 100, 100, 60, 80, false}, {2, 120, 100, 60, 80, true}};
    CHECK(haste::cardAt(layout, 75, 100) == 1);
    CHECK(haste::cardAt(layout, 110, 100) == 2); // the one on top
    CHECK(haste::cardAt(layout, 120, 135) == 1); // above a tapped card, which is lower than it is wide
    CHECK(haste::cardAt(layout, 300, 300) == 0);
    layout.openPile = {{}, {0, 0, 200, 200}, 1, 1};
    CHECK(haste::cardAt(layout, 75, 100) == 0 && haste::cardAt(layout, 110, 100) == 2); // the open pile hides the table

    const haste::Rect area = {1300, 500, 300, 350};
    for (const std::size_t count : {1, 3, 25}) {
        const std::vector<haste::Rect> buttons = haste::layoutButtons(area, count);
        CHECK(buttons.size() == count);
        for (const haste::Rect& button : buttons) {
            CHECK(haste::contains(area, button.x, button.y));
            CHECK(haste::contains(area, button.x + button.width - 1, button.y + button.height - 1));
            CHECK(std::ranges::count_if(buttons, [&](const haste::Rect& other) { return haste::contains(other, button.x, button.y); }) == 1);
        }
    }
}

void keepsThePreviewInTheWindow() {
    const haste::Rect inNarrowWindow = haste::layoutPreview({1, 450, 800, 100, 140}, 0.73F, 900, 1600);
    CHECK(!haste::contains(inNarrowWindow, 450, 800));
    for (const float ratio : {0.73F, 1.4F}) {
        for (const haste::CardPlacement& placement : {haste::CardPlacement{1, 50, 20, 100, 140}, {1, 1550, 880, 100, 140, true}}) {
            const haste::Rect preview = haste::layoutPreview(placement, ratio, 1600, 900);
            CHECK(preview.x >= 0 && preview.x + preview.width <= 1600 && preview.y >= 0 && preview.y + preview.height <= 900);
            CHECK(!haste::contains(preview, placement.x, placement.y));
        }
    }
    // Over a card of the hand, it stays above it.
    const haste::Rect above = haste::layoutPreview({1, 30, 800, 100, 140}, 0.73F, 1600, 900, 0.85F, true);
    CHECK(above.x >= 0 && above.y >= 0 && above.y + above.height <= 800 - 70 && above.height > 0);
}

// Read back by tests/agent.
void writesCommand(const char* path) {
    protocol::CommandT command;
    command.sequence = 5;
    command.card_id = 20;
    command.targets.push_back(std::make_unique<protocol::TargetChoiceT>());
    command.targets.back()->target_ids = {7, 7, 9};
    const Bytes frame = haste::toFrame(command);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(frame.size()));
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
    CHECK((haste::splitText("{2G}: Draw\n1") == std::vector<haste::TextPiece>{{"2", '2'}, {"G", 'G'}, {": "}, {"Draw"}, {"\n"}, {"1"}}));
    CHECK((haste::splitText("{#rg-} {x") == std::vector<haste::TextPiece>{{"#rg-", 0x2372672D}, {" "}, {"{x"}})); // a lone { is text
    using Kind = haste::LogPiece::Kind;
    CHECK((haste::splitLog("@PAlice casts @[Shock@:1234,56:@] targeting @PBob. @i(x)@i")
           == std::vector<haste::LogPiece>{{"Alice", Kind::Player}, {" casts "}, {"Shock", Kind::Card}, {" targeting "}, {"Bob.", Kind::Player}, {" (x)"}}));
    CHECK((haste::splitLog("me@home @[broken") == std::vector<haste::LogPiece>{{"me@home @[broken"}}));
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

void ordersTheHand() {
    protocol::UpdateT update;
    update.is_snapshot = true;
    for (std::int32_t id = 10; id <= 12; ++id) {
        update.cards.push_back(makeCard(id, 0, protocol::Zone::Hand));
        update.cards.back()->zone_seat = 1;
    }
    const haste::TableLayout layout = haste::layoutTable(stateOf(update), 1600, 900, {}, 0, {12, 10});
    CHECK(placementOf(layout, 12).x < placementOf(layout, 10).x);
    CHECK(placementOf(layout, 10).x < placementOf(layout, 11).x); // just drawn: last
}

// An aura on a land of the opponent's first row stays on the battlefield, under the title bar.
void keepsAurasInTheRow() {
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
        CHECK(placement.y - placement.height / 2 >= layout.opponentField.y);
        CHECK(placement.y + placement.height / 2 <= layout.localField.y);
    }
    CHECK(placementOf(layout, 2).y < placementOf(layout, 1).y && placementOf(layout, 3).y < placementOf(layout, 1).y);
}

void groupsLands() {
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
    CHECK(std::abs(x(1) - x(3)) < width / 2 && std::abs(x(2) - x(4)) < width / 2); // each with its own
    CHECK(std::abs(x(1) - x(2)) > width && std::abs(x(3) - x(4)) > width);
}

void groupsCreatures() {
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
    CHECK(distance(2) < width / 2);
    CHECK(distance(3) > width / 2 && distance(4) > width / 2 && distance(5) > width / 2);
}

void changesTheDeck() {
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
    CHECK(sideboard.isOpen() && !sideboard.hasChanged() && sideboard.problem().empty() && sideboard.secondsLeft() == 90);

    sideboard.toSideboard(1);
    CHECK(sideboard.mainCount() == 3 && sideboard.sideboardCount() == 3 && !sideboard.problem().empty());
    sideboard.toMain(0, 5); // no more than there are
    CHECK(sideboard.mainCount() == 5 && sideboard.sideboardCount() == 1 && sideboard.problem().empty());

    message.seconds_left = 60;
    apply(); // the same deck again: what was moved stays
    CHECK(sideboard.mainCount() == 5 && sideboard.hasChanged() && sideboard.secondsLeft() == 60);

    CHECK((sideboard.submit().main_deck_ids == std::vector<std::int32_t>{20, 20, 30, 30, 30}));
    sideboard.toMain(1);
    CHECK(sideboard.isSubmitted() && sideboard.mainCount() == 5);
    sideboard.onRefused("No");
    sideboard.undoChanges();
    CHECK(!sideboard.isSubmitted() && !sideboard.hasChanged());

    message.cards.clear();
    apply();
    CHECK(!sideboard.isOpen());
}

void linesUpTheBlockers() {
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
    CHECK(std::abs(x(20) - x(11)) < 1);
    CHECK(std::abs((x(21) + x(22)) / 2 - x(10)) < 1 && std::abs(x(21) - x(22)) >= width); // side by side
}

} // namespace

int main(int argumentCount, char** arguments) {
    if (argumentCount == 3 && std::string_view(arguments[1]) == "--recording") {
        playsRecording(arguments[2]);
    } else if (argumentCount == 3 && std::string_view(arguments[1]) == "--write-command") {
        writesCommand(arguments[2]);
    } else if (argumentCount == 2) {
        readsFramesWrittenByCSharp(arguments[1]);
    } else {
        readsFramesSplitAnywhere();
        updateReplacesTheWholeCard();
        refusesUpdateAfterGap();
        rejectsCorruptFrames();
        laysOutTheTable();
        answersThePrompt();
        choosesWhatAClickIsFor();
        choosesTargets();
        dividesDamage();
        dividesCombatDamage();
        knowsWhatCanBePaid();
        opensAPile();
        choosesModes();
        choosesTheSameModeTwice();
        putsCardsInOrder();
        choosesFromAList();
        confirmsItsOwnTarget();
        leavesToMtgoWhatItCannotDo();
        findsWhatIsUnderTheMouse();
        keepsThePreviewInTheWindow();
        replaysAtThePaceOfTheGame();
        cleansThePromptText();
        changesTheDeck();
        ordersTheHand();
        groupsLands();
        keepsAurasInTheRow();
        groupsCreatures();
        linesUpTheBlockers();
    }
    std::puts("OK");
    return 0;
}
