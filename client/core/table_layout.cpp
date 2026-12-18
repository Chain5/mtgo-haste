#include "core/table_layout.h"
#include "haste_generated.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <map>
#include <optional>
#include <ranges>
#include <tuple>
#include <unordered_map>

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

constexpr float CardRatio = 288.0F / 395.0F; // of the pictures the agent makes
constexpr float Margin = 8;
constexpr float AttachmentOffset = 0.18F; // of the card's height: the name of the card behind stays readable
constexpr float GroupOffset = 0.15F; // of a slot: equal lands overlap

using Cards = std::vector<const protocol::CardT*>;

// The rows of the battlefield and the other places a card can be in, for one player.
struct Side {
    Cards creatures;
    Cards others;
    std::array<Cards, 5> piles; // by PileKind

    Cards& pile(PileKind pileKind) { return piles[static_cast<std::size_t>(pileKind)]; }
};

bool hasWord(const std::string& text, const char* word) {
    return text.find(word) != std::string::npos;
}

Rect inset(const Rect& rect) {
    return {rect.x + Margin, rect.y + Margin, rect.width - 2 * Margin, rect.height - 2 * Margin};
}

// Equal permanents share a group. Empty: the card stays alone.
std::string permanentGroup(const protocol::CardT& card, const std::unordered_map<std::int32_t, Cards>& attachments) {
    if (card.zone != protocol::Zone::Battlefield || card.name.empty() || card.is_face_down || card.is_attacking || card.is_blocking
        || card.attached_to_id != 0 || attachments.contains(card.id)) {
        return {};
    }
    std::string group = card.name + '|' + card.types;
    for (const int value : {static_cast<int>(card.is_tapped), static_cast<int>(card.is_summoning_sick), card.power, card.toughness,
                            card.damage, card.loyalty}) {
        group += '|' + std::to_string(value);
    }
    for (const auto& counter : card.counters) {
        group += '|' + counter->name + '=' + std::to_string(counter->count);
    }
    return group;
}

class Placer {
public:
    Placer(std::vector<CardPlacement>& placements, const std::unordered_map<std::int32_t, Cards>& attachments)
        : placements_(placements), attachments_(attachments) {}

    // Side by side and centered; when they do not fit, they overlap. A slot is as wide as a tapped card if one is tapped.
    // Who attacks or blocks leaves the row and goes up to the combat line.
    void placeRow(const Cards& cards, const Rect& area, std::optional<float> combatLine = std::nullopt) {
        if (cards.empty()) {
            return;
        }
        const float cardHeight = std::min(area.height, area.width / CardRatio);
        const float cardWidth = cardHeight * CardRatio;
        const bool hasTapped = std::ranges::any_of(cards, &protocol::CardT::is_tapped);
        const float slotWidth = std::min(hasTapped ? cardHeight : cardWidth, area.width);
        const auto advance = [&](std::size_t index) {
            const std::string group = permanentGroup(*cards[index], attachments_);
            return !group.empty() && group == permanentGroup(*cards[index - 1], attachments_) ? GroupOffset : 1.0F;
        };
        float gapCount = 0;
        for (std::size_t index = 1; index < cards.size(); ++index) {
            gapCount += advance(index);
        }
        const float step = gapCount == 0 ? 0 : std::min(slotWidth + Margin, (area.width - slotWidth) / gapCount);

        float x = area.x + (area.width - step * gapCount) / 2;

        for (std::size_t index = 0; index < cards.size(); ++index) {
            const protocol::CardT* card = cards[index];
            if (index > 0) {
                x += step * advance(index);
            }
            float y = area.y + area.height / 2;
            if (combatLine && (card->is_attacking || card->is_blocking)) {
                const float distance = (card->is_tapped ? cardWidth : cardHeight) / 2 + Margin / 2;
                y = y < *combatLine ? *combatLine - distance : *combatLine + distance;
            }
            place(*card, {x, y, cardWidth, cardHeight});
        }
    }

