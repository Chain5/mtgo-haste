#include "haste_table.h"

#include <algorithm>
#include <cmath>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/core/memory.hpp>
#include <stdexcept>

#include "core/frame_writer.h"
#include "core/playable.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

const godot::Color White(0.95F, 0.95F, 0.95F);
const godot::Color Grey(0.65F, 0.68F, 0.72F);
const godot::Color Accent(0.45F, 0.85F, 0.95F);
const godot::Color LegalTarget(1, 0.75F, 0.25F);
const godot::Color ChosenTarget(0.4F, 0.95F, 0.45F);
constexpr double PreviewDelaySeconds = 0.25;
const godot::Color ButtonColor(0.22F, 0.25F, 0.3F);
const godot::Color DefaultButtonColor(0.15F, 0.4F, 0.48F);
const godot::Color PanelColor(0.14F, 0.16F, 0.19F);

godot::String toGodot(const std::string& text) {
    return godot::String::utf8(text.c_str());
}

godot::Rect2 toGodot(const Rect& rect) {
    return {rect.x, rect.y, rect.width, rect.height};
}

} // namespace

void HasteTable::_ready() {
    if (godot::Engine::get_singleton()->is_editor_hint()) {
        set_process(false);
        return;
    }

    pileBackground_ = memnew(godot::ColorRect);
    pileBackground_->set_color({0.06F, 0.07F, 0.09F, 0.96F});
    pileBackground_->set_mouse_filter(MOUSE_FILTER_IGNORE);
    pileBackground_->set_visible(false);
    pileTitle_ = memnew(godot::Label);
    pileTitle_->set_position({16, 12});
    pileBackground_->add_child(pileTitle_);
    add_child(pileBackground_);

    preview_ = memnew(godot::TextureRect);
    preview_->set_expand_mode(godot::TextureRect::EXPAND_IGNORE_SIZE);
    preview_->set_texture_filter(TEXTURE_FILTER_LINEAR_WITH_MIPMAPS);
    preview_->set_mouse_filter(MOUSE_FILTER_IGNORE);
    preview_->set_z_index(2); // above the card under the mouse
    add_child(preview_);

    cardImages_.setFolder(godot::OS::get_singleton()->get_environment("LOCALAPPDATA").path_join("Haste/cards"));
    for (const godot::String& argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        if (argument.begins_with("--cards=")) {
            cardImages_.setFolder(argument.trim_prefix("--cards="));
        }
    }
    for (const godot::String& argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        if (argument.begins_with("--replay=")) {
            startReplay(argument.trim_prefix("--replay="));
            return;
        }
    }
#ifdef _WIN32
    pipeClient_ = std::make_unique<PipeClient>(inbox_);
    status_ = "Waiting for MTGO";
#else
    status_ = "MTGO runs only on Windows. Here, start with: -- --replay=<file.frames>";
#endif
}

void HasteTable::startReplay(const godot::String& path) {
    const godot::PackedByteArray frames = godot::FileAccess::get_file_as_bytes(path);
    status_ = frames.is_empty() ? "Cannot read " + path : godot::String("Replay");
    replay_.emplace(std::span(frames.ptr(), static_cast<std::size_t>(frames.size())));
}

void HasteTable::_process(double delta) {
    const bool wasWaiting = interaction_.isWaiting();
    interaction_.advance(delta);
    if (wasWaiting && !interaction_.isWaiting()) {
        showInteraction(); // No answer came: the player can click again.
    }
    const double lastSecond = std::floor(secondsSinceUpdate_);
    secondsSinceUpdate_ += delta;
    try {
        if (replay_) {
            replay_->advance(delta * 1000);
            while (const protocol::Envelope* envelope = replay_->next()) {
                handle(*envelope);
            }
        } else {
            readPipe();
        }
    } catch (const std::runtime_error& error) {
        // A corrupt stream cannot be followed any further.
        status_ = error.what();
        queue_redraw();
        replay_.reset();
        frameReader_ = FrameReader();
#ifdef _WIN32
        if (pipeClient_) {
            pipeClient_->reconnect();
        }
#endif
    }

    if (hasChanged_) {
        hasChanged_ = false;
        syncCards();
    } else if (gameState_.game().clock_seat != 0 && std::floor(secondsSinceUpdate_) != lastSecond) {
        queue_redraw(); // only for the clock
    }
    if (cardImages_.advance(delta)) {
        showPictures();
    }
    updatePreview(delta);
}

