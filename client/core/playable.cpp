#include "core/playable.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

// The colors a mana can be, or the ones a symbol accepts: a bit for each.
using Colors = unsigned;

constexpr std::string_view ColorLetters = "WUBRGC"; // in the order of protocol::Color
constexpr Colors AnyColor = 0b011111;
constexpr Colors AnyMana = 0b111111;
constexpr int PlentyOfMana = 10; // for "Add {G} for each creature you control"

Colors colorOf(char letter) {
    const std::size_t index = ColorLetters.find(static_cast<char>(std::toupper(static_cast<unsigned char>(letter))));
    return index == std::string_view::npos ? 0 : 1U << index;
}

// One entry for each mana to pay. Nothing when there is a symbol that is not known.
std::optional<std::vector<Colors>> parseCost(std::string_view cost) {
    std::vector<Colors> symbols;
    for (std::size_t index = 0; index < cost.size(); ++index) {
        const char letter = cost[index];
        if (letter == '#') { // "#rg-" is red or green, "#2r-" two or red, "#gp-" green or two life
            const std::string_view hybrid = cost.substr(index, 4);
            index += 3;
            if (hybrid.find('p') == std::string_view::npos) {
                Colors colors = 0;
                for (const char part : hybrid) {
                    colors |= part == '2' ? AnyMana : colorOf(part); // ponytail: two or red counts as one
                }
                symbols.push_back(colors);
            }
        } else if (std::isdigit(static_cast<unsigned char>(letter)) != 0) {
            std::size_t amount = 0;
            for (; index < cost.size() && std::isdigit(static_cast<unsigned char>(cost[index])) != 0; ++index) {
                amount = amount * 10 + static_cast<std::size_t>(cost[index] - '0');
            }
            --index;
            symbols.insert(symbols.end(), std::min<std::size_t>(amount, 99), AnyMana);
        } else if (letter >= 'a' && letter <= 'g') { // ten and more
            symbols.insert(symbols.end(), static_cast<std::size_t>(letter - 'a' + 10), AnyMana);
        } else if (letter == 'p') { // snow
            symbols.push_back(AnyMana);
        } else if (colorOf(letter) != 0) {
            symbols.push_back(colorOf(letter));
        } else if (letter != 'X') {
            return std::nullopt;
        }
    }
    return symbols;
}

// What one card, or the pool, can give. A cost makes it a filter: it changes the color of the mana and adds none.
struct ManaSource {
    std::int32_t cardId = 0;
    std::vector<Colors> mana;
    bool isFilter = false;
};

// How much a mana ability gives, from its text: "{T}: Add {CC}.", "{T}: Add one mana of any color."
std::vector<Colors> manaAdded(std::string_view text) {
    const std::size_t add = text.find("Add ");
    if (add == std::string_view::npos) {
        return {AnyMana};
    }
    text = text.substr(add, text.find('.', add) - add);
    const auto has = [&](const char* words) { return text.find(words) != std::string_view::npos; };

    std::vector<Colors> mana;
    for (const char letter : text.find('{') == std::string_view::npos ? std::string_view() : text.substr(text.find('{'))) {
        if (std::isupper(static_cast<unsigned char>(letter)) != 0 && colorOf(letter) != 0) {
            mana.push_back(colorOf(letter));
        }
    }
    if (mana.empty()) {
        mana.assign(has(" three ") ? 3 : has(" two ") ? 2 : 1, AnyColor);
    } else if (has(" or ")) {
        Colors colors = 0;
        for (const Colors color : mana) {
            colors |= color;
        }
        mana.assign(1, colors);
    }
    if (has("for each") || has("equal to") || has(" X ")) {
        const Colors color = mana.front();
        mana.assign(PlentyOfMana, color);
    }
    return mana;
}

