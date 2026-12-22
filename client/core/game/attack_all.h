#pragma once

#include <cstdint>
#include <optional>

#include "core/game/game_state.h"

namespace haste {

struct Attack {
    std::int32_t cardId = 0;
    std::uint32_t actionId = 0;

    bool operator==(const Attack&) const = default;
};

// For "All Attack": a creature on the battlefield that is not attacking yet, with its action that attacks a player, or a
// planeswalker when no player can be attacked. Attacks that ask for a confirmation (a cost) or that only MTGO can do are
// skipped: those are for the player to decide.
std::optional<Attack> nextAttacker(const GameState& gameState);

// True while MTGO still offers an attack action for this card, so a sent attack has not been applied yet.
bool canStillAttack(const Haste::Protocol::CardT& card);

// For "Cancel Attacks": an attacking creature with its action that takes it out of the attack.
std::optional<Attack> nextWithdrawal(const GameState& gameState);

// True while MTGO still offers to take this card out of the attack, so a sent withdrawal has not been applied yet.
bool canStillWithdraw(const Haste::Protocol::CardT& card);

} // namespace haste
