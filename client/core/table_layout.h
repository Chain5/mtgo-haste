#pragma once

#include <cstdint>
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

// The table, from top to bottom: the opponent's battlefield, ours, our hand. On the left the players with their
// graveyard and exile, on the right the stack and the prompt.
struct TableLayout {
    Rect opponentPanel;
    Rect localPanel;
    Rect stackArea;
    Rect promptArea;
    std::vector<CardPlacement> cards;
};

TableLayout layoutTable(const GameState& gameState, float width, float height);

} // namespace haste
