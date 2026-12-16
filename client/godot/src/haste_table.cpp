#include "haste_table.h"

#include <algorithm>
#include <cmath>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/core/memory.hpp>
#include <stdexcept>

#include "core/frame_writer.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

const godot::Color White(0.95F, 0.95F, 0.95F);
const godot::Color Grey(0.65F, 0.68F, 0.72F);
const godot::Color Accent(0.45F, 0.85F, 0.95F);
const godot::Color LegalTarget(1, 0.75F, 0.25F);
const godot::Color ChosenTarget(0.4F, 0.95F, 0.45F);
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
    interaction_.advance(delta);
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
        secondsSinceUpdate_ = 0;
        syncCards();
    } else if (gameState_.game().clock_seat != 0 && std::floor(secondsSinceUpdate_) != lastSecond) {
        queue_redraw(); // only for the clock
    }
}

void HasteTable::readPipe() {
    const Inbox::Content content = inbox_.take();
    if (content.isNewConnection) {
        frameReader_ = FrameReader();
        gameState_ = GameState();
        interaction_.onTableChanged();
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
            // A clock or a life total alone does not change what the player can do.
            if (update->is_snapshot() || update->game() != nullptr || (update->cards() != nullptr && !update->cards()->empty())
                || (update->removed_card_ids() != nullptr && !update->removed_card_ids()->empty())) {
                interaction_.onTableChanged();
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
    const godot::Ref<godot::InputEventMouseButton> mouse = event;
    if (mouse.is_null() || !mouse->is_pressed()) {
        return;
    }
    if (mouse->get_button_index() == godot::MOUSE_BUTTON_RIGHT) {
        interaction_.cancel();
        showInteraction();
    } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT) {
        click(mouse->get_position().x, mouse->get_position().y);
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
        interaction_.cancel();
    }
    sendCommand();
    showInteraction();
}

void HasteTable::click(float x, float y) {
    const std::vector<Rect> buttons = layoutButtons(layout_.promptArea, interaction_.buttons(gameState_).size());
    const auto button = std::ranges::find_if(buttons, [&](const Rect& rect) { return contains(rect, x, y); });
    if (button != buttons.end()) {
        interaction_.press(gameState_, static_cast<std::size_t>(button - buttons.begin()));
    } else if (const std::int32_t cardId = cardAt(layout_, x, y); cardId != 0) {
        interaction_.clickCard(gameState_, cardId);
    } else {
        for (const auto& [seat, player] : gameState_.playersBySeat()) {
            if (contains(panelOf(player), x, y)) {
                interaction_.clickPlayer(player.target_id);
            }
        }
    }
    sendCommand();
    showInteraction();
}

void HasteTable::sendCommand() {
    std::optional<protocol::CommandT> command = interaction_.takeCommand();
    if (!command) {
        return;
    }
    command->sequence = gameState_.sequence();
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
        cardView->setTarget(interaction_.isLegalTarget(cardId), interaction_.timesChosen(cardId));
    }
    queue_redraw();
}

void HasteTable::syncCards() {
    layout_ = layoutTable(gameState_, get_size().x, get_size().y);

    std::unordered_map<std::int32_t, CardView*> nextViews;
    int order = 0;
    for (const CardPlacement& placement : layout_.cards) {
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
    showInteraction();
}

void HasteTable::_notification(int what) {
    if (what == NOTIFICATION_RESIZED && is_node_ready()) {
        hasChanged_ = true;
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
    drawPrompt(layout_.promptArea);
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
    if (timesChosen > 0) {
        draw_rect(toGodot(area), ChosenTarget, false, 4);
        draw_string(font, {area.x + 10, area.y + area.height * 0.7F}, godot::vformat("x%d", timesChosen),
                    godot::HORIZONTAL_ALIGNMENT_RIGHT, area.width - 20, 24, ChosenTarget);
    } else if (interaction_.isLegalTarget(player.target_id)) {
        draw_rect(toGodot(area), LegalTarget, false, 4);
    }

    const float x = area.x + 10;
    const float textWidth = area.width - 20;
    const float line = area.height / 5;
    const int fontSize = static_cast<int>(line * 0.55F);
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
        draw_rect(toGodot(buttonArea), buttons[index].isDefault ? DefaultButtonColor : ButtonColor);
        // A mode is a whole sentence: two small lines of it.
        const bool isLong = buttons[index].text.size() > 28;
        draw_multiline_string(font, {buttonArea.x + 8, buttonArea.y + (isLong ? 16.0F : 25.0F)}, toGodot(buttons[index].text),
                              godot::HORIZONTAL_ALIGNMENT_LEFT, buttonArea.width - 16, isLong ? 12 : 15, 2, White);
    }
}

} // namespace haste