void HasteTable::readPipe() {
    const Inbox::Content content = inbox_.take();
    if (content.isNewConnection) {
        frameReader_ = FrameReader();
        gameState_ = GameState();
        interaction_.onTableChanged(gameState_);
        hasChanged_ = true;
    }
    if (content.bytes.empty()) {
        return;
    }
    frameReader_.append(content.bytes);
    while (const protocol::Envelope* envelope = frameReader_.next()) {
        handle(*envelope);
    }
}

void HasteTable::handle(const protocol::Envelope& envelope) {
    if (const protocol::Hello* hello = envelope.message_as_Hello()) {
        const bool isSameVersion = hello->protocol_version() == static_cast<std::uint16_t>(protocol::ProtocolVersion::Current);
        status_ = isSameVersion ? "Connected to MTGO" : "The agent in MTGO is of another version: restart MTGO";
        hasChanged_ = true;
    } else if (const protocol::Update* update = envelope.message_as_Update()) {
        if (gameState_.apply(*update)) {
            hasChanged_ = true;
            secondsSinceUpdate_ = 0;
            // A clock or a life total alone does not change what the player can do.
            if (update->is_snapshot() || update->game() != nullptr || (update->cards() != nullptr && !update->cards()->empty())
                || (update->removed_card_ids() != nullptr && !update->removed_card_ids()->empty())) {
                interaction_.onTableChanged(gameState_);
            }
        } else if (gameState_.hasSnapshot()) {
#ifdef _WIN32
            if (pipeClient_) {
                pipeClient_->reconnect();
            }
#endif
        }
    } else if (const protocol::CommandRefused* refused = envelope.message_as_CommandRefused()) {
        interaction_.onRefused(refused->reason() != nullptr ? refused->reason()->str() : "MTGO refused it");
        hasChanged_ = true;
    }
}

void HasteTable::_gui_input(const godot::Ref<godot::InputEvent>& event) {
    if (const godot::Ref<godot::InputEventMouseMotion> motion = event; motion.is_valid()) {
        mousePosition_ = motion->get_position();
        return;
    }
    const godot::Ref<godot::InputEventMouseButton> mouse = event;
    if (mouse.is_null() || !mouse->is_pressed()) {
        return;
    }
    if (mouse->get_button_index() == godot::MOUSE_BUTTON_RIGHT) {
        cancel();
    } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT) {
        click(mouse->get_position().x, mouse->get_position().y);
    } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_WHEEL_UP && layout_.openPile) {
        openPile(openPile_, layout_.openPile->firstRow - 1);
    } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_WHEEL_DOWN && layout_.openPile) {
        openPile(openPile_, layout_.openPile->firstRow + 1);
    }
}

void HasteTable::_unhandled_key_input(const godot::Ref<godot::InputEvent>& event) {
    const godot::Ref<godot::InputEventKey> key = event;
    if (key.is_null() || !key->is_pressed() || key->is_echo()) {
        return; // Held down, it would answer one prompt after the other.
    }
    if (key->get_keycode() == godot::KEY_SPACE) {
        interaction_.pressDefault(gameState_);
    } else if (key->get_keycode() == godot::KEY_ESCAPE) {
        cancel();
    }
    sendCommand();
    showInteraction();
}

// First what the player was doing, then the pile they had open.
void HasteTable::cancel() {
    if (interaction_.isIdle()) {
        openPile({});
    }
    interaction_.cancel();
    showInteraction();
}

void HasteTable::openPile(std::optional<Pile> pile, int firstRow) {
    openPile_ = pile;
    pileRow_ = firstRow;
    hasChanged_ = hasChanged_ || gameState_.hasSnapshot();
}

void HasteTable::click(float x, float y) {
    const std::vector<Rect> buttons = layoutButtons(layout_.promptArea, interaction_.buttons(gameState_).size());
    const auto button = std::ranges::find_if(buttons, [&](const Rect& rect) { return contains(rect, x, y); });
    if (button != buttons.end()) {
        interaction_.press(gameState_, static_cast<std::size_t>(button - buttons.begin()));
    } else if (clickDamage(x, y)) {
        // Nothing to send: the player goes on until OK.
    } else if (const auto place = std::ranges::find_if(
                   layout_.piles, [&](const PilePlace& pilePlace) { return pilePlace.cardCount > 0 && contains(pilePlace.area, x, y); });
               place != layout_.piles.end()) {
        openPile(openPile_ == place->pile ? std::nullopt : std::optional(place->pile));
    } else if (const std::int32_t cardId = cardAt(layout_, x, y); cardId != 0) {
        clickCard(cardId);
    } else if (layout_.openPile && contains(layout_.openPile->area, x, y)) {
        return; // between two cards
    } else {
        openPile({});
        for (const auto& [seat, player] : gameState_.playersBySeat()) {
            if (contains(panelOf(player), x, y)) {
                interaction_.clickPlayer(player.target_id);
            }
        }
    }
    sendCommand();
    showInteraction();
}

