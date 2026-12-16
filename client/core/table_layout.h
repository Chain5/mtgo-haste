#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/game_state.h"

namespace haste {

struct Rect {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
};

// Where a card goes. x and y are its center, so a tapped card turns around it. Later placements are drawn on top.
struct CardPlacement {
    std::int32_t cardId = 0;
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
    bool isTapped = false;
};

// A player's graveyard or exile.
struct Pile {
    std::uint8_t seat = 0;
    bool isExile = false;

    bool operator==(const Pile&) const = default;
};

struct PilePlace {
    Pile pile;
    Rect area;
    std::size_t cardCount = 0;
};

// One pile spread over the table, the newest card first. Its cards are the last ones of the layout.
struct OpenPile {
    Pile pile;
    Rect area;
    std::size_t cardCount = 0;
    std::size_t firstCard = 0; // in TableLayout.cards
    int firstRow = 0; // how far it is scrolled
    int lastFirstRow = 0;
};

// The table, from top to bottom: the opponent's battlefield, ours, our hand. On the left the players with their
// graveyard and exile, on the right the stack and the prompt.
struct TableLayout {
    Rect opponentPanel;
    Rect localPanel;
    Rect stackArea;
    Rect promptArea;
    std::vector<CardPlacement> cards;
    std::vector<PilePlace> piles;
    std::optional<OpenPile> openPile;
};

// The card under this point: the one on top. 0 when there is none.
std::int32_t cardAt(const TableLayout& tableLayout, float x, float y);

// The buttons at the bottom of an area, in reading order. Too many for one column: they share the width.
std::vector<Rect> layoutButtons(const Rect& area, std::size_t count);

bool contains(const Rect& rect, float x, float y);

// Where the big picture of a card goes: beside the card, on the side where it fits. The ratio is width / height.
// Where the damage of a target is written, "< 3 >": on a card, always upright, or in a player's panel.
Rect layoutDamage(const CardPlacement& placement);
Rect layoutDamage(const Rect& playerPanel);
// -1 on the left arrow, 1 on the right one, 0 elsewhere.
int damageArrowAt(const Rect& damageArea, float x, float y);

Rect layoutPreview(const CardPlacement& placement, float ratio, float width, float height);

// The pile to show open, if any, and the row it is scrolled to; an empty one stays closed.
TableLayout layoutTable(const GameState& gameState, float width, float height, std::optional<Pile> openPile = {}, int firstRow = 0);

} // namespace haste
