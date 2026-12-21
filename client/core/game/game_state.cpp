#include "core/game/game_state.h"

namespace haste {

namespace protocol = Haste::Protocol;

bool GameState::apply(const protocol::Update& update) {
    if (update.is_snapshot()) {
        *this = GameState();
        hasSnapshot_ = true;
    } else if (!hasSnapshot_ || update.sequence() != sequence_ + 1) {
        return false;
    }
    sequence_ = update.sequence();

    // Reset each object before unpacking: UnPackTo leaves fields that are absent from the message unchanged.
    if (update.game() != nullptr) {
        game_ = protocol::GameInfoT();
        update.game()->UnPackTo(&game_);
    }
    if (update.removed_card_ids() != nullptr) {
        for (const std::int32_t cardId : *update.removed_card_ids()) {
            cardsById_.erase(cardId);
        }
    }
    if (update.players() != nullptr) {
        for (const protocol::Player* player : *update.players()) {
            player->UnPackTo(&(playersBySeat_[player->seat()] = protocol::PlayerT()));
        }
    }
    if (update.cards() != nullptr) {
        for (const protocol::Card* card : *update.cards()) {
            card->UnPackTo(&(cardsById_[card->id()] = protocol::CardT()));
        }
    }
    if (update.chat_lines() != nullptr) {
        for (const protocol::ChatLine* chatLine : *update.chat_lines()) {
            chatLine->UnPackTo(&chatLines_.emplace_back());
        }
    }
    return true;
}

} // namespace haste
