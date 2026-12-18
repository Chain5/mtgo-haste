#include "haste_table.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/core/memory.hpp>
#include <stdexcept>

#include "core/frame_writer.h"
#include "core/playable.h"
#include "core/prompt_text.h"
#include "core/table_layout.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

const godot::Color White(0.95F, 0.95F, 0.95F);
const godot::Color Grey(0.65F, 0.68F, 0.72F);
const godot::Color Accent(0.45F, 0.85F, 0.95F);
const godot::Color LegalTarget(1, 0.75F, 0.25F);
const godot::Color ChosenTarget(0.4F, 0.95F, 0.45F);
constexpr float DragDistance = 8; // less is a click
const godot::Color ButtonColor(0.22F, 0.25F, 0.3F);
const godot::Color DefaultButtonColor(0.15F, 0.4F, 0.48F);
const godot::Color PanelColor(0.11F, 0.125F, 0.15F, 0.8F);
const godot::Color Dark(0.04F, 0.05F, 0.06F);
const godot::Color RedZone(0.8F, 0.13F, 0.11F);

constexpr std::array<const char*, 12> StepNames{"Untap", "Upkeep", "Draw", "First Main", "Begin Combat", "Attack",
                                                "Block", "Damage", "End Combat", "Second Main", "End", "Cleanup"};
constexpr std::array<const char*, 5> PileNames{"Graveyard", "Exile", "Revealed", "Command and effects", "Sideboard"};

// The entries of the menu that are not MTGO's. Those are numbered by their MenuKind.
enum ClientMenu { ViewSideboard = 100, ViewShortcuts, FullScreen, Close };

constexpr const char* Shortcuts =
    "1 / Space\tOK, pass\n"
    "2\tPass until somebody does something\n"
    "3\tYes\n"
    "4\tNo\n"
    "5\tClear all the automation\n"
    "6\tPass the turn\n"
    "7\tStack abilities automatically, on or off\n"
    "8\tPass when there is no possible play, on or off\n"
    "0\tPass until the next end step\n"
    "Ctrl (hold)\tKeep priority after this action\n"
    "Ctrl + Z\tUndo\n"
    "W (hold)\tA click on a card takes its mana\n"
    "Z or Q (hold)\tThe card under the mouse, as big as it can be\n"
    "Enter\tWrite in the chat\n"
    "Esc\tCancel\n"
    "F1\tThis list\n"
    "F11\tFull screen\n\n"
    "Right click on a card (hold): see it big.   On the table: the menu.\n"
    "Click a step: stop there, above in their turn, below in yours.   Right click: pass until there.";

godot::String toGodot(const std::string& text) {
    return godot::String::utf8(text.c_str());
}

godot::Rect2 toGodot(const Rect& rect) {
    return {rect.x, rect.y, rect.width, rect.height};
}

Rect withMargin(const Rect& rect, float margin) {
    return {rect.x + margin, rect.y + margin, rect.width - 2 * margin, rect.height - 2 * margin};
}

void drawGradient(godot::CanvasItem& canvas, const Rect& area, const godot::Color& top, const godot::Color& bottom) {
    godot::PackedVector2Array corners;
    corners.push_back({area.x, area.y});
    corners.push_back({area.x + area.width, area.y});
    corners.push_back({area.x + area.width, area.y + area.height});
    corners.push_back({area.x, area.y + area.height});
    godot::PackedColorArray colors;
    colors.push_back(top);
    colors.push_back(top);
    colors.push_back(bottom);
    colors.push_back(bottom);
    canvas.draw_polygon(corners, colors);
}

void drawBox(godot::CanvasItem& canvas, const Rect& area, const godot::Color& color, int cornerRadius, int borderWidth = 0,
             const godot::Color& borderColor = {}) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_corner_radius_all(cornerRadius);
    box->set_border_width_all(borderWidth);
    box->set_border_color(borderColor);
    canvas.draw_style_box(box, toGodot(area));
}

godot::Color withAlpha(const godot::Color& color, float alpha) {
    return {color.r, color.g, color.b, alpha};
}

} // namespace

