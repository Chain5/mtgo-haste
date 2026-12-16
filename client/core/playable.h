#pragma once

#include <cstdint>
#include <unordered_set>

#include "core/game_state.h"

namespace haste {

// The cards the player can really use now. MTGO knows when a card can be played, but it offers it also without the mana.
// Cards that only give mana, or only change a setting of MTGO, are not among them.
std::unordered_set<std::int32_t> playableCardIds(const GameState& gameState);

} // namespace haste