    // From the top, each card under the name of the one before it. The oldest ones that do not fit are left out.
    void placePile(const Cards& cards, const Rect& area) {
        constexpr float NameShare = 0.115F; // of the card's height
        constexpr float MinNameShare = 0.09F; // closer, the names cannot be read

        const float cardHeight = std::min(area.height, area.width / CardRatio);
        const float room = area.height - cardHeight;
        const auto cardsThatFit = static_cast<std::size_t>(room / (cardHeight * MinNameShare)) + 1;
        const auto gapCount = static_cast<float>(std::min(cards.size(), cardsThatFit)) - 1;
        const float step = gapCount > 0 ? std::min(cardHeight * NameShare, room / gapCount) : 0;
        float y = area.y + cardHeight / 2;
        for (const protocol::CardT* card : cards | std::views::drop(cards.size() - std::min(cards.size(), cardsThatFit))) {
            placements_.push_back({card->id, area.x + area.width / 2, y, cardHeight * CardRatio, cardHeight, false});
            y += step;
        }
    }

    // One above the other, the newest in front and lowest.
    void placeColumn(const Cards& cards, const Rect& area) {
        if (cards.empty()) {
            return;
        }
        const float cardWidth = std::min(area.width, area.height * 0.6F * CardRatio);
        const float cardHeight = cardWidth / CardRatio;
        const auto gapCount = static_cast<float>(cards.size() - 1);
        const float step = gapCount == 0 ? 0 : std::min(cardHeight * 0.3F, (area.height - cardHeight) / gapCount);
        float y = area.y + cardHeight / 2;
        for (const protocol::CardT* card : cards) {
            placements_.push_back({card->id, area.x + area.width / 2, y, cardWidth, cardHeight, false});
            y += step;
        }
    }

    // In rows from the top. Only whole rows, so nothing sticks out of the area.
    void placeOpenPile(const Cards& cards, OpenPile& openPile, const Rect& area) {
        constexpr int ColumnCount = 6;
        constexpr float MaxCardHeightShare = 0.31F; // three rows

        const float cardWidth = std::min((area.width + Margin) / ColumnCount - Margin, area.height * MaxCardHeightShare * CardRatio);
        const float cardHeight = cardWidth / CardRatio;
        const int columns = static_cast<int>((area.width + Margin) / (cardWidth + Margin));
        const int visibleRows = std::max(1, static_cast<int>((area.height + Margin) / (cardHeight + Margin)));
        const int rowCount = (static_cast<int>(cards.size()) + columns - 1) / columns;
        openPile.lastFirstRow = std::max(0, rowCount - visibleRows);
        openPile.firstRow = std::clamp(openPile.firstRow, 0, openPile.lastFirstRow);
        openPile.firstCard = placements_.size();

        const int firstShown = openPile.firstRow * columns;
        const int endShown = std::min(static_cast<int>(cards.size()), firstShown + visibleRows * columns);
        for (int index = firstShown; index < endShown; ++index) {
            const int place = index - firstShown;
            placements_.push_back({cards[cards.size() - 1 - static_cast<std::size_t>(index)]->id,
                                   area.x + cardWidth / 2 + static_cast<float>(place % columns) * (cardWidth + Margin),
                                   area.y + cardHeight / 2 + static_cast<float>(place / columns) * (cardHeight + Margin), cardWidth,
                                   cardHeight, false});
        }
    }

private:
    // What is attached to a card goes behind it and peeks out above.
    void place(const protocol::CardT& card, const Rect& centered) {
        const auto attachments = attachments_.find(card.id);
        if (attachments != attachments_.end()) {
            auto position = static_cast<float>(attachments->second.size());
            for (const protocol::CardT* attachment : attachments->second) {
                placements_.push_back({attachment->id, centered.x, centered.y - position * AttachmentOffset * centered.height,
                                       centered.width, centered.height, attachment->is_tapped});
                --position;
            }
        }
        placements_.push_back({card.id, centered.x, centered.y, centered.width, centered.height, card.is_tapped});
    }

