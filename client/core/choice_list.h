#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/game_state.h"

namespace haste {

// Choices too many to show at once, such as every creature type or every card: the player writes a part of one.
class ChoiceList {
public:
    ChoiceList() = default;
    ChoiceList(const std::vector<std::string>& choices, const GameState& gameState);

    // Indexes of the choices with this text in them, at most so many: first those that begin with it, and among these first
    // the types and the names of the cards in the game.
    std::vector<std::size_t> find(std::string_view text, std::size_t limit) const;

private:
    std::vector<std::string> searchTexts_;
    std::vector<bool> isInGame_;
};

} // namespace haste