bool HasteTable::clickDamage(float x, float y) {
    std::optional<std::int32_t> targetId;
    Rect area;
    if (const auto placement = std::ranges::find(layout_.cards, cardAt(layout_, x, y), &CardPlacement::cardId);
        placement != layout_.cards.end()) {
        targetId = placement->cardId;
        area = layoutDamage(*placement);
    } else {
        for (const auto& [seat, player] : gameState_.playersBySeat()) {
            if (contains(panelOf(player), x, y)) {
                targetId = player.target_id;
                area = layoutDamage(panelOf(player));
            }
        }
    }
    if (!targetId || !interaction_.damageOn(*targetId)) {
        return false;
    }
    if (const int change = damageArrowAt(area, x, y); change != 0) {
        interaction_.changeDamage(*targetId, change);
    }
    return true;
}

void HasteTable::clickCard(std::int32_t cardId) {
    const bool wasChoosingTargets = interaction_.isChoosingTargets();
    interaction_.clickCard(gameState_, cardId);
    // A card played from the pile may need targets on the table, which is under it.
    if (!wasChoosingTargets && !interaction_.isIdle()) {
        openPile({});
    }
}

void HasteTable::sendCommand() {
    std::optional<protocol::CommandT> command = interaction_.takeCommand();
    if (!command) {
        return;
    }
    command->sequence = gameState_.sequence();
    openPile({});
#ifdef _WIN32
    if (pipeClient_) {
        pipeClient_->send(toFrame(*command));
        return;
    }
#endif
    interaction_.onRefused("This is a recording: nothing is sent.");
}

void HasteTable::showInteraction() {
    for (const auto& [cardId, cardView] : cardViews_) {
        const int timesChosen = interaction_.timesChosen(cardId);
        cardView->setTarget(
            interaction_.isLegalTarget(cardId), timesChosen > 0, timesChosen > 1 ? "x" + std::to_string(timesChosen) : "");
        cardView->setDamage(interaction_.damageOn(cardId));
        cardView->setWaiting(interaction_.isWaitingFor(cardId));
    }
    queue_redraw();
}

void HasteTable::showPictures() {
    for (const auto& [cardId, cardView] : cardViews_) {
        const protocol::CardT& card = gameState_.cardsById().at(cardId);
        const bool isBackUp = card.is_hidden || (card.is_face_down && card.zone == protocol::Zone::Battlefield);
        if (isBackUp) {
            cardView->setPicture(cardImages_.find(CardImages::CardBackId));
        } else if (card.catalog_id > 0) {
            cardView->setPicture(cardImages_.find(card.catalog_id));
        }
    }
}

void HasteTable::updatePreview(double delta) {
    const std::int32_t cardId = cardAt(layout_, mousePosition_.x, mousePosition_.y);
    if (cardId != hoveredCardId_) {
        for (const std::int32_t changedId : {hoveredCardId_, cardId}) {
            if (const auto view = cardViews_.find(changedId); view != cardViews_.end()) {
                view->second->setHovered(changedId == cardId);
            }
        }
        hoveredCardId_ = cardId;
        // Already looking at one, the player wants the next at once.
        hoverSeconds_ = preview_->is_visible() ? PreviewDelaySeconds : 0;
    }
    hoverSeconds_ += delta;

    const auto card = gameState_.cardsById().find(cardId);
    godot::Ref<godot::Texture2D> picture;
    if (card != gameState_.cardsById().end() && card->second.catalog_id > 0 && hoverSeconds_ >= PreviewDelaySeconds) {
        picture = cardImages_.find(card->second.catalog_id);
    }
    preview_->set_visible(picture.is_valid());
    if (picture.is_valid()) {
        const auto placement = std::ranges::find(layout_.cards, cardId, &CardPlacement::cardId);
        const float ratio = static_cast<float>(picture->get_width()) / static_cast<float>(picture->get_height());
        const Rect area = layoutPreview(*placement, ratio, get_size().x, get_size().y);
        preview_->set_texture(picture);
        preview_->set_position({area.x, area.y});
        preview_->set_size({area.width, area.height});
    }
}