    std::vector<CardPlacement>& placements_;
    const std::unordered_map<std::int32_t, Cards>& attachments_;
};

// A blocker goes in front of the attacker it blocks. Several blockers share its place, side by side: the arrows to divide
// the damage must stay visible on each of them.
void lineUpBlockers(std::vector<CardPlacement>& placements, const GameState& gameState,
                    const std::unordered_map<std::int32_t, Cards>& attachments, const Rect& field) {
    std::map<std::int32_t, std::vector<CardPlacement*>> blockersByAttacker; // from left to right, as they are placed
    for (CardPlacement& placement : placements) {
        const protocol::CardT& card = gameState.cardsById().at(placement.cardId);
        const auto blocked = std::ranges::find(card.associations, "BlockingTarget",
                                               [](const auto& association) { return association->kind; });
        if (card.is_blocking && blocked != card.associations.end()) {
            blockersByAttacker[(*blocked)->target_id].push_back(&placement);
        }
    }

    for (const auto& [attackerId, blockers] : blockersByAttacker) {
        const auto attacker = std::ranges::find(placements, attackerId, &CardPlacement::cardId);
        if (attacker == placements.end()) {
            continue;
        }
        const float step = blockers.front()->width + Margin;
        const float rowWidth = step * static_cast<float>(blockers.size() - 1);
        // XXX: many blockers on one attacker can cover those of the next one; spread the attackers if it happens
        const float firstX = std::max(field.x + step / 2,
                                      std::min(attacker->x - rowWidth / 2, field.x + field.width - step / 2 - rowWidth));
        for (std::size_t index = 0; index < blockers.size(); ++index) {
            const float shift = firstX + static_cast<float>(index) * step - blockers[index]->x;
            const std::int32_t blockerId = blockers[index]->cardId;
            blockers[index]->x += shift;
            if (const auto attached = attachments.find(blockerId); attached != attachments.end()) {
                for (const protocol::CardT* attachment : attached->second) {
                    std::ranges::find(placements, attachment->id, &CardPlacement::cardId)->x += shift;
                }
            }
        }
    }
}

// From the attack to the end of the combat. Before the first attacker it shows that this is the moment to attack.
bool isCombat(const GameState& gameState) {
    using protocol::Phase;
    const Phase phase = gameState.game().phase;
    return phase == Phase::DeclareAttackers
        || (phase >= Phase::DeclareBlockers && phase <= Phase::EndOfCombat
            && std::ranges::any_of(gameState.cardsById(), [](const auto& entry) { return entry.second.is_attacking; }));
}

} // namespace

