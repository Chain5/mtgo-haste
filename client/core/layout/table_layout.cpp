#include "core/layout/table_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <unordered_map>

#include "haste_generated.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

constexpr float CardRatio = 288.0F / 395.0F; // of the card images the agent generates
constexpr float Margin = 8;
constexpr float AttachmentOffset = 0.18F; // fraction of the card height: keeps the name of the card behind readable
constexpr float GroupOffset = 0.15F; // fraction of a slot: identical permanents, such as lands, overlap
constexpr float StackTitleHeight = 32;
constexpr float MinStackWidth = 120;
constexpr float MinStackHeight = 100;
constexpr float StackOffset = 0.3F; // in the stack window's column, fraction of a card's height between two cards

using Cards = std::vector<const protocol::CardT*>;

// One player's battlefield rows and other card locations.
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

// A key shared by identical permanents. Empty if the card must not be grouped.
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

    // Places the cards side by side and centered, overlapping when they do not fit. If any card is tapped, every slot
    // is as wide as a tapped card. Attachments peek out above their card, so the row makes room for them by making its
    // cards slightly smaller and lower. Attackers and blockers leave the row and move to the combat line.
    void placeRow(const Cards& cards, const Rect& area, std::optional<float> combatLine = std::nullopt) {
        if (cards.empty()) {
            return;
        }
        std::size_t mostAttached = 0;
        for (const protocol::CardT* card : cards) {
            if (const auto attached = attachments_.find(card->id); attached != attachments_.end()) {
                mostAttached = std::max(mostAttached, attached->second.size());
            }
        }
        const float peekShare = AttachmentOffset * static_cast<float>(mostAttached); // fraction of the card height
        const float cardHeight = std::min(area.height / (1 + peekShare), area.width / CardRatio);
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
            float y = mostAttached == 0 ? area.y + area.height / 2 : area.y + area.height - cardHeight / 2;
            if (combatLine && (card->is_attacking || card->is_blocking)) {
                const float distance = (card->is_tapped ? cardWidth : cardHeight) / 2 + Margin / 2;
                y = y < *combatLine ? *combatLine - distance : *combatLine + distance;
            }
            place(*card, {x, y, cardWidth, cardHeight});
        }
    }

    // Like MTGO: from the top, each card just below the name of the previous one, at the same size as in every
    // graveyard. A wide area holds several columns side by side, oldest first. The newest card is in front and lowest,
    // clipped where it does not fit. The oldest cards are left out when there is no room.
    std::size_t placePile(const Cards& cards, const Rect& area) {
        constexpr float NameShare = 0.115F; // fraction of the card height
        constexpr float WidthPerHeight = 0.9F; // card width per area height, matching MTGO's size

        const float cardWidth = std::min(area.width, area.height * WidthPerHeight);
        const float cardHeight = cardWidth / CardRatio;
        const float step = cardHeight * NameShare;
        const auto maxPerColumn = std::max<std::size_t>(1, static_cast<std::size_t>(area.height / step));
        const auto maxColumns = std::max<std::size_t>(1, static_cast<std::size_t>((area.width + Margin) / (cardWidth + Margin)));
        const std::size_t shownCount = std::min(cards.size(), maxColumns * maxPerColumn);
        if (shownCount == 0) {
            return 0;
        }
        const std::size_t perColumn = (shownCount + maxColumns - 1) / maxColumns;
        const std::size_t columnCount = (shownCount + perColumn - 1) / perColumn;
        const float left = area.x + (area.width - static_cast<float>(columnCount) * (cardWidth + Margin) + Margin) / 2;
        std::size_t index = 0;
        for (const protocol::CardT* card : cards | std::views::drop(cards.size() - shownCount)) {
            const float x = left + static_cast<float>(index / perColumn) * (cardWidth + Margin) + cardWidth / 2;
            const float top = area.y + static_cast<float>(index % perColumn) * step;
            placements_.push_back({card->id, x, top + cardHeight / 2, cardWidth, cardHeight, false,
                                   std::min(cardHeight, area.y + area.height - top)});
            ++index;
        }
        return shownCount;
    }

    // Only the newest card, at the same size as in the other graveyards.
    std::size_t placeTop(const Cards& cards, const Rect& area) {
        return cards.empty() ? 0 : placePile(Cards{cards.back()}, area);
    }

    // As MTGO does in its stack window: side by side, the newest on the right, when the area is wide enough to show the
    // cards bigger that way; otherwise in a column, the newest in front and lowest, each card behind keeping at least its
    // name in sight. Centered in the area.
    void placeStack(const Cards& cards, const Rect& area) {
        if (cards.empty()) {
            return;
        }
        constexpr float MinPeek = 0.12F; // fraction of a card's height: its title bar
        const auto gapCount = static_cast<float>(cards.size() - 1);
        const float columnHeight = std::min(area.width / CardRatio, area.height / (1 + gapCount * MinPeek));
        const float rowHeight = std::min(area.height, (area.width - gapCount * Margin) / (static_cast<float>(cards.size()) * CardRatio));
        const bool isRow = rowHeight > columnHeight;
        const float cardHeight = std::max(columnHeight, rowHeight);
        const float cardWidth = cardHeight * CardRatio;
        // From the center of one card to the center of the next.
        const float step = isRow ? cardWidth + Margin
            : gapCount == 0     ? 0
                                : std::min(cardHeight * StackOffset, (area.height - cardHeight) / gapCount);
        const float length = (isRow ? cardWidth : cardHeight) + gapCount * step;
        float x = isRow ? area.x + (area.width - length + cardWidth) / 2 : area.x + area.width / 2;
        float y = isRow ? area.y + area.height / 2 : area.y + (area.height - length + cardHeight) / 2;
        for (const protocol::CardT* card : cards) {
            placements_.push_back({card->id, x, y, cardWidth, cardHeight, false});
            (isRow ? x : y) += step;
        }
    }

    // In rows from the top. Only whole rows are shown, so nothing extends past the area.
    void placeOpenPile(const Cards& cards, OpenPile& openPile, const Rect& area) {
        constexpr int ColumnCount = 6;
        constexpr float MaxCardHeightShare = 0.31F; // fits three rows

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
    // Attachments go behind their card and peek out above it.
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

// Moves each blocker in front of the attacker it blocks. Several blockers line up side by side, so the damage arrows
// stay visible on each of them.
void lineUpBlockers(std::vector<CardPlacement>& placements, const GameState& gameState,
                    const std::unordered_map<std::int32_t, Cards>& attachments, const Rect& field) {
    std::map<std::int32_t, std::vector<CardPlacement*>> blockersByAttacker; // in placement order, left to right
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
        // XXX: many blockers on one attacker can cover the next attacker's blockers; spread the attackers out if so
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

// From declare attackers to end of combat. During declare attackers it counts as combat even before the first attacker,
// so the red zone shows that it is time to attack.
bool isCombat(const GameState& gameState) {
    using protocol::Phase;
    const Phase phase = gameState.game().phase;
    return phase == Phase::DeclareAttackers
        || (phase >= Phase::DeclareBlockers && phase <= Phase::EndOfCombat
            && std::ranges::any_of(gameState.cardsById(), [](const auto& entry) { return entry.second.is_attacking; }));
}

} // namespace

bool isInStackWindow(protocol::Zone zone) {
    return zone == protocol::Zone::Stack || zone == protocol::Zone::LocalTriggers || zone == protocol::Zone::OpponentTriggers;
}

TableLayout layoutTable(const GameState& gameState, float width, float height, std::optional<Pile> openPile, int firstRow,
                        const std::vector<std::int32_t>& handOrder, std::optional<Rect> stackWindow, const TableOptions& options) {
    const float top = std::round(height * 0.028F); // below the title bar
    const float bodyHeight = height - top;
    const float leftWidth = width * std::clamp(options.leftShare, MinLeftShare, MaxLeftShare);
    const float rightWidth = width * std::clamp(options.rightShare, MinRightShare, MaxRightShare);
    const float centerWidth = width - leftWidth - rightWidth;
    const float handHeight = bodyHeight * 0.21F;
    const float barHeight = options.hasStepBar ? bodyHeight * 0.04F : 0;
    // Red zone height on each side of the center line, as thin as MTGO's.
    const float zoneHeight = isCombat(gameState) || options.isRedZoneAlwaysOpen ? bodyHeight * 0.022F : 0;
    const float fieldHeight = (bodyHeight - handHeight - barHeight) / 2;
    const float rowHeight = (fieldHeight - zoneHeight) / 2;
    // The left column, from top to bottom: the opponent, their graveyard, the prompt, us, our graveyard, the toolbar.
    const auto at = [&](float share) { return top + bodyHeight * share; };
    const float opponentGraveyard = at(0.21F);
    const float promptTop = at(0.35F); // both graveyards get the same height, so their cards are the same size
    const float localTop = at(0.56F);
    const float localGraveyard = at(0.77F);
    const float toolbarTop = at(0.91F);

    TableLayout layout;
    layout.titleBar = {0, 0, width, top};
    layout.opponentPanel = inset({0, top, leftWidth, opponentGraveyard - top});
    layout.promptArea = inset({0, promptTop, leftWidth, localTop - promptTop});
    layout.localPanel = inset({0, localTop, leftWidth, localGraveyard - localTop});
    layout.toolbar = inset({0, toolbarTop, leftWidth, height - toolbarTop});
    layout.opponentField = {leftWidth, top, centerWidth, fieldHeight};
    layout.localField = {leftWidth, top + fieldHeight, centerWidth, fieldHeight};
    if (zoneHeight > 0) {
        layout.redZone = {leftWidth, layout.localField.y - zoneHeight, centerWidth, 2 * zoneHeight};
    }
    const float turnWidth = centerWidth * 0.14F;
    const float barY = top + 2 * fieldHeight;
    layout.turnArea = {leftWidth, barY, turnWidth, barHeight};
    layout.stepBar = {leftWidth + turnWidth, barY, centerWidth - turnWidth - barHeight, barHeight};
    layout.stepLock = {leftWidth + centerWidth - barHeight, barY, barHeight, barHeight};
    layout.handArea = inset({leftWidth, height - handHeight, centerWidth, handHeight});
    layout.chatArea = inset({width - rightWidth, top, rightWidth, bodyHeight});

    std::uint8_t localSeat = 1; // in a replay no player is local, so the first player sits at the bottom
    for (const auto& [seat, player] : gameState.playersBySeat()) {
        if (player.is_local) {
            localSeat = seat;
        }
    }

    // std::map iterates in ID order, so a card keeps its place in the row as others come and go.
    std::map<std::int32_t, const protocol::CardT*> cardsInOrder;
    for (const auto& [cardId, card] : gameState.cardsById()) {
        cardsInOrder.emplace(cardId, &card);
    }

    Side opponent;
    Side local;
    Cards hand;
    Cards stack;
    Cards shown; // cards the player must look at now: scry, search, piles
    std::unordered_map<std::int32_t, Cards> attachments;
    for (const auto& [cardId, card] : cardsInOrder) {
        Side& controllerSide = card->controller_seat == localSeat ? local : opponent;
        Side& zoneSide = card->zone_seat == localSeat ? local : opponent;
        if (isInStackWindow(card->zone)) { // the same rule the renderer uses to draw them above the window
            stack.push_back(card);
            continue;
        }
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
                shown.push_back(card); // MTGO sends the opponent's hand only when it is revealed to the player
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
            local.pile(PileKind::Sideboard).push_back(card); // MTGO sends only ours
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
            // Sort by name before group: an attacker leaves its group but stays next to it.
            std::ranges::stable_sort(*cards, {}, [&](const protocol::CardT* card) {
                return std::tuple(hasWord(card->types, "Land"), card->name, permanentGroup(*card, attachments));
            });
        }
    }

    const float fieldX = leftWidth;
    const float fieldWidth = centerWidth;

    Placer placer(layout.cards, attachments);
    const auto row = [&](float y) { return inset({fieldX, y, fieldWidth, rowHeight}); };
    placer.placeRow(opponent.others, row(top));
    placer.placeRow(opponent.creatures, row(top + rowHeight), layout.localField.y);
    placer.placeRow(local.creatures, row(layout.localField.y + zoneHeight), layout.localField.y);
    placer.placeRow(local.others, row(layout.localField.y + zoneHeight + rowHeight));
    // After all the rows: an attacker may be in a row placed after its blockers.
    lineUpBlockers(layout.cards, gameState, attachments, inset({fieldX, layout.localField.y, fieldWidth, fieldHeight}));

    const Cards* openCards = nullptr;
    const auto placePiles = [&](Side& side, std::uint8_t seat, const Rect& panel, const Rect& fan, bool isTopOnly) {
        const PanelLayout panelLayout = layoutPanel(panel);
        for (std::size_t index = 0; index < side.piles.size(); ++index) {
            const Cards& cards = side.piles[index];
            PilePlace place{{seat, static_cast<PileKind>(index)}, {}, {}, cards.size(), 0};
            if (index < panelLayout.icons.size()) {
                place.icon = panelLayout.icons[index];
            }
            if (place.pile.kind == PileKind::Graveyard) {
                place.fan = fan;
            }
            if (openPile == place.pile && !cards.empty()) {
                openCards = &cards;
            } else if (place.fan.width > 0) {
                place.shownCount = isTopOnly ? placer.placeTop(cards, place.fan) : placer.placePile(cards, place.fan);
            }
            layout.piles.push_back(place);
        }
    };
    placePiles(opponent, localSeat == 1 ? 2 : 1, layout.opponentPanel, inset({0, opponentGraveyard, leftWidth, promptTop - opponentGraveyard}), true);
    placePiles(local, localSeat, layout.localPanel, inset({0, localGraveyard, leftWidth, toolbarTop - localGraveyard}), false);

    // In the order the player arranged; a card just drawn goes last.
    std::ranges::stable_sort(hand, {}, [&](const protocol::CardT* card) {
        return std::ranges::find(handOrder, card->id) - handOrder.begin();
    });

    placer.placeRow(hand, layout.handArea);

    // A window over the battlefields, tall enough for its cards until the player resizes it.
    if (!stack.empty()) {
        const float defaultWidth = centerWidth * 0.15F;
        const float cardHeight = (defaultWidth - 2 * Margin) / CardRatio;
        const float defaultHeight = StackTitleHeight + cardHeight * (1 + StackOffset * static_cast<float>(stack.size() - 1)) + 2 * Margin;
        Rect window = stackWindow.value_or(Rect{leftWidth + Margin, top + Margin, defaultWidth, defaultHeight});
        window.width = std::clamp(window.width, MinStackWidth, centerWidth);
        window.height = std::clamp(window.height, MinStackHeight, 2 * fieldHeight);
        window.x = std::clamp(window.x, 0.0F, width - window.width);
        window.y = std::clamp(window.y, top, height - window.height);
        layout.stackArea = window;
        layout.firstStackCard = layout.cards.size();
        placer.placeStack(stack, inset({window.x, window.y + StackTitleHeight - Margin, window.width, window.height - StackTitleHeight + Margin}));
    }
    placer.placeRow(shown, inset({fieldX, top + bodyHeight * 0.3F, fieldWidth, bodyHeight * 0.3F}));
    if (openCards != nullptr) {
        constexpr float TitleHeight = 36;
        layout.openPile = {*openPile, inset({leftWidth, top, centerWidth, bodyHeight}), openCards->size(), 0, firstRow, 0};
        const Rect cardArea = inset(layout.openPile->area);
        placer.placeOpenPile(*openCards, *layout.openPile,
                             {cardArea.x, cardArea.y + TitleHeight, cardArea.width, cardArea.height - TitleHeight});
    }
    return layout;
}

