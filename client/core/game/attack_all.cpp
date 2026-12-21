#include "core/game/attack_all.h"

#include <algorithm>

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

bool isAttackAction(const protocol::ActionT& action) {
    return action.name.starts_with("Attack ");
}

} // namespace

std::optional<Attack> nextAttacker(const GameState& gameState) {
    std::optional<Attack> planeswalkerAttack;
    for (const auto& [cardId, card] : gameState.cardsById()) {
        if (card.zone != protocol::Zone::Battlefield || card.is_attacking) {
            continue;
        }
        for (const auto& action : card.actions) {
            if (!isAttackAction(*action) || !action->confirm_text.empty() || action->must_use_mtgo) {
                continue;
            }
            const bool isAtPlayer = std::ranges::any_of(gameState.playersBySeat(), [&](const auto& entry) {
                return action->name == "Attack " + entry.second.name;
            });
            if (isAtPlayer) {
                return Attack{cardId, action->id};
            }
            if (!planeswalkerAttack) {
                planeswalkerAttack = Attack{cardId, action->id};
            }
        }
    }
    return planeswalkerAttack;
}

bool canStillAttack(const protocol::CardT& card) {
    return std::ranges::any_of(card.actions, [](const auto& action) { return isAttackAction(*action); });
}

} // namespace haste