void HasteTable::syncCards() {
    layout_ = layoutTable(gameState_, get_size().x, get_size().y, openPile_, pileRow_);
    if (!layout_.openPile) {
        openPile_.reset(); // its last card has left
    }
    pileBackground_->set_visible(layout_.openPile.has_value());
    if (gameState_.game().game_id != shownGameId_) {
        shownGameId_ = gameState_.game().game_id;
        cardImages_.trim();
    }

    playableCardIds_ = playableCardIds(gameState_);

    std::unordered_map<std::int32_t, CardView*> nextViews;
    int order = 0;
    for (const CardPlacement& placement : layout_.cards) {
        if (layout_.openPile && nextViews.size() == layout_.openPile->firstCard) {
            showOpenPile(order++);
        }
        const protocol::CardT& card = gameState_.cardsById().at(placement.cardId);
        CardView* cardView = nullptr;
        if (const auto known = cardViews_.find(placement.cardId); known != cardViews_.end()) {
            cardView = known->second;
        } else {
            cardView = memnew(CardView);
            if (const auto previous = cardViews_.find(card.source_id); previous != cardViews_.end()) {
                cardView->startFrom(*previous->second);
            }
            add_child(cardView);
        }
        cardView->setCard(card);
        cardView->setPlayable(playableCardIds_.contains(placement.cardId));
        cardView->moveTo(placement);
        move_child(cardView, order++);
        nextViews.emplace(placement.cardId, cardView);
    }

    for (const auto& [cardId, cardView] : cardViews_) {
        if (!nextViews.contains(cardId)) {
            cardView->queue_free();
        }
    }
    cardViews_ = std::move(nextViews);
    showPictures();
    showInteraction();
}

void HasteTable::showOpenPile(int childIndex) {
    const OpenPile& openPile = *layout_.openPile;
    move_child(pileBackground_, childIndex);
    pileBackground_->set_position({openPile.area.x, openPile.area.y});
    pileBackground_->set_size({openPile.area.width, openPile.area.height});

    const auto player = gameState_.playersBySeat().find(openPile.pile.seat);
    godot::String title = godot::vformat("%s of %s: %d", openPile.pile.isExile ? "Exile" : "Graveyard",
                                         player != gameState_.playersBySeat().end() ? toGodot(player->second.name) : godot::String("?"),
                                         static_cast<int>(openPile.cardCount));
    if (openPile.lastFirstRow > 0) {
        title += godot::vformat("      Row %d of %d, turn the wheel", openPile.firstRow + 1, openPile.lastFirstRow + 1);
    }
    pileTitle_->set_text(title);
}

void HasteTable::_notification(int what) {
    if (what == NOTIFICATION_RESIZED && is_node_ready()) {
        hasChanged_ = true;
    } else if (what == NOTIFICATION_MOUSE_EXIT) {
        mousePosition_ = {-1, -1};
    }
}

int HasteTable::shownClockSeconds(const protocol::PlayerT& player) const {
    const bool isRunning = gameState_.game().clock_seat == player.seat && gameState_.game().status == protocol::GameStatus::Started;
    return std::max(0, player.clock_seconds - (isRunning ? static_cast<int>(secondsSinceUpdate_) : 0));
}

void HasteTable::_draw() {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    draw_string(font, {layout_.stackArea.x, layout_.stackArea.y + 12}, status_, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 12, Grey);
    if (!gameState_.hasSnapshot()) {
        return;
    }

    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        drawPlayer(player, panelOf(player));
    }
    drawPiles();
    drawPrompt(layout_.promptArea);
}

// How many cards each pile has, above it. The color tells that one of them can be chosen or used.
void HasteTable::drawPiles() {
    for (const PilePlace& place : layout_.piles) {
        if (place.cardCount > 0) {
            godot::Color color = Grey;
            for (const auto& [cardId, card] : gameState_.cardsById()) {
                const bool isInPile = card.zone_seat == place.pile.seat
                    && card.zone == (place.pile.isExile ? protocol::Zone::Exile : protocol::Zone::Graveyard);
                if (isInPile && interaction_.isLegalTarget(cardId)) {
                    color = LegalTarget;
                    break;
                }
                if (isInPile && playableCardIds_.contains(cardId)) {
                    color = Accent;
                }
            }
            draw_string(get_theme_default_font(), {place.area.x, place.area.y + 12},
                        godot::vformat("%s %d", place.pile.isExile ? "Exile" : "Grave", static_cast<int>(place.cardCount)),
                        godot::HORIZONTAL_ALIGNMENT_LEFT, place.area.width, 13, color);
        }
    }
}