std::vector<ManaSource> manaSources(const GameState& gameState) {
    std::vector<ManaSource> sources;
    for (const auto& [seat, player] : gameState.playersBySeat()) {
        for (const auto& pool : player.mana) {
            if (player.is_local) {
                // ColorLetters is in the order of protocol::Color, which starts with Unknown.
                const Colors color = (1U << static_cast<unsigned>(pool->color)) >> 1;
                sources.push_back({0, std::vector<Colors>(static_cast<std::size_t>(std::max(0, pool->amount)), color)});
            }
        }
    }
    for (const auto& [cardId, card] : gameState.cardsById()) {
        // A card is used once, whichever of its abilities the player takes: as much as the best one, in any of their colors.
        std::size_t amount = 0;
        Colors colors = 0;
        bool isFilter = false;
        for (const auto& action : card.actions) {
            if (!action->is_mana) {
                continue;
            }
            const std::vector<Colors> mana = manaAdded(action->name);
            const std::size_t cost = parseCost(action->mana_cost).value_or(std::vector<Colors>()).size();
            for (const Colors color : mana) {
                colors |= color;
            }
            amount = std::max(amount, mana.size() > cost ? mana.size() - cost : 0);
            isFilter = isFilter || mana.size() <= cost;
        }
        if (amount > 0 || isFilter) {
            isFilter = amount == 0;
            sources.push_back({cardId, std::vector<Colors>(std::max<std::size_t>(amount, 1), colors), isFilter});
        }
    }
    return sources;
}

// Every mana pays at most one symbol: a matching, found by moving the mana already given when another symbol needs it.
bool canPay(const std::vector<Colors>& symbols, const std::vector<Colors>& mana) {
    if (mana.size() < symbols.size()) {
        return false;
    }
    std::vector<int> symbolOfMana(mana.size(), -1);
    std::vector<bool> isTried;
    const std::function<bool(int)> pay = [&](int symbol) {
        for (std::size_t index = 0; index < mana.size(); ++index) {
            if (!isTried[index] && (mana[index] & symbols[static_cast<std::size_t>(symbol)]) != 0) {
                isTried[index] = true;
                if (symbolOfMana[index] < 0 || pay(symbolOfMana[index])) {
                    symbolOfMana[index] = symbol;
                    return true;
                }
            }
        }
        return false;
    };
    for (int symbol = 0; symbol < static_cast<int>(symbols.size()); ++symbol) {
        isTried.assign(mana.size(), false);
        if (!pay(symbol)) {
            return false;
        }
    }
    return true;
}

bool canAfford(const std::vector<ManaSource>& sources, const protocol::ActionT& action, std::int32_t cardId) {
    std::optional<std::vector<Colors>> symbols = parseCost(action.mana_cost);
    if (!symbols || symbols->empty()) {
        return true;
    }
    // A card that taps or leaves for its own ability cannot pay for it too.
    const bool isUsedUp = action.name.find("{T}") != std::string::npos || action.name.find("acrifice this") != std::string::npos;

    std::vector<Colors> mana;
    std::vector<Colors> filtered;
    for (const ManaSource& source : sources) {
        if (!isUsedUp || source.cardId != cardId) {
            std::vector<Colors>& destination = source.isFilter ? filtered : mana;
            destination.insert(destination.end(), source.mana.begin(), source.mana.end());
        }
    }
    if (canPay(*symbols, mana)) {
        return true;
    }
    // ponytail: the filters one after the other, not every set of them, and each used once.
    for (const Colors colors : filtered) {
        mana.push_back(colors);
        symbols->push_back(AnyMana);
        if (canPay(*symbols, mana)) {
            return true;
        }
    }
    return false;
}

// "Always yield to this ability...", "Clear "always yield" choice.", "...and always add {W} from sources named...".
bool isSetting(const protocol::ActionT& action) {
    return action.name.starts_with("Always ") || action.name.starts_with("Clear \"") || action.name.starts_with("...");
}

} // namespace

std::unordered_set<std::int32_t> playableCardIds(const GameState& gameState) {
    const std::vector<ManaSource> sources = manaSources(gameState);
    std::unordered_set<std::int32_t> cardIds;
    for (const auto& [cardId, card] : gameState.cardsById()) {
        if (card.zone == protocol::Zone::Stack) {
            continue; // there the actions are only automatic answers
        }
        const bool isPlayable = std::ranges::any_of(card.actions, [&, id = cardId](const auto& action) {
            return !action->is_mana && !isSetting(*action) && canAfford(sources, *action, id);
        });
        if (isPlayable) {
            cardIds.insert(cardId);
        }
    }
    return cardIds;
}

} // namespace haste