TableLayout layoutTable(const GameState& gameState, float width, float height, std::optional<Pile> openPile, int firstRow, const std::vector<std::int32_t>& handOrder) {
    const float leftWidth = width * 0.14F;
    const float rightWidth = width * 0.2F;
    const float centerWidth = width - leftWidth - rightWidth;
    const float handHeight = height * 0.21F;
    const float barHeight = height * 0.042F;
    const float zoneHeight = isCombat(gameState) ? height * 0.055F : 0; // of the red zone, on each side of the steps
    const float fieldHeight = (height - handHeight - barHeight) / 2;
    const float rowHeight = (fieldHeight - zoneHeight) / 2;
    const float panelHeight = height * 0.24F;

    TableLayout layout;
    layout.opponentPanel = inset({0, 0, leftWidth, panelHeight});
    layout.localPanel = inset({0, height - panelHeight, leftWidth, panelHeight});
    layout.opponentField = {leftWidth, 0, centerWidth, fieldHeight};
    layout.stepBar = {leftWidth, fieldHeight, centerWidth, barHeight};
    layout.localField = {leftWidth, fieldHeight + barHeight, centerWidth, fieldHeight};
    if (zoneHeight > 0) {
        layout.redZone = {leftWidth, fieldHeight - zoneHeight, centerWidth, barHeight + 2 * zoneHeight};
    }
    layout.promptArea = inset({width - rightWidth, height * 0.64F, rightWidth, height * 0.36F});
    layout.handArea = inset({leftWidth, height - handHeight, centerWidth, handHeight});

    std::uint8_t localSeat = 1; // in a replay nobody is local: the first player sits at the bottom
    for (const auto& [seat, player] : gameState.playersBySeat()) {
        if (player.is_local) {
            localSeat = seat;
        }
    }

    // A map is in id order, so a card keeps its place in the row while the others come and go.
    std::map<std::int32_t, const protocol::CardT*> cardsInOrder;
    for (const auto& [cardId, card] : gameState.cardsById()) {
        cardsInOrder.emplace(cardId, &card);
    }

    Side opponent;
    Side local;
    Cards hand;
    Cards stack;
    Cards shown; // what the player has to look at now: scry, search, piles
    std::unordered_map<std::int32_t, Cards> attachments;
    for (const auto& [cardId, card] : cardsInOrder) {
        Side& controllerSide = card->controller_seat == localSeat ? local : opponent;
        Side& zoneSide = card->zone_seat == localSeat ? local : opponent;
        switch (card->zone) {
        case protocol::Zone::Battlefield: {
            const auto host = cardsInOrder.find(card->attached_to_id);
            if (host != cardsInOrder.end() && host->second->zone == protocol::Zone::Battlefield
                && host->second->attached_to_id == 0) {
                attachments[host->first].push_back(card);
            } else if (hasWord(card->types, "Creature") || card->is_face_down) {
                controllerSide.creatures.push_back(card);
            } else {
                controllerSide.others.push_back(card);
            }
            break;
        }
        case protocol::Zone::Hand:
            if (card->zone_seat == localSeat) {
                hand.push_back(card);
            } else {
                shown.push_back(card); // MTGO has the opponent's hand only when it is shown to the player
            }
            break;
        case protocol::Zone::LocalExileCanBePlayed:
            hand.push_back(card);
            break;
        case protocol::Zone::Graveyard:
            zoneSide.pile(PileKind::Graveyard).push_back(card);
            break;
        case protocol::Zone::Exile:
        case protocol::Zone::OpponentExileCanBePlayed:
            zoneSide.pile(PileKind::Exile).push_back(card);
            break;
        case protocol::Zone::Stack:
        case protocol::Zone::LocalTriggers:
        case protocol::Zone::OpponentTriggers:
            stack.push_back(card);
            break;
        case protocol::Zone::Library:
            shown.push_back(card);
            break;
        case protocol::Zone::Revealed:
            zoneSide.pile(PileKind::Revealed).push_back(card);
            break;
        case protocol::Zone::Command:
        case protocol::Zone::Commander:
        case protocol::Zone::Companion:
        case protocol::Zone::Planar:
        case protocol::Zone::Effects:
            zoneSide.pile(PileKind::Command).push_back(card);
            break;
        case protocol::Zone::Sideboard:
            local.pile(PileKind::Sideboard).push_back(card); // MTGO has only ours
            break;
        case protocol::Zone::Aside:
        case protocol::Zone::Pile1:
        case protocol::Zone::Pile2:
        case protocol::Zone::Pile3:
            shown.push_back(card);
            break;
        default:
            break;
        }
    }

    for (Side* side : {&opponent, &local}) {
        for (Cards* cards : {&side->creatures, &side->others}) {
            // By name first: who attacks leaves the group, but stays near it.
            std::ranges::stable_sort(*cards, {}, [&](const protocol::CardT* card) {
                return std::tuple(hasWord(card->types, "Land"), card->name, permanentGroup(*card, attachments));
            });
        }
    }

    Placer placer(layout.cards, attachments);
    const auto row = [&](float y) { return inset({leftWidth, y, centerWidth, rowHeight}); };
    placer.placeRow(opponent.others, row(0));
    placer.placeRow(opponent.creatures, row(rowHeight), layout.stepBar.y);
    placer.placeRow(local.creatures, row(layout.localField.y + zoneHeight), layout.localField.y);
    placer.placeRow(local.others, row(layout.localField.y + zoneHeight + rowHeight));
    // After all the rows: the attacker may be in a row placed after its blockers
    lineUpBlockers(layout.cards, gameState, attachments, inset(layout.localField));

    const float graveyardWidth = leftWidth * 0.58F; // the exile is seldom as full
    const float pileHeight = (height - 2 * panelHeight) / 2;
    const Cards* openCards = nullptr;
    const auto placePiles = [&](Side& side, std::uint8_t seat, const Rect& panel, float fanY) {
        const PanelLayout panelLayout = layoutPanel(panel);
        for (std::size_t index = 0; index < side.piles.size(); ++index) {
            const Cards& cards = side.piles[index];
            PilePlace place{{seat, static_cast<PileKind>(index)}, {}, {}, cards.size()};
            if (index < panelLayout.icons.size()) {
                place.icon = panelLayout.icons[index];
            }
            const bool isGraveyard = place.pile.kind == PileKind::Graveyard;
            if (isGraveyard || place.pile.kind == PileKind::Exile) {
                place.fan = inset({isGraveyard ? 0 : graveyardWidth, fanY, isGraveyard ? graveyardWidth : leftWidth - graveyardWidth, pileHeight});
            }
            layout.piles.push_back(place);
            if (openPile == place.pile && !cards.empty()) {
                openCards = &cards;
            } else if (place.fan.width > 0) {
                placer.placePile(cards, place.fan);
            }
        }
    };
    placePiles(opponent, localSeat == 1 ? 2 : 1, layout.opponentPanel, panelHeight);
    placePiles(local, localSeat, layout.localPanel, panelHeight + pileHeight);

    // As the player arrange it; a card just drawn goes last.
    std::ranges::stable_sort(hand, {}, [&](const protocol::CardT* card) {
        return std::ranges::find(handOrder, card->id) - handOrder.begin();
    });

    placer.placeRow(hand, layout.handArea);
    // The stack takes its room from the log, and only while there is one.
    const float stackHeight = stack.empty() ? 0 : height * 0.38F;
    layout.stackArea = inset({width - rightWidth, 0, rightWidth, std::max(stackHeight, 2 * Margin)});
    layout.chatArea = inset({width - rightWidth, stackHeight, rightWidth, height * 0.64F - stackHeight});
    placer.placeColumn(stack, layout.stackArea);
    placer.placeRow(shown, inset({leftWidth, height * 0.3F, centerWidth, height * 0.3F}));
    if (openCards != nullptr) {
        constexpr float TitleHeight = 36;
        layout.openPile = {*openPile, inset({leftWidth, 0, centerWidth, height}), openCards->size(), 0, firstRow, 0};
        const Rect cardArea = inset(layout.openPile->area);
        placer.placeOpenPile(*openCards, *layout.openPile,
                             {cardArea.x, cardArea.y + TitleHeight, cardArea.width, cardArea.height - TitleHeight});
    }
    return layout;
}

