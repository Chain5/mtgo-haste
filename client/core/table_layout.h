#pragma once

#include <array>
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

// The cards of a player that are not on the table: an icon under the player opens each of them.
enum class PileKind { Graveyard, Exile, Revealed, Command, Sideboard };

struct Pile {
    std::uint8_t seat = 0;
    PileKind kind = PileKind::Graveyard;

    bool operator==(const Pile&) const = default;
};

struct PilePlace {
    Pile pile;
    Rect icon; // empty for the sideboard, which is in the menu
    Rect fan; // where its cards are, one under the name of the other; only for a graveyard or an exile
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

// A player, from top to bottom: the clock with the library and the hand, the avatar, the icons of the piles.
struct PanelLayout {
    Rect counts;
    Rect avatar;
    std::array<Rect, 4> icons; // in the order of PileKind
};

// The table, from top to bottom: the opponent's battlefield, the steps of the turn, our battlefield, our hand. On the left
// the players with their graveyard and exile, on the right the stack while there is one, the log with the chat, the prompt.
struct TableLayout {
    Rect opponentPanel;
    Rect localPanel;
    Rect opponentField;
    Rect stepBar;
    Rect localField;
    Rect redZone; // in combat, around the steps: who attacks or blocks enters it. Empty otherwise
    Rect stackArea;
    Rect chatArea;
    Rect promptArea;
    Rect handArea;
    std::vector<CardPlacement> cards;
    std::vector<PilePlace> piles;
    std::optional<OpenPile> openPile;
};

PanelLayout layoutPanel(const Rect& panel);

// One for each step, from the untap to the cleanup: the order of protocol::Phase, without the first.
std::array<Rect, 12> layoutSteps(const Rect& stepBar);

// The card under this point: the one on top. 0 when there is none.
std::int32_t cardAt(const TableLayout& tableLayout, float x, float y);

// The buttons at the bottom of an area, in reading order. Too many for one column: they share the width.
std::vector<Rect> layoutButtons(const Rect& area, std::size_t count);

bool contains(const Rect& rect, float x, float y);

// Where the damage of a target is written, "< 3 >": on a card, always upright, or in a player's panel.
Rect layoutDamage(const CardPlacement& placement);
Rect layoutDamage(const Rect& playerPanel);
// -1 on the left arrow, 1 on the right one, 0 elsewhere.
int damageArrowAt(const Rect& damageArea, float x, float y);

// Where the big picture of a card goes: beside the card, on the side where it fits. The ratio is width / height, and the
// share is of the window's height.
Rect layoutPreview(const CardPlacement& placement, float ratio, float width, float height, float longSideShare = 0.45F);

// The pile to show open, if any, and the row it is scrolled to; an empty one stays closed.
// The hand follows handOrder (card ids); the cards that are not in it go last
TableLayout layoutTable(const GameState& gameState, float width, float height, std::optional<Pile> openPile = {}, int firstRow = 0,
                        const std::vector<std::int32_t>& handOrder = {});

} // namespace haste
