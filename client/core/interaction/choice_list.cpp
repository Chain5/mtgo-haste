#include "core/interaction/choice_list.h"

#include <algorithm>
#include <array>
#include <unordered_set>

#include "core/interaction/prompt_text.h"

namespace haste {

ChoiceList::ChoiceList(const std::vector<std::string>& choices, const GameState& gameState) {
    std::unordered_set<std::string> inGame;
    for (const auto& [cardId, card] : gameState.cardsById()) {
        inGame.insert(card.name);
        inGame.insert(card.subtypes.begin(), card.subtypes.end());
    }
    for (const std::string& choice : choices) {
        searchTexts_.push_back(toSearchText(choice));
        isInGame_.push_back(inGame.contains(choice));
    }
}

std::vector<std::size_t> ChoiceList::find(std::string_view text, std::size_t limit) const {
    const std::string searchText = toSearchText(text);
    std::array<std::vector<std::size_t>, 3> found; // best matches first
    for (std::size_t index = 0; index < searchTexts_.size(); ++index) {
        if (const std::size_t place = searchTexts_[index].find(searchText); place != std::string::npos) {
            found[place > 0 ? 2 : isInGame_[index] ? 0 : 1].push_back(index);
        }
    }
    std::vector<std::size_t> indexes;
    for (const std::vector<std::size_t>& group : found) {
        indexes.insert(indexes.end(), group.begin(), group.end());
    }
    indexes.resize(std::min(indexes.size(), limit));
    return indexes;
}

} // namespace haste
