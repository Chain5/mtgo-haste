#pragma once

#include <cstdint>
#include <unordered_set>

#include "core/game/game_state.h"

namespace haste {

// The cards the player can actually use now. MTGO knows when a card can be played, but offers it even when the player
// lacks the mana. Cards whose only actions produce mana or change an MTGO setting are excluded.
std::unordered_set<std::int32_t> playableCardIds(const GameState& gameState);

} // namespace haste
