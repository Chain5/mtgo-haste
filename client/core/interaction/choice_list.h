#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/game/game_state.h"

namespace haste {

// A list of choices too long to show as buttons, such as every creature type or every card name. The player types part
// of a choice to find it.
class ChoiceList {
public:
    ChoiceList() = default;
    ChoiceList(const std::vector<std::string>& choices, const GameState& gameState);

    // Indexes of the choices that contain this text, at most `limit` of them. Choices that start with the text come
    // first, and within each group the types and names of the cards in the game come first.
    std::vector<std::size_t> find(std::string_view text, std::size_t limit) const;

private:
    std::vector<std::string> searchTexts_;
    std::vector<bool> isInGame_;
};

} // namespace haste