const Rect& HasteTable::panelOf(const protocol::PlayerT& player) const {
    const bool hasLocalPlayer =
        std::ranges::any_of(gameState_.playersBySeat(), [](const auto& entry) { return entry.second.is_local; });
    const bool isAtTheBottom = hasLocalPlayer ? player.is_local : player.seat == 1;
    return isAtTheBottom ? layout_.localPanel : layout_.opponentPanel;
}

void HasteTable::drawPlayer(const protocol::PlayerT& player, const Rect& area) {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    draw_rect(toGodot(area), PanelColor);
    if (gameState_.game().priority_seat == player.seat) {
        draw_rect(toGodot(area), Accent, false, 2);
    }
    const int timesChosen = interaction_.timesChosen(player.target_id);
    const std::optional<Interaction::Damage> damage = interaction_.damageOn(player.target_id);
    if (timesChosen > 1) {
        draw_string(font, {area.x + 10, area.y + area.height * 0.7F}, godot::vformat("x%d", timesChosen),
                    godot::HORIZONTAL_ALIGNMENT_RIGHT, area.width - 20, 24, ChosenTarget);
    }
    if (timesChosen > 0) {
        draw_rect(toGodot(area), ChosenTarget, false, 4);
    } else if (interaction_.isLegalTarget(player.target_id) || damage) {
        draw_rect(toGodot(area), LegalTarget, false, 4);
    }

    const float x = area.x + 10;
    const float textWidth = area.width - 20;
    const float line = area.height / 5;
    const int fontSize = static_cast<int>(std::min(line * 0.55F, textWidth / 11));
    const auto write = [&](int lineNumber, const godot::String& text, const godot::Color& color) {
        draw_string(font, {x, area.y + line * static_cast<float>(lineNumber) - line * 0.25F}, text, godot::HORIZONTAL_ALIGNMENT_LEFT,
                    textWidth, fontSize, color);
    };
    const int clockSeconds = shownClockSeconds(player);
    write(1, toGodot(player.name), gameState_.game().active_seat == player.seat ? Accent : White);
    write(2, godot::vformat("Life %d   %d:%02d", player.life, clockSeconds / 60, clockSeconds % 60), White);
    write(3, godot::vformat("Hand %d   Library %d", player.hand_count, player.library_count), Grey);
    write(4, godot::vformat("Graveyard %d", player.graveyard_count), Grey);

    godot::String mana;
    for (const auto& pool : player.mana) {
        mana += godot::vformat("%d %s  ", pool->amount, protocol::EnumNameColor(pool->color));
    }
    write(5, mana, Accent);
    if (damage) {
        drawDamage(*this, font, toGodot(layoutDamage(area)), *damage);
    }
}

void HasteTable::drawPrompt(const Rect& area) {
    const protocol::GameInfoT& game = gameState_.game();
    const godot::Ref<godot::Font> font = get_theme_default_font();
    draw_rect(toGodot(area), PanelColor);

    const float x = area.x + 10;
    const float textWidth = area.width - 20;
    draw_string(font, {x, area.y + 26}, godot::vformat("Turn %d   %s", game.turn, protocol::EnumNamePhase(game.phase)),
                godot::HORIZONTAL_ALIGNMENT_LEFT, textWidth, 16, Accent);
    draw_multiline_string(font, {x, area.y + 56}, toGodot(interaction_.text(gameState_)), godot::HORIZONTAL_ALIGNMENT_LEFT,
                          textWidth, 15, 10, White);

    const std::vector<Interaction::Button> buttons = interaction_.buttons(gameState_);
    const std::vector<Rect> buttonAreas = layoutButtons(area, buttons.size());
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        const Rect& buttonArea = buttonAreas[index];
        const godot::Color color = buttons[index].isDefault ? DefaultButtonColor : ButtonColor;
        draw_rect(toGodot(buttonArea), interaction_.isWaiting() ? color.darkened(0.5F) : color);
        // A mode is a whole sentence: two small lines of it.
        const bool isLong = buttons[index].text.size() > 28;
        draw_multiline_string(font, {buttonArea.x + 8, buttonArea.y + (isLong ? 16.0F : 25.0F)}, toGodot(buttons[index].text),
                              godot::HORIZONTAL_ALIGNMENT_LEFT, buttonArea.width - 16, isLong ? 12 : 15, 2, White);
    }
}

} // namespace haste
