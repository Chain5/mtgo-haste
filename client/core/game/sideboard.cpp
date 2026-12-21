#include "core/game/sideboard.h"

#include <algorithm>
#include <numeric>

namespace haste {

namespace protocol = Haste::Protocol;

void Sideboard::apply(const protocol::Sideboarding& message) {
    protocol::SideboardingT sideboarding;
    message.UnPackTo(&sideboarding);
    std::vector<protocol::DeckCardT> cards;
    for (const auto& card : sideboarding.cards) {
        cards.push_back(*card);
    }
    if (!isOpen() || cards != original_) {
        cards_ = cards;
        original_ = cards;
        refusal_.clear();
    }
    minimumMain_ = sideboarding.minimum_main;
    maximumSideboard_ = sideboarding.maximum_sideboard;
    secondsLeft_ = sideboarding.seconds_left;
    isSubmitted_ = sideboarding.is_submitted;
}

int Sideboard::mainCount() const {
    return std::accumulate(cards_.begin(), cards_.end(), 0, [](int sum, const auto& card) { return sum + card.main_count; });
}

int Sideboard::sideboardCount() const {
    return std::accumulate(cards_.begin(), cards_.end(), 0, [](int sum, const auto& card) { return sum + card.sideboard_count; });
}

void Sideboard::toSideboard(std::size_t card, int count) {
    if (isSubmitted_) {
        return;
    }
    const int moved = std::min(count, cards_.at(card).main_count);
    cards_[card].main_count -= moved;
    cards_[card].sideboard_count += moved;
    refusal_.clear();
}

void Sideboard::toMain(std::size_t card, int count) {
    if (isSubmitted_) {
        return;
    }
    const int moved = std::min(count, cards_.at(card).sideboard_count);
    cards_[card].sideboard_count -= moved;
    cards_[card].main_count += moved;
    refusal_.clear();
}

void Sideboard::undoChanges() {
    if (!isSubmitted_) {
        cards_ = original_;
        refusal_.clear();
    }
}

std::string Sideboard::problem() const {
    if (mainCount() < minimumMain_) {
        return "The main deck needs at least " + std::to_string(minimumMain_) + " cards";
    }
    if (sideboardCount() > maximumSideboard_) {
        return "The sideboard can have at most " + std::to_string(maximumSideboard_) + " cards";
    }
    return {};
}

protocol::CommandT Sideboard::submit() {
    protocol::CommandT command;
    command.kind = protocol::CommandKind::Sideboard;
    for (const protocol::DeckCardT& card : cards_) {
        command.main_deck_ids.insert(command.main_deck_ids.end(), static_cast<std::size_t>(card.main_count), card.catalog_id);
    }
    refusal_.clear();
    isSubmitted_ = true; // until MTGO refuses it
    return command;
}

void Sideboard::onRefused(const std::string& reason) {
    refusal_ = reason;
    isSubmitted_ = false;
}

} // namespace haste