void HasteTable::_ready() {
    if (godot::Engine::get_singleton()->is_editor_hint()) {
        set_process(false);
        return;
    }

    buildNodes();

    cardImages_.setFolder(godot::OS::get_singleton()->get_environment("LOCALAPPDATA").path_join("Haste/cards"));
    for (const godot::String& argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        if (argument.begins_with("--cards=")) {
            cardImages_.setFolder(argument.trim_prefix("--cards="));
        }
    }
    symbolImages_.setFolder(cardImages_.folder().path_join("symbols"));
    avatarImages_.setFolder(cardImages_.folder().path_join("avatars"));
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

void HasteTable::buildNodes() {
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

    chatPanel_ = memnew(ChatPanel);
    chatPanel_->onSend = [this](const std::string& text) {
        protocol::CommandT command;
        command.kind = protocol::CommandKind::Chat;
        command.text = text;
        send(command);
    };
    add_child(chatPanel_);

    choicePanel_ = memnew(ChoicePanel);
    choicePanel_->set_z_index(3);
    choicePanel_->onChoose = [this](int choice) {
        interaction_.choose(choice);
        sendCommand();
        showInteraction();
    };
    choicePanel_->onCancel = [this] { cancel(); };
    add_child(choicePanel_);

    sideboardPanel_ = memnew(SideboardPanel);
    sideboardPanel_->set_z_index(1); // under the preview
    sideboardPanel_->onSubmit = [this] {
        protocol::CommandT command = sideboard_.submit();
        send(command);
    };
    add_child(sideboardPanel_);

    menu_ = memnew(godot::PopupMenu);
    menu_->connect("id_pressed", callable_mp(this, &HasteTable::onMenuPressed));
    add_child(menu_);

    concedeDialog_ = memnew(godot::ConfirmationDialog);
    concedeDialog_->set_title("Concede");
    concedeDialog_->set_text("Do you want to concede this game?");
    concedeDialog_->set_ok_button_text("Concede the game");
    concedeDialog_->connect("confirmed", callable_mp(this, &HasteTable::sendMenu).bind(static_cast<int>(protocol::MenuKind::Concede)));
    add_child(concedeDialog_);

    shortcuts_ = memnew(godot::Label);
    shortcuts_->set_text(Shortcuts);
    godot::PackedFloat32Array tabStops;
    tabStops.push_back(130);
    shortcuts_->set_tab_stops(tabStops);
    shortcuts_->add_theme_font_size_override("font_size", 15);
    godot::Ref<godot::StyleBoxFlat> background;
    background.instantiate();
    background->set_bg_color({0.06F, 0.07F, 0.09F, 0.97F});
    background->set_border_color(withAlpha(Accent, 0.5F));
    background->set_border_width_all(1);
    background->set_corner_radius_all(8);
    background->set_content_margin_all(24);
    shortcuts_->add_theme_stylebox_override("normal", background);
    shortcuts_->set_anchors_and_offsets_preset(PRESET_CENTER);
    shortcuts_->set_z_index(3);
    shortcuts_->set_visible(false);
    add_child(shortcuts_);

    icons_ = loadIcons();

    fullScreenButton_ = memnew(godot::Button);
    fullScreenButton_->set_focus_mode(FOCUS_NONE);
    fullScreenButton_->set_flat(true);
    fullScreenButton_->add_theme_constant_override("icon_max_width", 18); // as big as the cross beside it
    fullScreenButton_->add_theme_color_override("icon_normal_color", Grey);
    fullScreenButton_->add_theme_color_override("icon_hover_color", Accent);
    fullScreenButton_->add_theme_color_override("icon_pressed_color", Accent);
    fullScreenButton_->set_anchors_preset(PRESET_TOP_RIGHT);
    fullScreenButton_->set_position({-76, 4});
    fullScreenButton_->set_size({36, 32});
    fullScreenButton_->set_z_index(3);
    fullScreenButton_->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(FullScreen)));
    add_child(fullScreenButton_);
    showWindowMode();

    godot::Button* closeButton = memnew(godot::Button);
    closeButton->set_text(godot::String::utf8("\u2715"));
    closeButton->set_tooltip_text("Close Haste. The game goes on in MTGO");
    closeButton->set_focus_mode(FOCUS_NONE); // the keys are for the game
    closeButton->set_flat(true);
    closeButton->add_theme_color_override("font_color", Grey);
    closeButton->add_theme_color_override("font_hover_color", RedZone);
    closeButton->set_anchors_preset(PRESET_TOP_RIGHT);
    closeButton->set_position({-40, 4});
    closeButton->set_size({36, 32});
    closeButton->set_z_index(3);
    closeButton->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(Close)));
    add_child(closeButton);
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
        hasChanged_ = true;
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
        choicePanel_->onNewPicture(cardImages_);
        showSideboard();
    }
    const bool hasNewSymbol = symbolImages_.advance(delta);
    if (hasNewSymbol) {
        chatPanel_->onNewSymbol();
        showLog();
    }
    if (avatarImages_.advance(delta) || hasNewSymbol) {
        queue_redraw();
    }
    if (sideboard_.isOpen()) {
        sideboard_.advance(delta);
        sideboardPanel_->showTime();
    }
    updatePreview();
}

void HasteTable::readPipe() {
    const Inbox::Content content = inbox_.take();
    if (content.isNewConnection) {
        frameReader_ = FrameReader();
        gameState_ = GameState();
        sideboard_.close();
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
        status_ = isSameVersion ? "" : "The agent in MTGO is of another version: restart MTGO";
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
        const std::string reason = refused->reason() != nullptr ? refused->reason()->str() : "MTGO refused it";
        if (sideboard_.isOpen()) {
            sideboard_.onRefused(reason);
        } else {
            interaction_.onRefused(reason);
        }
        hasChanged_ = true;
    } else if (const protocol::Sideboarding* sideboarding = envelope.message_as_Sideboarding()) {
        sideboard_.apply(*sideboarding);
        hasChanged_ = true;
    }
}

void HasteTable::_gui_input(const godot::Ref<godot::InputEvent>& event) {
    if (const godot::Ref<godot::InputEventMouseMotion> motion = event; motion.is_valid()) {
        mousePosition_ = motion->get_position();
        drag(mousePosition_);
        if (const std::optional<StepHalf> stepHalf = stepHalfAt(mousePosition_); stepHalf != hoveredStepHalf_) {
            hoveredStepHalf_ = stepHalf;
            queue_redraw();
        }
        return;
    }
    const godot::Ref<godot::InputEventMouseButton> mouse = event;
    if (mouse.is_null()) {
        return;
    }
    if (!mouse->is_pressed()) {
        if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT) {
            drop(mouse->get_position());
        }
        return;
    }
    chatPanel_->stopWriting();
    shortcuts_->set_visible(false);
    if (mouse->get_button_index() == godot::MOUSE_BUTTON_RIGHT) {
        rightClick(mouse->get_position());
    } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT) {
        if (!startDrag(mouse->get_position())) {
            click(mouse->get_position().x, mouse->get_position().y);
        }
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
    pressKey(**key);
    get_viewport()->set_input_as_handled();
}