PanelLayout layoutPanel(const Rect& panel) {
    const float countsHeight = panel.height * 0.13F;
    const float iconsHeight = panel.height * 0.17F;
    PanelLayout layout;
    layout.counts = {panel.x, panel.y, panel.width, countsHeight};
    layout.avatar = {panel.x, panel.y + countsHeight, panel.width, panel.height - countsHeight - iconsHeight};
    const float iconWidth = panel.width / static_cast<float>(layout.icons.size());
    for (std::size_t index = 0; index < layout.icons.size(); ++index) {
        layout.icons[index] = {panel.x + static_cast<float>(index) * iconWidth, panel.y + panel.height - iconsHeight, iconWidth, iconsHeight};
    }
    return layout;
}

std::array<Rect, 12> layoutSteps(const Rect& stepBar) {
    std::array<Rect, 12> steps;
    const float stepWidth = stepBar.width / static_cast<float>(steps.size());
    for (std::size_t index = 0; index < steps.size(); ++index) {
        steps[index] = {stepBar.x + static_cast<float>(index) * stepWidth, stepBar.y, stepWidth, stepBar.height};
    }
    return steps;
}

std::int32_t cardAt(const TableLayout& tableLayout, float x, float y) {
    // The open pile hides the table, also between its cards.
    const bool isInOpenPile = tableLayout.openPile && contains(tableLayout.openPile->area, x, y);
    const std::size_t firstCard = isInOpenPile ? tableLayout.openPile->firstCard : 0;
    for (const CardPlacement& placement : tableLayout.cards | std::views::drop(firstCard) | std::views::reverse) {
        const float width = placement.isTapped ? placement.height : placement.width;
        const float height = placement.isTapped ? placement.width : placement.height;
        if (contains({placement.x - width / 2, placement.y - height / 2, width, height}, x, y)) {
            return placement.cardId;
        }
    }
    return 0;
}

