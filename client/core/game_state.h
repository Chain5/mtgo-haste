#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "haste_generated.h"

namespace haste {

// The game as the client knows it: a snapshot, then every update after it.
class GameState {
public:
    // False when the update cannot follow what is known: before the first snapshot wait for it, after a gap connect again.
    [[nodiscard]] bool apply(const Haste::Protocol::Update& update);

    bool hasSnapshot() const { return hasSnapshot_; }
    std::uint64_t sequence() const { return sequence_; }
    const Haste::Protocol::GameInfoT& game() const { return game_; }
    const std::unordered_map<std::uint8_t, Haste::Protocol::PlayerT>& playersBySeat() const { return playersBySeat_; }
    const std::unordered_map<std::int32_t, Haste::Protocol::CardT>& cardsById() const { return cardsById_; }
    // The game's log and the chat, from the first line.
    const std::vector<Haste::Protocol::ChatLineT>& chatLines() const { return chatLines_; }

private:
    bool hasSnapshot_ = false;
    std::uint64_t sequence_ = 0;
    Haste::Protocol::GameInfoT game_;
    std::unordered_map<std::uint8_t, Haste::Protocol::PlayerT> playersBySeat_;
    std::unordered_map<std::int32_t, Haste::Protocol::CardT> cardsById_;
    std::vector<Haste::Protocol::ChatLineT> chatLines_;
};

} // namespace haste