// The keys are MTGO's own.
void HasteTable::pressKey(const godot::InputEventKey& key) {
    using protocol::MenuKind;
    using protocol::PassMode;
    const auto passDefault = [&](PassMode pass) {
        interaction_.pressDefault(gameState_);
        sendCommand(pass);
    };
    if (sideboard_.isOpen() && key.get_keycode() != godot::KEY_ENTER && key.get_keycode() != godot::KEY_F1 && key.get_keycode() != godot::KEY_F11) {
        return; // there is no game to play now
    }
    switch (key.get_keycode()) {
    case godot::KEY_1:
    case godot::KEY_SPACE:
        passDefault(PassMode::Once);
        break;
    case godot::KEY_2:
        passDefault(PassMode::UntilResponse);
        break;
    case godot::KEY_3:
    case godot::KEY_4:
        interaction_.pressNamed(gameState_, key.get_keycode() == godot::KEY_3 ? "Yes" : "No");
        sendCommand();
        break;
    case godot::KEY_5:
        sendMenu(static_cast<int>(MenuKind::ClearYields));
        break;
    case godot::KEY_6:
        if (interaction_.buttons(gameState_).empty()) {
            sendMenu(static_cast<int>(MenuKind::YieldThisTurn)); // nothing to answer now: from the next time on
        } else {
            passDefault(PassMode::ThisTurn);
        }
        break;
    case godot::KEY_7:
        sendMenu(static_cast<int>(MenuKind::StackAbilities));
        break;
    case godot::KEY_8:
        sendMenu(static_cast<int>(MenuKind::NoPossiblePlay));
        break;
    case godot::KEY_0:
        sendMenu(static_cast<int>(MenuKind::YieldUntilEndStep));
        break;
    case godot::KEY_Z:
        if (key.is_ctrl_pressed()) {
            sendMenu(static_cast<int>(MenuKind::Undo));
        }
        break;
    case godot::KEY_ENTER:
        chatPanel_->startWriting();
        break;
    case godot::KEY_ESCAPE:
        if (shortcuts_->is_visible()) {
            shortcuts_->set_visible(false);
        } else {
            cancel();
        }
        break;
    case godot::KEY_F1:
        shortcuts_->set_visible(!shortcuts_->is_visible());
        break;
    case godot::KEY_F11:
        toggleFullScreen();
        break;
    default:
        return;
    }
    showInteraction();
}