std::vector<Rect> layoutButtons(const Rect& area, std::size_t count) {
    constexpr float ButtonHeight = 40;
    constexpr float Gap = 4;
    constexpr float MaxAreaShare = 0.7F; // the rest is for the text of the prompt

    const auto rowsThatFit = std::max<std::size_t>(1, static_cast<std::size_t>(area.height * MaxAreaShare / (ButtonHeight + Gap)));
    const std::size_t columnCount = std::max<std::size_t>(1, (count + rowsThatFit - 1) / rowsThatFit);
    const std::size_t rowCount = (count + columnCount - 1) / columnCount;
    const float columnWidth = area.width / static_cast<float>(columnCount);
    const float top = area.y + area.height - static_cast<float>(rowCount) * (ButtonHeight + Gap);

    std::vector<Rect> buttons;
    for (std::size_t index = 0; index < count; ++index) {
        buttons.push_back({area.x + static_cast<float>(index % columnCount) * columnWidth + Gap,
                           top + static_cast<float>(index / columnCount) * (ButtonHeight + Gap), columnWidth - 2 * Gap, ButtonHeight});
    }
    return buttons;
}

Rect layoutDamage(const CardPlacement& placement) {
    const float width = placement.width * 0.94F;
    const float height = placement.width * 0.34F;
    return {placement.x - width / 2, placement.y - height / 2, width, height};
}

Rect layoutDamage(const Rect& playerPanel) {
    const Rect avatar = layoutPanel(playerPanel).avatar; // on the life total there is no room
    return {avatar.x + avatar.width * 0.04F, avatar.y + avatar.height * 0.36F, avatar.width * 0.52F, avatar.height * 0.28F};
}

int damageArrowAt(const Rect& damageArea, float x, float y) {
    if (!contains(damageArea, x, y)) {
        return 0;
    }
    const float share = (x - damageArea.x) / damageArea.width;
    return share < 1.0F / 3 ? -1 : share > 2.0F / 3 ? 1 : 0;
}

Rect layoutPreview(const CardPlacement& placement, float ratio, float width, float height, float longSideShare) {
    constexpr float MaxWidthShare = 0.4F; // so that one side always has room for it

    const float previewWidth = std::min(height * longSideShare * std::min(ratio, 1.0F), width * MaxWidthShare);
    const float previewHeight = previewWidth / ratio;
    const float halfCard = (placement.isTapped ? placement.height : placement.width) / 2;
    const float rightOfCard = placement.x + halfCard + Margin;
    const float leftOfCard = placement.x - halfCard - Margin - previewWidth;
    return {rightOfCard + previewWidth <= width ? rightOfCard : std::max(0.0F, leftOfCard),
            std::clamp(placement.y - previewHeight / 2, 0.0F, height - previewHeight), previewWidth, previewHeight};
}

bool contains(const Rect& rect, float x, float y) {
    return x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

} // namespace haste
