#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/game/game_state.h"

namespace haste {

struct Rect {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
};

// Where a card is drawn. x and y are its center, so a tapped card rotates around it. Later placements are drawn on top.
struct CardPlacement {
    std::int32_t cardId = 0;
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
    bool isTapped = false;
    float visibleHeight = 0; // measured from its top, when the rest is clipped; 0 when the whole card shows
};

// Groups of a player's cards that are not on the battlefield. Each has an icon under the player's panel that opens it.
enum class PileKind { Graveyard, Exile, Revealed, Command, Sideboard };

struct Pile {
    std::uint8_t seat = 0;
    PileKind kind = PileKind::Graveyard;

    bool operator==(const Pile&) const = default;
};

struct PilePlace {
    Pile pile;
    Rect icon; // empty for the sideboard, which is in the menu
    // Where its cards are shown, for graveyards only: ours stacked so that each card's name shows, the opponent's only
    // the newest card.
    Rect fan;
    std::size_t cardCount = 0;
    std::size_t shownCount = 0; // how many of them are in the fan
};

// One pile spread out over the table, newest card first. Its cards come last in TableLayout::cards.
struct OpenPile {
    Pile pile;
    Rect area;
    std::size_t cardCount = 0;
    std::size_t firstCard = 0; // index into TableLayout::cards
    int firstRow = 0; // the first visible row: the scroll position
    int lastFirstRow = 0;
};

// A player's panel, from top to bottom: the clock with the library and hand counts, the avatar, the pile icons.
struct PanelLayout {
    Rect counts;
    Rect avatar; // a square picture with the name under it
    Rect picture;
    std::array<Rect, 4> icons; // in the order of PileKind
};

// The table as MTGO lays it out. From top to bottom: the opponent's battlefield, ours, the turn steps, our hand. On the
// left: the opponent with their graveyard, the prompt, then us with our graveyard. On the right: the log and the chat.
// While the stack is not empty, it is shown on the left side of the battlefields.
struct TableLayout {
    Rect titleBar; // the match name and the window buttons
    Rect toolbar; // at the bottom of the left column
    Rect opponentPanel;
    Rect localPanel;
    Rect opponentField;
    Rect localField;
    Rect turnArea; // "Turn 4: name", left of the step bar
    Rect stepBar;
    Rect stepLock; // right of the step bar: when locked, clicking the steps does nothing
    Rect redZone; // between the battlefields during combat; attackers and blockers move into it. Empty otherwise
    Rect stackArea; // a movable window, where the player placed it; empty when the stack is empty
    std::size_t firstStackCard = 0; // index into cards
    Rect chatArea;
    Rect promptArea;
    Rect handArea;
    std::vector<CardPlacement> cards;
    std::vector<PilePlace> piles;
    std::optional<OpenPile> openPile;
};

PanelLayout layoutPanel(const Rect& panel);

// One per step, from untap to cleanup: the order of protocol::Phase, minus its first value.
std::array<Rect, 12> layoutSteps(const Rect& stepBar);

// The topmost card at this point, or 0 if there is none.
std::int32_t cardAt(const TableLayout& tableLayout, float x, float y);

// Button rectangles at the bottom of an area, in reading order. When they do not fit in one column, they are split into
// columns that share the width.
std::vector<Rect> layoutButtons(const Rect& area, std::size_t count);

bool contains(const Rect& rect, float x, float y);

// Where a target's damage is shown as "< 3 >": on a card (always upright), or in a player's panel.
Rect layoutDamage(const CardPlacement& placement);
Rect layoutDamage(const Rect& playerPanel);
// -1 on the left arrow, 1 on the right one, 0 elsewhere.
int damageArrowAt(const Rect& damageArea, float x, float y);

// Where a card's large preview goes: beside the card, on whichever side has room. ratio is width / height, and
// longSideShare is a fraction of the window height.
// isAbove puts it above the card instead, for cards in the hand: beside the card, it would hide the next cards.
Rect layoutPreview(const CardPlacement& placement, float ratio, float width, float height, float longSideShare = 0.45F,
                   bool isAbove = false);

// Drag limits for the edges of the left column and of the chat, as fractions of the window width.
inline constexpr float MinLeftShare = 0.08F;
inline constexpr float MaxLeftShare = 0.25F;
inline constexpr float MinRightShare = 0.1F;
inline constexpr float MaxRightShare = 0.32F;

// The player's choices in the settings menu, like MTGO's "Display settings".
struct TableOptions {
    bool isRedZoneAlwaysOpen = false;
    bool hasStepBar = true;
    // Widths of the left column and of the chat, as fractions of the window width, as the player dragged their edges.
    float leftShare = 0.12F;
    float rightShare = 0.16F;
};

// Whether a zone is shown in the "The Stack" window: the stack and the triggers waiting to go on it.
bool isInStackWindow(Haste::Protocol::Zone zone);

// openPile is the pile to show open, if any, and firstRow its scroll position; an empty pile stays closed.
// The hand follows handOrder (card IDs); cards not in it go last.
// stackWindow is where the player moved the stack window, if they did; it is kept inside the table.
TableLayout layoutTable(const GameState& gameState, float width, float height, std::optional<Pile> openPile = {}, int firstRow = 0,
                        const std::vector<std::int32_t>& handOrder = {}, std::optional<Rect> stackWindow = {},
                        const TableOptions& options = {});

} // namespace haste