// First what the player was doing, then the pile they had open.
void HasteTable::cancel() {
    if (drag_) {
        drag_.reset();
        hasChanged_ = true; // the card goes back
        return;
    }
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
    } else if (const std::optional<StepHalf> stepHalf = stepHalfAt({x, y})) {
        sendStop(*stepHalf, false);
    } else if (const auto place = std::ranges::find_if(layout_.piles, [&](const PilePlace& pilePlace) {
                   return pilePlace.cardCount > 0 && (contains(pilePlace.icon, x, y) || contains(pilePlace.fan, x, y));
               });
               place != layout_.piles.end()) {
        openPile(openPile_ == place->pile ? std::nullopt : std::optional(place->pile));
    } else if (clickDamage(x, y)) {
        // Nothing to send: the player goes on until OK.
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

// On a card it only shows it big. Elsewhere it undoes what was begun or, with nothing begun, opens the menu.
void HasteTable::rightClick(const godot::Vector2& position) {
    const std::int32_t cardId = cardAt(layout_, position.x, position.y);
    if (cardId != 0 && !drag_) {
        return; // updatePreview shows it as long as the button is held
    }

    if (drag_ || !interaction_.isIdle()) {
        cancel();
    } else if (const std::optional<StepHalf> stepHalf = stepHalfAt(position)) {
        sendStop(*stepHalf, true);
    } else if (layout_.openPile) {
        cancel();
    } else if (gameState_.hasSnapshot()) {
        openMenu(position);
    }
}

void HasteTable::openMenu(const godot::Vector2& position) {
    using protocol::MenuKind;
    menu_->clear();
    menu_->reset_size();
    const auto add = [&](int id, const godot::String& text, int shortcut) {
        menu_->add_item(text, id);
        menu_->set_item_accelerator(-1, static_cast<godot::Key>(shortcut)); // only written: pressKey answers to it
    };
    const auto shortcutOf = [](MenuKind menuKind) -> int {
        switch (menuKind) {
        case MenuKind::Undo: return static_cast<int>(godot::KEY_Z) | static_cast<int>(godot::KEY_MASK_CTRL);
        case MenuKind::ClearYields: return godot::KEY_5;
        case MenuKind::YieldUntilEndStep: return godot::KEY_0;
        case MenuKind::YieldThisTurn: return godot::KEY_6;
        case MenuKind::StackAbilities: return godot::KEY_7;
        case MenuKind::NoPossiblePlay: return godot::KEY_8;
        default: return godot::KEY_NONE;
        }
    };
    for (const auto& entry : gameState_.game().menu) {
        add(static_cast<int>(entry->kind), toGodot(entry->name), shortcutOf(entry->kind));
        menu_->set_item_as_checkable(-1, entry->is_toggle);
        menu_->set_item_checked(-1, entry->is_on);
    }
    if (menu_->get_item_count() > 0) {
        menu_->add_separator();
    }
    if (std::ranges::any_of(layout_.piles, [](const PilePlace& place) { return place.pile.kind == PileKind::Sideboard && place.cardCount > 0; })) {
        add(ViewSideboard, "View Sideboard", godot::KEY_NONE);
    }
    add(ViewShortcuts, "Keyboard Shortcuts", godot::KEY_F1);
    add(FullScreen, "Full Screen", godot::KEY_F11);
    add(Close, "Close Haste", godot::KEY_NONE);
    menu_->popup({static_cast<int>(position.x), static_cast<int>(position.y), 0, 0});
}

void HasteTable::onMenuPressed(int id) {
    switch (id) {
    case ViewSideboard: {
        const auto place = std::ranges::find_if(layout_.piles, [](const PilePlace& pilePlace) {
            return pilePlace.pile.kind == PileKind::Sideboard && pilePlace.cardCount > 0;
        });
        if (place != layout_.piles.end()) {
            openPile(place->pile);
        }
        break;
    }
    case ViewShortcuts:
        shortcuts_->set_visible(true);
        break;
    case FullScreen:
        toggleFullScreen();
        break;
    case Close:
        get_tree()->quit();
        break;
    case static_cast<int>(protocol::MenuKind::Concede):
        concedeDialog_->popup_centered();
        concedeDialog_->get_cancel_button()->grab_focus(); // Space is OK all the time: it must not concede
        break;
    default:
        sendMenu(id);
        break;
    }
}

void HasteTable::showWindowMode() {
    const bool isFullScreen = godot::DisplayServer::get_singleton()->window_get_mode() == godot::DisplayServer::WINDOW_MODE_FULLSCREEN;
    fullScreenButton_->set_button_icon(icons_[static_cast<std::size_t>(isFullScreen ? Icon::Windowed : Icon::FullScreen)]);
    fullScreenButton_->set_tooltip_text(isFullScreen ? "Leave the full screen (F11)" : "Full screen (F11)");
}

void HasteTable::toggleFullScreen() {
    godot::DisplayServer* displayServer = godot::DisplayServer::get_singleton();
    const bool isFullScreen = displayServer->window_get_mode() == godot::DisplayServer::WINDOW_MODE_FULLSCREEN;
    displayServer->window_set_mode(isFullScreen ? godot::DisplayServer::WINDOW_MODE_MAXIMIZED : godot::DisplayServer::WINDOW_MODE_FULLSCREEN);
}

// Not while the player writes: there it is a letter.
bool HasteTable::isKeyHeld(godot::Key key) const {
    return !chatPanel_->isWriting() && !choicePanel_->isWriting() && godot::Input::get_singleton()->is_key_pressed(key);
}

std::optional<HasteTable::StepHalf> HasteTable::stepHalfAt(const godot::Vector2& position) const {
    const std::array<Rect, 12> steps = layoutSteps(layout_.stepBar);
    for (std::size_t index = 1; index + 1 < steps.size(); ++index) { // never in the untap and in the cleanup
        if (!layout_.openPile && contains(steps[index], position.x, position.y)) {
            return StepHalf{static_cast<protocol::Phase>(index + 1), position.y >= steps[index].y + steps[index].height / 2};
        }
    }
    return std::nullopt;
}

bool HasteTable::isOn(protocol::MenuKind menuKind) const {
    return std::ranges::any_of(gameState_.game().menu, [&](const auto& entry) { return entry->kind == menuKind && entry->is_on; });
}

godot::String HasteTable::_get_tooltip(const godot::Vector2& position) const {
    if (const std::optional<StepHalf> stepHalf = stepHalfAt(position)) {
        return godot::vformat(stepHalf->isMine ? "%s, your turn" : "%s, their turn", StepNames[static_cast<std::size_t>(stepHalf->phase) - 1])
            + "\nClick: stop here, or not\nRight click: pass until here";
    }
    for (const PilePlace& place : layout_.piles) {
        if (contains(place.icon, position.x, position.y)) {
            return PileNames[static_cast<std::size_t>(place.pile.kind)];
        }
    }
    return {};
}

bool HasteTable::startDrag(const godot::Vector2& position) {
    const auto placement = std::ranges::find(layout_.cards, cardAt(layout_, position.x, position.y), &CardPlacement::cardId);
    const bool isInHand = placement != layout_.cards.end() && contains(layout_.handArea, placement->x, placement->y)
        && !(layout_.openPile && contains(layout_.openPile->area, position.x, position.y));
    if (!isInHand || !interaction_.isIdle() || interaction_.isWaiting()) {
        return false;
    }
    drag_ = {*placement, position};
    return true;
}

void HasteTable::drag(const godot::Vector2& position) {
    if (!drag_ || (!drag_->hasMoved && position.distance_to(drag_->start) < DragDistance)) {
        return;
    }
    const bool hasJustMoved = !drag_->hasMoved;
    drag_->hasMoved = true;
    heldCard_ = drag_->placement;
    heldCard_->x += position.x - drag_->start.x;
    heldCard_->y += position.y - drag_->start.y;
    if (const auto view = cardViews_.find(heldCard_->cardId); view != cardViews_.end()) {
        view->second->dragTo(*heldCard_);
    }
    if (hasJustMoved) {
        queue_redraw(); // the battlefield shows that it takes the card
    }
}

void HasteTable::drop(const godot::Vector2& position) {
    if (!drag_) {
        return;
    }
    const bool isPlayed = !drag_->hasMoved || position.y < layout_.handArea.y;
    const std::int32_t cardId = drag_->placement.cardId;
    drag_.reset();
    if (isPlayed) {
        clickCard(cardId);
        sendCommand();
    } else {
        reorderHand(cardId, heldCard_->x);
    }
    showInteraction();
    hasChanged_ = true; // Back to the hand, unless it waits for MTGO where it is.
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

void HasteTable::clickCard(std::int32_t cardId, Interaction::Click click) {
    const bool wasChoosingTargets = interaction_.isChoosingTargets();
    const bool isForMana = click == Interaction::Click::Use && isKeyHeld(godot::KEY_W);
    interaction_.clickCard(gameState_, cardId, isForMana ? Interaction::Click::Mana : click);
    // A card played from the pile may need targets on the table, which is under it.
    if (!wasChoosingTargets && !interaction_.isIdle()) {
        openPile({});
    }
}

void HasteTable::reorderHand(std::int32_t cardId, float x) {
    handOrder_.clear();
    auto place = handOrder_.size();
    for (const CardPlacement& placement : layout_.cards) { // from left to right
        if (placement.cardId != cardId && contains(layout_.handArea, placement.x, placement.y)) {
            handOrder_.push_back(placement.cardId);
            if (placement.x < x) {
                place = handOrder_.size();
            }
        }
    }
    handOrder_.insert(handOrder_.begin() + static_cast<std::ptrdiff_t>(place), cardId);
}

void HasteTable::sendCommand(protocol::PassMode pass) {
    std::optional<protocol::CommandT> command = interaction_.takeCommand();
    if (!command) {
        return;
    }
    command->pass = command->card_id == 0 ? pass : protocol::PassMode::Once;
    command->holds_priority = isKeyHeld(godot::KEY_CTRL);
    openPile({});
    send(*command);
}

void HasteTable::send(protocol::CommandT& command) {
    command.sequence = gameState_.sequence();
#ifdef _WIN32
    if (pipeClient_) {
        pipeClient_->send(toFrame(command));
        return;
    }
#endif
    interaction_.onRefused("This is a recording: nothing is sent.");
    showInteraction();
}

void HasteTable::sendMenu(int menuKind) {
    protocol::CommandT command;
    command.kind = protocol::CommandKind::Menu;
    command.menu = static_cast<protocol::MenuKind>(menuKind);
    send(command);
}

void HasteTable::sendStop(const StepHalf& stepHalf, bool isYield) {
    protocol::CommandT command;
    command.kind = protocol::CommandKind::Stop;
    command.phase = stepHalf.phase;
    command.is_mine = stepHalf.isMine;
    command.is_yield = isYield;
    send(command);
}

void HasteTable::showInteraction() {
    for (const auto& [cardId, cardView] : cardViews_) {
        const int timesChosen = interaction_.timesChosen(cardId);
        const int order = interaction_.orderOf(cardId);
        cardView->setTarget(interaction_.isLegalTarget(cardId) || order > 0, timesChosen > 0,
                            order > 0       ? "#" + std::to_string(order)
                            : timesChosen > 1 ? "x" + std::to_string(timesChosen)
                                              : "");
        cardView->setDamage(interaction_.damageOn(cardId));
        cardView->setWaiting(interaction_.isWaitingFor(cardId));
    }
    choicePanel_->showAction(interaction_.listedChoice(), gameState_, cardImages_);
    queue_redraw();
}

void HasteTable::showPictures() {
    for (const auto& [cardId, cardView] : cardViews_) {
        const protocol::CardT& card = gameState_.cardsById().at(cardId);
        const bool isBackUp = card.is_hidden || (card.is_face_down && card.zone == protocol::Zone::Battlefield);
        if (isBackUp) {
            cardView->setPicture(cardImages_.find(CardImages::CardBackId));
        } else if (card.catalog_id > 0) {
            cardView->setPicture(pictureOf(card));
        }
    }
}

godot::Ref<godot::Texture2D> HasteTable::pictureOf(const protocol::CardT& card) {
    godot::Ref<godot::Texture2D> picture;
    if (card.picture_id != 0) {
        picture = cardImages_.find(card.picture_id);
    }
    return picture.is_valid() ? picture : cardImages_.find(card.catalog_id);
}

void HasteTable::showSideboard() {
    const auto localPlayer = std::ranges::find_if(gameState_.playersBySeat(), [](const auto& entry) { return entry.second.is_local; });
    const auto& winners = gameState_.game().winner_seats;
    const bool isLocalWinner = localPlayer != gameState_.playersBySeat().end() && std::ranges::find(winners, localPlayer->first) != winners.end();
    const godot::String title = winners.empty() ? "Change your deck"
        : isLocalWinner ? "You won the game. Change your deck for the next one" : "You lost the game. Change your deck for the next one";
    sideboardPanel_->show(sideboard_, cardImages_, title);
}

void HasteTable::updatePreview() {
    const std::int32_t cardId = sideboard_.isOpen() ? 0 : isDragging() ? heldCard_->cardId : cardAt(layout_, mousePosition_.x, mousePosition_.y);
    if (cardId != hoveredCardId_) {
        for (const std::int32_t changedId : {hoveredCardId_, cardId}) {
            if (const auto view = cardViews_.find(changedId); view != cardViews_.end()) {
                view->second->setHovered(changedId == cardId);
            }
        }
        hoveredCardId_ = cardId;
    }
    const bool isZooming = isKeyHeld(godot::KEY_Z) || isKeyHeld(godot::KEY_Q);
    const bool isShown = isZooming || godot::Input::get_singleton()->is_mouse_button_pressed(godot::MOUSE_BUTTON_RIGHT);
    const auto card = gameState_.cardsById().find(cardId);
    const std::int32_t catalogId = card != gameState_.cardsById().end() ? card->second.catalog_id : sideboardPanel_->hoveredCatalogId();
    godot::Ref<godot::Texture2D> picture;
    if (isShown && !isDragging() && catalogId > 0) {
        picture = card != gameState_.cardsById().end() ? pictureOf(card->second) : cardImages_.find(catalogId);
    }
    preview_->set_visible(picture.is_valid());
    if (picture.is_valid()) {
        const auto known = std::ranges::find(layout_.cards, cardId, &CardPlacement::cardId);
        const godot::Vector2 mouse = get_local_mouse_position();
        const CardPlacement placement = known != layout_.cards.end() ? *known : CardPlacement{0, mouse.x, mouse.y, 40, 40};
        const float ratio = static_cast<float>(picture->get_width()) / static_cast<float>(picture->get_height());
        const Rect area = layoutPreview(placement, ratio, get_size().x, get_size().y, isZooming ? 0.85F : 0.45F);
        preview_->set_texture(picture);
        preview_->set_position({area.x, area.y});
        preview_->set_size({area.width, area.height});
    }
}

void HasteTable::syncCards() {
    // A new game: the order of the old hand means nothing
    if (gameState_.game().game_id != shownGameId_) {
        shownGameId_ = gameState_.game().game_id;
        cardImages_.trim();
        handOrder_.clear();
    }
    layout_ = layoutTable(gameState_, get_size().x, get_size().y, openPile_, pileRow_, handOrder_);
    const Rect& chatArea = layout_.chatArea;
    chatPanel_->set_position({chatArea.x, chatArea.y});
    chatPanel_->set_size({chatArea.width, chatArea.height});
    const Rect& field = layout_.opponentField;
    choicePanel_->set_position({field.x + field.width * 0.2F, get_size().y * 0.12F});
    choicePanel_->set_size({field.width * 0.6F, 0}); // a number needs no more; for a list, see ChoicePanel
    sideboardPanel_->set_position({0, 0});
    sideboardPanel_->set_size({chatArea.x, get_size().y});
    showSideboard();
    showLog();
    if (!layout_.openPile) {
        openPile_.reset(); // its last card has left
    }
    pileBackground_->set_visible(layout_.openPile.has_value());

    playableCardIds_ = playableCardIds(gameState_);

    if (drag_ && !gameState_.cardsById().contains(drag_->placement.cardId)) {
        drag_.reset();
    }
    if (heldCard_ && !isDragging() && !interaction_.isWaitingFor(heldCard_->cardId)) {
        heldCard_.reset();
    }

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
        cardView->moveTo(heldCard_ && heldCard_->cardId == placement.cardId ? *heldCard_ : placement);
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
    godot::String title = godot::vformat("%s of %s: %d", PileNames[static_cast<std::size_t>(openPile.pile.kind)],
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
        showWindowMode(); // F11, the menu or the button: the window changes size each time
    } else if (what == NOTIFICATION_MOUSE_EXIT) {
        mousePosition_ = {-1, -1};
        hoveredStepHalf_.reset();
        queue_redraw();
    }
}

int HasteTable::shownClockSeconds(const protocol::PlayerT& player) const {
    const bool isRunning = gameState_.game().clock_seat == player.seat && gameState_.game().status == protocol::GameStatus::Started;
    return std::max(0, player.clock_seconds - (isRunning ? static_cast<int>(secondsSinceUpdate_) : 0));
}

void HasteTable::_draw() {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    chatPanel_->set_visible(gameState_.hasSnapshot());
    if (!gameState_.hasSnapshot()) {
        draw_string(font, {0, get_size().y / 2}, status_, godot::HORIZONTAL_ALIGNMENT_CENTER, get_size().x, 20, Grey);
        return;
    }

    drawFields();
    drawStepBar();
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        drawPlayer(player, panelOf(player));
    }
    drawPileIcons();
    drawPrompt(layout_.promptArea);
    if (isDragging()) {
        drawBox(*this, withMargin(layout_.localField, 4), withAlpha(Accent, 0.07F), 6, 2, withAlpha(Accent, 0.5F));
    }
}

void HasteTable::drawText(const std::string& text, const Rect& area, int fontSize, int maxLines, const godot::Color& color) {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    const float lineHeight = font->get_height(fontSize);
    const float symbolSize = static_cast<float>(fontSize) * 1.1F;
    const float ascent = font->get_ascent(fontSize);
    float x = 0;
    int line = 0;
    for (const TextPiece& piece : splitText(text)) {
        const godot::String word = toGodot(piece.text);
        const godot::Ref<godot::Texture2D> picture = piece.symbolId != 0 ? symbolImages_.find(piece.symbolId) : nullptr;
        const float width = picture.is_valid() ? symbolSize + 2 : font->get_string_size(word, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x;
        // The spaces at its end may stick out.
        const float inkWidth = picture.is_valid()
            ? width : font->get_string_size(word.strip_edges(false, true), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x;
        if (piece.text == "\n" || (x > 0 && x + inkWidth > area.width)) {
            x = 0;
            ++line;
        }
        if (line >= maxLines) {
            return;
        }
        if (piece.text == "\n") {
            continue;
        }
        const float top = area.y + static_cast<float>(line) * lineHeight;
        if (picture.is_valid()) {
            draw_texture_rect(picture, {area.x + x, top + (lineHeight - symbolSize) / 2, symbolSize, symbolSize}, false);
        } else {
            draw_string(font, {area.x + x, top + ascent}, word, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize, color);
        }
        x += width;
    }
}

// The half of who is playing the turn is lit, from the steps outwards. In combat the red zone is on top of it.
void HasteTable::drawFields() {
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        const bool isAtTheBottom = &panelOf(player) == &layout_.localPanel;
        const Rect& field = isAtTheBottom ? layout_.localField : layout_.opponentField;
        const bool isActive = gameState_.game().active_seat == seat;
        const godot::Color near = isActive ? withAlpha(Accent, 0.16F) : godot::Color(1, 1, 1, 0.02F);
        const godot::Color far = isActive ? withAlpha(Accent, 0.03F) : godot::Color(1, 1, 1, 0.02F);
        drawGradient(*this, field, isAtTheBottom ? near : far, isAtTheBottom ? far : near);
    }
    if (const Rect& zone = layout_.redZone; zone.height > 0) {
        const float half = zone.height / 2;
        drawGradient(*this, {zone.x, zone.y, zone.width, half}, withAlpha(RedZone, 0.22F), withAlpha(RedZone, 0.6F));
        drawGradient(*this, {zone.x, zone.y + half, zone.width, half}, withAlpha(RedZone, 0.6F), withAlpha(RedZone, 0.22F));
        for (const float y : {zone.y, zone.y + zone.height}) {
            draw_line({zone.x, y}, {zone.x + zone.width, y}, withAlpha(RedZone, 0.9F), 2);
        }
    }
}

// In every step two triangles: above, where the player stops in the opponent's turn; below, in their own.
void HasteTable::drawStepBar() {
    const protocol::GameInfoT& game = gameState_.game();
    const godot::Ref<godot::Font> font = get_theme_default_font();
    drawBox(*this, layout_.stepBar, {0.07F, 0.08F, 0.1F, 0.95F}, 4);
    const std::array<Rect, 12> steps = layoutSteps(layout_.stepBar);
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const Rect& step = steps[index];
        const auto phase = static_cast<protocol::Phase>(index + 1);
        const bool isCurrent = game.phase == phase;
        if (isCurrent) {
            drawBox(*this, {step.x + 1, step.y + step.height * 0.24F, step.width - 2, step.height * 0.52F}, Accent, 4);
        }
        const int fontSize = static_cast<int>(step.height * 0.33F);
        draw_string(font, {step.x, step.y + step.height / 2 + static_cast<float>(fontSize) * 0.36F}, StepNames[index],
                    godot::HORIZONTAL_ALIGNMENT_CENTER, step.width, fontSize, isCurrent ? Dark : Grey);

        const auto stop = std::ranges::find_if(game.stops, [&](const auto& candidate) { return candidate->phase == phase; });
        if (stop == game.stops.end() || !stepHalfAt({step.x + 1, step.y + 1})) {
            continue;
        }
        for (const bool isMine : {false, true}) {
            const bool isSet = isMine ? (*stop)->is_set_on_mine : (*stop)->is_set_on_theirs;
            const bool isYield = isMine ? (*stop)->is_yield_to_mine : (*stop)->is_yield_to_theirs;
            const bool isHovered = hoveredStepHalf_ == StepHalf{phase, isMine};
            const godot::Color color = isYield ? ChosenTarget : isSet ? LegalTarget : godot::Color(1, 1, 1, isHovered ? 0.5F : 0.1F);
            const float middle = step.x + step.width / 2;
            const float size = step.height * 0.15F;
            const float tip = isMine ? step.y + step.height * 0.8F : step.y + step.height * 0.2F;
            const float base = isMine ? tip + size : tip - size;
            godot::PackedVector2Array triangle;
            triangle.push_back({middle, tip});
            triangle.push_back({middle + size * 1.3F, base});
            triangle.push_back({middle - size * 1.3F, base});
            draw_colored_polygon(triangle, color);
        }
    }
}

void HasteTable::drawIconCount(Icon icon, int count, const Rect& area, const godot::Color& color) {
    const float size = area.height * 0.72F;
    const int fontSize = static_cast<int>(area.height * 0.5F);
    const godot::String text = godot::String::num_int64(count);
    const float textWidth = get_theme_default_font()->get_string_size(text, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x;
    const float x = area.x + (area.width - size - 3 - textWidth) / 2;
    draw_texture_rect(icons_[static_cast<std::size_t>(icon)], {x, area.y + (area.height - size) / 2, size, size}, false, color);
    draw_string(get_theme_default_font(), {x + size + 3, area.y + area.height / 2 + static_cast<float>(fontSize) * 0.36F}, text,
                godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize, color);
}

// The color tells that one of the cards of a pile can be chosen or used.
void HasteTable::drawPileIcons() {
    for (const PilePlace& place : layout_.piles) {
        if (place.icon.width == 0) {
            continue;
        }
        godot::Color color = place.cardCount > 0 ? White : withAlpha(Grey, 0.35F);
        for (const auto& [cardId, card] : gameState_.cardsById()) {
            const bool isInPile = card.zone_seat == place.pile.seat
                && ((place.pile.kind == PileKind::Graveyard && card.zone == protocol::Zone::Graveyard)
                    || (place.pile.kind == PileKind::Exile && card.zone == protocol::Zone::Exile));
            if (isInPile && interaction_.isLegalTarget(cardId)) {
                color = LegalTarget;
                break;
            }
            if (isInPile && playableCardIds_.contains(cardId)) {
                color = Accent;
            }
        }
        if (openPile_ == place.pile) {
            drawBox(*this, withMargin(place.icon, 2), withAlpha(Accent, 0.2F), 4);
        }
        drawIconCount(static_cast<Icon>(place.pile.kind), static_cast<int>(place.cardCount), place.icon, color);
    }
}

void HasteTable::showLog() {
    const auto localPlayer = std::ranges::find_if(gameState_.playersBySeat(), [](const auto& entry) { return entry.second.is_local; });
    chatPanel_->showLines(
        gameState_.chatLines(), localPlayer != gameState_.playersBySeat().end() ? localPlayer->second.name : "", symbolImages_);
}

const Rect& HasteTable::panelOf(const protocol::PlayerT& player) const {
    const bool hasLocalPlayer =
        std::ranges::any_of(gameState_.playersBySeat(), [](const auto& entry) { return entry.second.is_local; });
    const bool isAtTheBottom = hasLocalPlayer ? player.is_local : player.seat == 1;
    return isAtTheBottom ? layout_.localPanel : layout_.opponentPanel;
}

void HasteTable::drawPlayer(const protocol::PlayerT& player, const Rect& area) {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    const PanelLayout panel = layoutPanel(area);
    const bool isActive = gameState_.game().active_seat == player.seat;
    drawBox(*this, area, PanelColor, 6);

    // Whose clock runs is who has to act.
    const int clockSeconds = shownClockSeconds(player);
    const bool isClockRunning = gameState_.game().clock_seat == player.seat;
    const Rect clock = withMargin({panel.counts.x, panel.counts.y, panel.counts.width * 0.36F, panel.counts.height}, 3);
    const int clockFontSize = static_cast<int>(clock.height * 0.72F);
    drawBox(*this, clock, isClockRunning ? Accent : godot::Color(0, 0, 0, 0.35F), 4);
    draw_string(font, {clock.x, clock.y + clock.height / 2 + static_cast<float>(clockFontSize) * 0.36F},
                godot::vformat("%d:%02d", clockSeconds / 60, clockSeconds % 60), godot::HORIZONTAL_ALIGNMENT_CENTER, clock.width, clockFontSize,
                isClockRunning ? Dark : Grey);
    const float countWidth = panel.counts.width * 0.32F;
    drawIconCount(Icon::Library, player.library_count, {panel.counts.x + panel.counts.width - 2 * countWidth, panel.counts.y, countWidth, panel.counts.height}, Grey);
    drawIconCount(Icon::Hand, player.hand_count, {panel.counts.x + panel.counts.width - countWidth, panel.counts.y, countWidth, panel.counts.height}, Grey);

    const Rect& avatar = panel.avatar;
    const float unit = avatar.height / 100;
    godot::Ref<godot::Texture2D> picture = avatarImages_.find(player.avatar_id);
    if (picture.is_null()) {
        picture = avatarImages_.find(0); // of who has none
    }
    if (picture.is_valid()) {
        // As wide or as tall as the area: what is too much is cut away, half on each side.
        const godot::Vector2 size = picture->get_size();
        const float scale = std::max(avatar.width / size.x, avatar.height / size.y);
        const godot::Vector2 shown(avatar.width / scale, avatar.height / scale);
        draw_texture_rect_region(picture, toGodot(avatar), {(size - shown) / 2, shown});
    } else {
        drawGradient(*this, avatar, {0.2F, 0.23F, 0.28F}, {0.12F, 0.14F, 0.17F});
    }
    drawGradient(*this, {avatar.x, avatar.y, avatar.width, 28 * unit}, {0, 0, 0, 0.75F}, {0, 0, 0, 0});
    drawGradient(*this, {avatar.x, avatar.y + 55 * unit, avatar.width, 45 * unit}, {0, 0, 0, 0}, {0, 0, 0, 0.7F});

    const int nameSize = static_cast<int>(11 * unit);
    draw_string(font, {avatar.x + 8, avatar.y + 14 * unit}, toGodot(player.name), godot::HORIZONTAL_ALIGNMENT_LEFT, avatar.width - 16, nameSize,
                isActive ? Accent : White);
    const int lifeSize = static_cast<int>(36 * unit);
    const godot::Vector2 lifePosition(avatar.x + avatar.width / 2, avatar.y + 94 * unit);
    const godot::String life = godot::String::num_int64(player.life);
    draw_string_outline(font, lifePosition, life, godot::HORIZONTAL_ALIGNMENT_RIGHT, avatar.width / 2 - 8, lifeSize, 6, {0, 0, 0, 0.9F});
    draw_string(font, lifePosition, life, godot::HORIZONTAL_ALIGNMENT_RIGHT, avatar.width / 2 - 8, lifeSize,
                player.life <= 5 ? godot::Color(1, 0.42F, 0.36F) : White);

    std::string marks; // what is not always there
    if (player.poison > 0) {
        marks += "Poison " + std::to_string(player.poison) + "\n";
    }
    if (player.energy > 0) {
        marks += "Energy " + std::to_string(player.energy) + "\n";
    }
    if (player.dungeons_completed > 0) {
        marks += "Dungeons " + std::to_string(player.dungeons_completed) + "\n";
    }
    drawText(marks, {avatar.x + 8, avatar.y + 20 * unit, avatar.width - 16, 0}, nameSize, 2, White);
    std::string mana;
    for (const auto& pool : player.mana) {
        mana += std::to_string(pool->amount) + "{" + "?WUBRGC"[static_cast<std::size_t>(pool->color)] + "}  "; // in the order of Color
    }
    drawText(mana, {avatar.x + 8, avatar.y + 70 * unit, avatar.width * 0.55F, 0}, static_cast<int>(12 * unit), 2, White);

    const int timesChosen = interaction_.timesChosen(player.target_id);
    const std::optional<Interaction::Damage> damage = interaction_.damageOn(player.target_id);
    if (timesChosen > 1) {
        draw_string(font, {avatar.x + 10, avatar.y + 60 * unit}, godot::vformat("x%d", timesChosen), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 24, ChosenTarget);
    }
    if (timesChosen > 0) {
        draw_rect(toGodot(avatar), ChosenTarget, false, 4);
    } else if (interaction_.isLegalTarget(player.target_id) || damage) {
        draw_rect(toGodot(avatar), LegalTarget, false, 4);
    } else if (isActive) {
        draw_rect(toGodot(withMargin(avatar, -2)), withAlpha(Accent, 0.3F), false, 5);
        draw_rect(toGodot(avatar), Accent, false, 2);
    }
    if (damage) {
        drawDamage(*this, font, toGodot(layoutDamage(area)), *damage);
    }
}

void HasteTable::drawPrompt(const Rect& area) {
    const protocol::GameInfoT& game = gameState_.game();
    const godot::Ref<godot::Font> font = get_theme_default_font();
    drawBox(*this, area, PanelColor, 6);

    const float x = area.x + 10;
    const float textWidth = area.width - 20;
    const auto activePlayer = gameState_.playersBySeat().find(game.active_seat);
    draw_string(font, {x, area.y + 24},
                godot::vformat("Turn %d: %s", game.turn, activePlayer != gameState_.playersBySeat().end() ? toGodot(activePlayer->second.name) : ""),
                godot::HORIZONTAL_ALIGNMENT_LEFT, textWidth, 15, Accent);
    // What MTGO will do by itself: otherwise a step that passes looks like a mistake.
    const bool isYielding = std::ranges::any_of(game.stops, [](const auto& stop) { return stop->is_yield_to_mine || stop->is_yield_to_theirs; });
    const godot::String automation = isOn(protocol::MenuKind::YieldThisTurn) ? "Passing the whole turn (5 clears)"
        : isYielding ? "Passing until the marked step (5 clears)"
        : isOn(protocol::MenuKind::NoPossiblePlay) ? "Passing when there is no play (8)"
        : status_;
    draw_string(font, {x, area.y + 42}, automation, godot::HORIZONTAL_ALIGNMENT_LEFT, textWidth, 12, LegalTarget);
    drawText(interaction_.text(gameState_), {x, area.y + 52, textWidth, area.height}, 15, 10, White);

    const std::vector<Interaction::Button> buttons = interaction_.buttons(gameState_);
    const std::vector<Rect> buttonAreas = layoutButtons(area, buttons.size());
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        const Rect& buttonArea = buttonAreas[index];
        const godot::Color color = buttons[index].isDefault ? DefaultButtonColor : ButtonColor;
        draw_rect(toGodot(buttonArea), interaction_.isWaiting() ? color.darkened(0.5F) : color);
        // A mode is a whole sentence: two small lines of it.
        const bool isLong = buttons[index].text.size() > 28;
        const int fontSize = isLong ? 12 : 15;
        const float textHeight = font->get_height(fontSize) * (isLong ? 2.0F : 1.0F);
        drawText(buttons[index].text, {buttonArea.x + 8, buttonArea.y + (buttonArea.height - textHeight) / 2, buttonArea.width - 16, 0},
                 fontSize, isLong ? 2 : 1, White);
    }
}

} // namespace haste