PanelLayout layoutPanel(const Rect& panel) {
    const float countsHeight = panel.height * 0.14F;
    const float iconsHeight = panel.height * 0.18F;
    PanelLayout layout;
    layout.counts = {panel.x, panel.y, panel.width, countsHeight};
    // Like MTGO's: a square picture, never stretched, with a frame and the name below it.
    constexpr float Frame = 4;
    const float avatarHeight = panel.height - countsHeight - iconsHeight - Margin / 2;
    const float nameHeight = avatarHeight * 0.17F;
    const float side = std::min(panel.width - 2 * Frame, avatarHeight - nameHeight - Frame);
    layout.avatar = {panel.x + (panel.width - side) / 2 - Frame, panel.y + countsHeight + Margin / 4, side + 2 * Frame, avatarHeight};
    layout.picture = {layout.avatar.x + Frame, layout.avatar.y + Frame, side, side};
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
    // The open pile covers the table, including the gaps between its cards.
    const bool isInOpenPile = tableLayout.openPile && contains(tableLayout.openPile->area, x, y);
    const std::size_t firstCard = isInOpenPile ? tableLayout.openPile->firstCard : 0;
    for (const CardPlacement& placement : tableLayout.cards | std::views::drop(firstCard) | std::views::reverse) {
        const float width = placement.isTapped ? placement.height : placement.width;
        const float height = placement.isTapped ? placement.width : placement.height;
        const float shownHeight = placement.visibleHeight > 0 ? placement.visibleHeight : height;
        if (contains({placement.x - width / 2, placement.y - height / 2, width, shownHeight}, x, y)) {
            return placement.cardId;
        }
    }
    return 0;
}

