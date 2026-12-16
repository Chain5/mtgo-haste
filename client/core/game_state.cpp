#include "core/game_state.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

std::string toString(const flatbuffers::String* text) {
    return text == nullptr ? std::string() : text->str();
}

} // namespace

void GameState::apply(const protocol::Snapshot& snapshot) {
    players_.clear();
    cards_.clear();

    if (snapshot.players() != nullptr) {
        for (const protocol::Player* player : *snapshot.players()) {
            players_[player->id()] = Player{toString(player->name()), player->life()};
        }
    }
    if (snapshot.cards() != nullptr) {
        for (const protocol::Card* card : *snapshot.cards()) {
            setCard(*card);
        }
    }

    sequence_ = snapshot.sequence();
    hasSnapshot_ = true;
}

bool GameState::apply(const protocol::Delta& delta) {
    if (!hasSnapshot_ || delta.sequence() != sequence_ + 1) {
        return false;
    }

    switch (delta.change_type()) {
    case protocol::Change::CardChanged:
        setCard(*delta.change_as_CardChanged()->card());
        break;
    case protocol::Change::LifeChanged: {
        const protocol::LifeChanged* lifeChanged = delta.change_as_LifeChanged();
        const auto player = players_.find(lifeChanged->player_id());
        if (player == players_.end()) {
            return false;
        }
        player->second.life = lifeChanged->life();
        break;
    }
    default:
        return false; // A change this client does not know: only a snapshot can bring it back in line.
    }

    sequence_ = delta.sequence();
    return true;
}

void GameState::setCard(const protocol::Card& card) {
    cards_[card.id()] = Card{card.catalog_id(), toString(card.name()), card.owner_id(), card.zone()};
}

} // namespace haste
