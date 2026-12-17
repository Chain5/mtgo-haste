#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "haste_generated.h"

namespace haste {

// The deck of the player between two games of a match, as they are changing it.
class Sideboard {
public:
    // Of the same deck as before, only the time and the state are taken: what the player has moved stays moved.
    void apply(const Haste::Protocol::Sideboarding& message);
    void close() { cards_.clear(); }
    void advance(double seconds) { secondsLeft_ -= seconds; }

    bool isOpen() const { return !cards_.empty(); }
    bool isSubmitted() const { return isSubmitted_; }
    bool hasChanged() const { return cards_ != original_; }
    int secondsLeft() const { return secondsLeft_ > 0 ? static_cast<int>(secondsLeft_) : 0; }
    const std::vector<Haste::Protocol::DeckCardT>& cards() const { return cards_; }
    int mainCount() const;
    int sideboardCount() const;

    void toSideboard(std::size_t card, int count = 1);
    void toMain(std::size_t card, int count = 1);
    void undoChanges();

    // Empty when the deck can be submitted. Only for the sizes: MTGO knows the other rules.
    std::string problem() const;
    Haste::Protocol::CommandT submit();
    void onRefused(const std::string& reason);
    const std::string& refusal() const { return refusal_; }

private:
    std::vector<Haste::Protocol::DeckCardT> cards_;
    std::vector<Haste::Protocol::DeckCardT> original_; // as MTGO sent it
    int minimumMain_ = 0;
    int maximumSideboard_ = 0;
    double secondsLeft_ = 0;
    bool isSubmitted_ = false;
    std::string refusal_;
};

} // namespace haste