std::vector<Rect> layoutButtons(const Rect& area, std::size_t count) {
    constexpr float ButtonHeight = 30;
    constexpr float Gap = 4;
    constexpr float MaxAreaShare = 0.8F; // the rest is for the prompt text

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
    const Rect avatar = layoutPanel(playerPanel).picture; // there is no room on the life total
    return {avatar.x + avatar.width * 0.04F, avatar.y + avatar.height * 0.36F, avatar.width * 0.52F, avatar.height * 0.28F};
}

int damageArrowAt(const Rect& damageArea, float x, float y) {
    if (!contains(damageArea, x, y)) {
        return 0;
    }
    const float share = (x - damageArea.x) / damageArea.width;
    return share < 1.0F / 3 ? -1 : share > 2.0F / 3 ? 1 : 0;
}

Rect layoutPreview(const CardPlacement& placement, float ratio, float width, float height, float longSideShare, bool isAbove) {
    constexpr float MaxWidthShare = 0.4F; // so that one side of the card always has room for it

    float previewWidth = std::min(height * longSideShare * std::min(ratio, 1.0F), width * MaxWidthShare);
    float previewHeight = previewWidth / ratio;
    if (isAbove) {
        const float cardTop = placement.y - (placement.isTapped ? placement.width : placement.height) / 2 - Margin;
        previewHeight = std::min(previewHeight, std::max(0.0F, cardTop));
        previewWidth = previewHeight * ratio;
        return {std::clamp(placement.x - previewWidth / 2, 0.0F, width - previewWidth), cardTop - previewHeight, previewWidth, previewHeight};
    }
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
