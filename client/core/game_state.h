#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

#include "haste_generated.h"

namespace haste {

struct Player {
    std::string name;
    std::int32_t life = 0;
};

struct Card {
    std::uint32_t catalogId = 0; // 0: the player cannot see this card
    std::string name;
    std::uint32_t ownerId = 0;
    Haste::Protocol::Zone zone = Haste::Protocol::Zone::Unknown;
};

// The table as the client knows it: a snapshot, then every delta after it.
class GameState {
public:
    void apply(const Haste::Protocol::Snapshot& snapshot);

    // False when the delta cannot follow what is known (a gap, or no snapshot yet): ask for a new snapshot.
    [[nodiscard]] bool apply(const Haste::Protocol::Delta& delta);

    const std::unordered_map<std::uint32_t, Player>& players() const { return players_; }
    const std::unordered_map<std::uint32_t, Card>& cards() const { return cards_; }

private:
    void setCard(const Haste::Protocol::Card& card);

    bool hasSnapshot_ = false;
    std::uint64_t sequence_ = 0;
    std::unordered_map<std::uint32_t, Player> players_;
    std::unordered_map<std::uint32_t, Card> cards_;
};

} // namespace haste
