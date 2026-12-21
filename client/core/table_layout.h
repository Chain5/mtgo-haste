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
    float visibleHeight = 0; // from its top, when the rest is cut away; 0 when all of it shows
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
    Rect fan; // where its cards are: ours one under the name of the other, the opponent's only the newest. Only a graveyard
    std::size_t cardCount = 0;
    std::size_t shownCount = 0; // of them in the fan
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
    Rect avatar; // a square picture with the name under it
    Rect picture;
    std::array<Rect, 4> icons; // in the order of PileKind
};

// The table as MTGO has it, from top to bottom: the opponent's battlefield, ours, the steps of the turn, our hand. On the
// left the opponent with their graveyard, the prompt, us with our graveyard; on the right the log with the chat. The stack,
// while there is one, is on the left of the battlefields.
struct TableLayout {
    Rect titleBar; // the match, and the buttons of the window
    Rect toolbar; // under the left column
    Rect opponentPanel;
    Rect localPanel;
    Rect opponentField;
    Rect localField;
    Rect turnArea; // "Turn 4: name", on the left of the steps
    Rect stepBar;
    Rect stepLock; // at the right of the steps: locked, a click on them does nothing
    Rect redZone; // in combat, between the battlefields: who attacks or blocks enters it. Empty otherwise
    Rect stackArea; // a window, where the player has put it; empty without a stack
    std::size_t firstStackCard = 0; // in cards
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
// Above the card instead, for one in the hand: beside it, it would hide the next ones.
Rect layoutPreview(const CardPlacement& placement, float ratio, float width, float height, float longSideShare = 0.45F,
                   bool isAbove = false);

// How far the edges of the left column and of the chat can be dragged, in shares of the window's width.
inline constexpr float MinLeftShare = 0.08F;
inline constexpr float MaxLeftShare = 0.25F;
inline constexpr float MinRightShare = 0.1F;
inline constexpr float MaxRightShare = 0.32F;

// What the player chose in the settings menu, as in MTGO's "Display settings".
struct TableOptions {
    bool isRedZoneAlwaysOpen = false;
    bool hasStepBar = true;
    // Of the window's width: the left column and the chat, as the player has dragged their edges.
    float leftShare = 0.12F;
    float rightShare = 0.16F;
};

// The zones shown in the "The Stack" window: the stack and the triggers waiting to go on it.
bool isInStackWindow(Haste::Protocol::Zone zone);

// The pile to show open, if any, and the row it is scrolled to; an empty one stays closed.
// The hand follows handOrder (card ids); the cards that are not in it go last
// The stack window goes where the player has put it, when they have, kept inside the table.
TableLayout layoutTable(const GameState& gameState, float width, float height, std::optional<Pile> openPile = {}, int firstRow = 0,
                        const std::vector<std::int32_t>& handOrder = {}, std::optional<Rect> stackWindow = {},
                        const TableOptions& options = {});

} // namespace haste
