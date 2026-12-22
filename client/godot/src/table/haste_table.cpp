#include "table/haste_table.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <utility>

#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/core/memory.hpp>

#include "common/draw_utils.h"
#include "common/theme.h"
#include "core/game/attack_all.h"
#include "core/game/playable.h"
#include "core/layout/table_layout.h"
#include "core/stream/frame_writer.h"
#include "table/player_panel.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

using namespace theme;

constexpr float DragDistance = 8; // a shorter move is a click

constexpr std::array<const char*, 5> PileNames{"Graveyard", "Exile", "Revealed", "Command and effects", "Sideboard"};

// Menu entries that are Haste's own. MTGO's entries use their MenuKind as id, which stays below 100.
enum ClientMenu {
    ViewSideboard = 100, ViewShortcuts, FullScreen, Close, OpenMenu, OpenChatMenu,
    // The settings, in this order: onMenuPressed saves them when the id falls in this range.
    RedZoneOpen, StepBarShown, Animations, RestoreDefaults, HideChat, HideLog, IgnoreChat
};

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

godot::Ref<godot::StyleBoxFlat> toolbarButtonBox(const godot::Color& color) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_border_width_all(1);
    box->set_border_color(ToolbarButtonBorder);
    box->set_corner_radius_all(3);
    box->set_content_margin_all(6);
    return box;
}

godot::Ref<godot::Font> makeSerifFont() {
    godot::Ref<godot::SystemFont> serif;
    serif.instantiate();
    godot::PackedStringArray names; // Georgia is MTGO's font on Windows; the others are fallbacks elsewhere
    for (const char* name : {"Georgia", "Times New Roman", "DejaVu Serif", "serif"}) {
        names.push_back(name);
    }
    serif->set_font_names(names);
    serif->set_font_weight(700);
    return serif;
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
    loadStones();
    for (const godot::String& argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        if (argument.begins_with("--replay=")) {
            startReplay(argument.trim_prefix("--replay="));
            return;
        }
    }
#ifdef _WIN32
    try {
        pipeClient_ = std::make_unique<PipeClient>(inbox_);
        status_ = "Waiting for MTGO";
    } catch (const std::system_error& error) {
        status_ = godot::String("Cannot start the pipe to MTGO: ") + error.what();
    }
#else
    status_ = "MTGO runs only on Windows. Here, start with: -- --replay=<file.frames>";
#endif
}

void HasteTable::buildNodes() {
    set_texture_repeat(TEXTURE_REPEAT_ENABLED); // for the table's stone texture
    grain_ = makeGrain();
    serif_ = makeSerifFont();
    // Above everything, the chat too, so it is the last child: it gets the mouse first and is drawn on top.
    stackWindow_.build(*this, serif_);

    resultsPanel_ = memnew(ResultsPanel);
    resultsPanel_->set_z_index(StackLayer + 4);
    resultsPanel_->onNext = [this](ResultsPanel::Next next) {
        pressExtra(next == ResultsPanel::Next::Lobby ? Extra::ReturnToLobby : Extra::BeginSideboarding);
    };
    add_child(resultsPanel_);

    settings_.load();
    shortcutBar_ = memnew(ShortcutBar);
    // Over the hand, as in MTGO, but under the hovered card (z 1).
    shortcutBar_->set_z_index(0);
    shortcutBar_->setExpanded(settings_.isShortcutBarExpanded);
    shortcutBar_->onKey = [this](godot::Key keycode) { pressShortcut(keycode); };
    shortcutBar_->onExpandedChanged = [this](bool isExpanded) {
        settings_.isShortcutBarExpanded = isExpanded;
        saveSettings();
        hasChanged_ = true; // its size changed: move it back into its corner
    };
    add_child(shortcutBar_);

    pileBackground_ = memnew(godot::ColorRect);
    pileBackground_->set_color(Overlay);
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
    preview_->set_z_index(StackLayer + 3); // above the hovered card, including the stack's cards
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
    choicePanel_->set_z_index(StackLayer + 4);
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

    buildShortcutsHelp();
    icons_ = loadIcons();
    buildToolbar();
    buildWindowButtons();
}

// The F1 overlay that lists the keyboard shortcuts.
void HasteTable::buildShortcutsHelp() {
    shortcuts_ = memnew(godot::Label);
    shortcuts_->set_text(Shortcuts);
    godot::PackedFloat32Array tabStops;
    tabStops.push_back(130);
    shortcuts_->set_tab_stops(tabStops);
    shortcuts_->add_theme_font_size_override("font_size", 15);
    godot::Ref<godot::StyleBoxFlat> background;
    background.instantiate();
    background->set_bg_color(Overlay);
    background->set_border_color(withAlpha(Grey, 0.5F));
    background->set_border_width_all(1);
    background->set_corner_radius_all(8);
    background->set_content_margin_all(24);
    shortcuts_->add_theme_stylebox_override("normal", background);
    shortcuts_->set_anchors_and_offsets_preset(PRESET_CENTER);
    shortcuts_->set_z_index(StackLayer + 4);
    shortcuts_->set_visible(false);
    add_child(shortcuts_);
}

// MTGO's toolbar under the left column: the menu, the chat menu and the shortcuts.
void HasteTable::buildToolbar() {
    struct Tool {
        Icon icon;
        const char* tooltip;
        ClientMenu menuId;
    };
    for (const Tool& tool : {Tool{Icon::Settings, "Menu", OpenMenu}, Tool{Icon::Chat, "Chat", OpenChatMenu},
                             Tool{Icon::Keyboard, "Keyboard shortcuts (F1)", ViewShortcuts}}) {
        godot::Button* button = memnew(godot::Button);
        button->set_button_icon(icons_[static_cast<std::size_t>(tool.icon)]);
        button->set_expand_icon(true);
        button->set_icon_alignment(godot::HORIZONTAL_ALIGNMENT_CENTER);
        button->set_tooltip_text(tool.tooltip);
        button->set_focus_mode(FOCUS_NONE);
        button->add_theme_constant_override("icon_max_width", 30);
        button->add_theme_stylebox_override("normal", toolbarButtonBox(ToolbarButton));
        button->add_theme_stylebox_override("hover", toolbarButtonBox(ToolbarButtonHover));
        button->add_theme_stylebox_override("pressed", toolbarButtonBox(ToolbarButtonPressed));
        button->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(tool.menuId)));
        toolbarButtons_.push_back(button);
        add_child(button);
    }
}

// The full screen and close buttons at the right end of the title bar.
void HasteTable::buildWindowButtons() {
    fullScreenButton_ = memnew(godot::Button);
    fullScreenButton_->set_focus_mode(FOCUS_NONE);
    fullScreenButton_->set_flat(true);
    fullScreenButton_->add_theme_constant_override("icon_max_width", 18); // the same size as the close button's cross
    fullScreenButton_->add_theme_color_override("icon_normal_color", Grey);
    fullScreenButton_->add_theme_color_override("icon_hover_color", Accent);
    fullScreenButton_->add_theme_color_override("icon_pressed_color", Accent);
    fullScreenButton_->set_anchors_preset(PRESET_TOP_RIGHT);
    fullScreenButton_->set_z_index(3);
    fullScreenButton_->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(FullScreen)));
    add_child(fullScreenButton_);
    showWindowMode();

    closeButton_ = memnew(godot::Button);
    closeButton_->set_text(godot::String::utf8("\u2715"));
    closeButton_->set_tooltip_text("Close Haste. The game goes on in MTGO");
    closeButton_->set_focus_mode(FOCUS_NONE); // keyboard input is for the game
    closeButton_->set_flat(true);
    closeButton_->add_theme_color_override("font_color", Grey);
    closeButton_->add_theme_color_override("font_hover_color", RedZone);
    closeButton_->set_anchors_preset(PRESET_TOP_RIGHT);
    closeButton_->set_z_index(3);
    closeButton_->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(Close)));
    add_child(closeButton_);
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
        showInteraction(); // No answer came in time: let the player click again.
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
        // The stream is corrupt and cannot be resynchronized: drop it and reconnect.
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
        queue_redraw(); // only the clock changed
    }
    if (cardImages_.advance(delta)) {
        loadStones(); // the agent copies them when it saves its first card picture, possibly after the client started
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
    updatePreview(delta);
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
            // A change to clocks or life totals alone does not change what the player can do.
            if (update->is_snapshot() || update->game() != nullptr || (update->cards() != nullptr && !update->cards()->empty())
                || (update->removed_card_ids() != nullptr && !update->removed_card_ids()->empty())) {
                interaction_.onTableChanged(gameState_);
                sendCommand();
                attackNext();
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
        isAttackingAll_ = false;
        isCancelAttack_ = false;
        hasChanged_ = true;
    } else if (const protocol::Sideboarding* sideboarding = envelope.message_as_Sideboarding()) {
        sideboard_.apply(*sideboarding);
        hasChanged_ = true;
    }
}

void HasteTable::_gui_input(const godot::Ref<godot::InputEvent>& event) {
    if (const godot::Ref<godot::InputEventMouseMotion> motion = event; motion.is_valid()) {
        onMouseMotion(motion->get_position());
        return;
    }
    const godot::Ref<godot::InputEventMouseButton> mouse = event;
    if (mouse.is_null()) {
        return;
    }
    const godot::Vector2 position = mouse->get_position();
    const godot::MouseButton button = mouse->get_button_index();
    if (!mouse->is_pressed()) {
        if (button == godot::MOUSE_BUTTON_LEFT) {
            const bool wasResizing = stackWindow_.endDrag() || columnDrag_.has_value();
            columnDrag_.reset();
            if (wasResizing) {
                saveSettings();
            } else {
                drop(position);
            }
        }
        return;
    }
    chatPanel_->stopWriting();
    shortcuts_->set_visible(false);
    if (button == godot::MOUSE_BUTTON_RIGHT) {
        rightClick(position);
    } else if (button == godot::MOUSE_BUTTON_LEFT) {
        columnDrag_ = columnEdgeAt(position);
        if (!columnDrag_ && !stackWindow_.startDrag(layout_.stackArea, position) && !startDrag(position)) {
            click(position.x, position.y);
        }
    } else {
        onMouseWheel(button, position);
    }
}

void HasteTable::onMouseMotion(const godot::Vector2& position) {
    const godot::Vector2 lastPosition = mousePosition_;
    mousePosition_ = position;
    if (columnDrag_) {
        const float width = get_size().x;
        if (*columnDrag_ == 0) {
            settings_.leftShare = std::clamp(mousePosition_.x / width, MinLeftShare, MaxLeftShare);
        } else {
            settings_.rightShare = std::clamp(1 - mousePosition_.x / width, MinRightShare, MaxRightShare);
        }
        hasChanged_ = true;
        return;
    }
    showCursor();
    if (const std::optional<godot::Rect2> stackShare = stackWindow_.dragTo(mousePosition_, get_size())) {
        settings_.stackShare = stackShare;
        hasChanged_ = true;
        return;
    }
    drag(mousePosition_);
    // Redraw when the mouse enters or leaves something that highlights: the prompt buttons or the step lock.
    const auto isOverButton = [&](const godot::Vector2& point) {
        return contains(layout_.promptArea, point.x, point.y) || contains(layout_.stepLock, point.x, point.y);
    };
    if (isOverButton(lastPosition) || isOverButton(mousePosition_)) {
        queue_redraw();
    }
    if (const std::optional<StepHalf> stepHalf = stepHalfAt(mousePosition_); stepHalf != hoveredStepHalf_) {
        hoveredStepHalf_ = stepHalf;
        queue_redraw();
    }
}

// The wheel scrolls the prompt text when the mouse is over it, otherwise the rows of the open pile.
void HasteTable::onMouseWheel(godot::MouseButton button, const godot::Vector2& position) {
    if (button != godot::MOUSE_BUTTON_WHEEL_UP && button != godot::MOUSE_BUTTON_WHEEL_DOWN) {
        return;
    }
    const int step = button == godot::MOUSE_BUTTON_WHEEL_UP ? -1 : 1;
    if (contains(layout_.promptArea, position.x, position.y)) {
        promptFirstLine_ = std::clamp(promptFirstLine_ + step, 0, promptHiddenLines_);
        queue_redraw();
    } else if (layout_.openPile) {
        openPile(openPile_, layout_.openPile->firstRow + step);
    }
}

void HasteTable::_unhandled_key_input(const godot::Ref<godot::InputEvent>& event) {
    const godot::Ref<godot::InputEventKey> key = event;
    if (key.is_null() || !key->is_pressed() || key->is_echo()) {
        return; // ignore key repeat: a held key would answer one prompt after another
    }
    pressKey(**key);
    get_viewport()->set_input_as_handled();
}

// The same keyboard shortcuts as MTGO.
void HasteTable::pressKey(const godot::InputEventKey& key) {
    using protocol::MenuKind;
    using protocol::PassMode;
    const auto passDefault = [&](PassMode pass) {
        interaction_.pressDefault(gameState_);
        sendCommand(pass);
    };
    if (sideboard_.isOpen() && key.get_keycode() != godot::KEY_ENTER && key.get_keycode() != godot::KEY_F1 && key.get_keycode() != godot::KEY_F11) {
        return; // no game is being played while sideboarding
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
            sendMenu(static_cast<int>(MenuKind::YieldThisTurn)); // nothing to answer now: pass from the next prompt on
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

// Cancels the drag or the action in progress; with nothing in progress, closes the open pile.
void HasteTable::cancel() {
    if (drag_) {
        drag_.reset();
        hasChanged_ = true; // the card returns to its place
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
    const std::vector<PromptButton> promptOptions = promptButtons();
    const std::vector<Rect> buttons = promptButtonAreas(promptOptions);
    const auto button = std::ranges::find_if(buttons, [&](const Rect& rect) { return contains(rect, x, y); });
    const bool isOnStackWindow = layout_.stackArea.width > 0 && contains(layout_.stackArea, x, y);
    if (button != buttons.end()) {
        const auto index = static_cast<std::size_t>(button - buttons.begin());
        if (promptOptions[index].extra != Extra::None) {
            pressExtra(promptOptions[index].extra);
            return;
        }
        interaction_.press(gameState_, index);
    } else if (contains(layout_.stepLock, x, y)) {
        settings_.areStepsLocked = !settings_.areStepsLocked;
        hoveredStepHalf_.reset();
        saveSettings();
    } else if (isOnStackWindow && cardAt(layout_, x, y) == 0) {
        return; // a click between the stack's cards must not reach the table under the window
    } else if (const std::optional<StepHalf> stepHalf = stepHalfAt({x, y})) {
        sendStop(*stepHalf, false);
    } else if (const auto place = std::ranges::find_if(layout_.piles, [&](const PilePlace& pilePlace) {
                   return pilePlace.cardCount > 0 && (contains(pilePlace.icon, x, y) || contains(pilePlace.fan, x, y));
               });
               place != layout_.piles.end()) {
        openPile(openPile_ == place->pile ? std::nullopt : std::optional(place->pile));
    } else if (clickDamage(x, y)) {
        // Nothing to send yet: the player confirms the division with OK.
    } else if (const std::int32_t cardId = cardAt(layout_, x, y); cardId != 0) {
        clickCard(cardId);
    } else if (layout_.openPile && contains(layout_.openPile->area, x, y)) {
        return; // a click between two cards of the open pile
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

void HasteTable::rightClick(const godot::Vector2& position) {
    const std::int32_t cardId = cardAt(layout_, position.x, position.y);
    if (cardId != 0 && !drag_) {
        return; // updatePreview shows the card big while the button is held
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
        menu_->set_item_accelerator(-1, static_cast<godot::Key>(shortcut)); // display only: pressKey handles the key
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
    menu_->add_separator("Display Settings:");
    const auto addCheck = [&](int id, const godot::String& text, bool isOn) {
        menu_->add_check_item(text, id);
        menu_->set_item_checked(-1, isOn);
    };
    addCheck(RedZoneOpen, "Keep the \"Red Zone\" always open", settings_.isRedZoneAlwaysOpen);
    addCheck(StepBarShown, "Show Phase Ladder", settings_.isStepBarShown);
    addCheck(Animations, "Enable Animations", settings_.areAnimationsOn);
    add(RestoreDefaults, "Restore Defaults", godot::KEY_NONE);
    menu_->add_separator();
    if (std::ranges::any_of(layout_.piles, [](const PilePlace& place) { return place.pile.kind == PileKind::Sideboard && place.cardCount > 0; })) {
        add(ViewSideboard, "View Sideboard", godot::KEY_NONE);
    }
    add(ViewShortcuts, "Keyboard Shortcuts", godot::KEY_F1);
    add(FullScreen, "Full Screen", godot::KEY_F11);
    add(Close, "Close Haste", godot::KEY_NONE);
    menu_->popup({static_cast<int>(position.x), static_cast<int>(position.y), 0, 0});
}

// The chat button's menu, as in MTGO.
void HasteTable::openChatMenu(const godot::Vector2& position) {
    menu_->clear();
    menu_->reset_size();
    for (const auto& [id, text, isOn] : std::initializer_list<std::tuple<int, const char*, bool>>{
             {HideChat, "Hide Chat", !settings_.isChatShown}, {HideLog, "Hide Game Log", !settings_.isLogShown}, {IgnoreChat, "Ignore Chat", settings_.isIgnoringChat}}) {
        menu_->add_check_item(text, id);
        menu_->set_item_checked(-1, isOn);
    }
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
        shortcuts_->set_visible(!shortcuts_->is_visible());
        break;
    case OpenMenu:
        openMenu(toolbarButtons_[0]->get_global_position());
        break;
    case OpenChatMenu:
        openChatMenu(toolbarButtons_[1]->get_global_position());
        break;
    case RedZoneOpen:
        settings_.isRedZoneAlwaysOpen = !settings_.isRedZoneAlwaysOpen;
        break;
    case StepBarShown:
        settings_.isStepBarShown = !settings_.isStepBarShown;
        break;
    case Animations:
        settings_.areAnimationsOn = !settings_.areAnimationsOn;
        break;
    case RestoreDefaults:
        settings_.restoreDisplayDefaults();
        break;
    case HideChat:
        settings_.isChatShown = !settings_.isChatShown;
        break;
    case HideLog:
        settings_.isLogShown = !settings_.isLogShown;
        break;
    case IgnoreChat:
        settings_.isIgnoringChat = !settings_.isIgnoringChat;
        break;
    case FullScreen:
        toggleFullScreen();
        break;
    case Close:
        get_tree()->quit();
        break;
    case static_cast<int>(protocol::MenuKind::Concede):
        concedeDialog_->popup_centered();
        concedeDialog_->get_cancel_button()->grab_focus(); // Space presses OK, so it must not confirm a concession
        break;
    default:
        sendMenu(id);
        break;
    }
    if (id >= RedZoneOpen && id <= IgnoreChat) { // a setting changed
        saveSettings();
        hasChanged_ = true;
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

bool HasteTable::isKeyHeld(godot::Key key) const {
    return !chatPanel_->isWriting() && !choicePanel_->isWriting() && godot::Input::get_singleton()->is_key_pressed(key);
}

std::optional<StepHalf> HasteTable::stepHalfAt(const godot::Vector2& position) const {
    return haste::stepHalfAt(layout_, settings_.areStepsLocked, position);
}

bool HasteTable::isOn(protocol::MenuKind menuKind) const {
    return std::ranges::any_of(gameState_.game().menu, [&](const auto& entry) { return entry->kind == menuKind && entry->is_on; });
}

godot::String HasteTable::_get_tooltip(const godot::Vector2& position) const {
    if (const godot::String tooltip = stepBarTooltip(layout_, settings_.areStepsLocked, position); !tooltip.is_empty()) {
        return tooltip;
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
        queue_redraw(); // highlight the battlefield as a drop target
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
    hasChanged_ = true; // the card returns to the hand, unless it stays where dropped while MTGO answers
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
    // Close the pile: a card played from it may need targets on the table underneath.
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
    // As in MTGO: a blue mark on the sources of what is on the stack, an orange one on its targets.
    marks_.clear();
    for (const auto& [cardId, card] : gameState_.cardsById()) {
        if (card.zone != protocol::Zone::Stack) {
            continue;
        }
        for (const auto& association : card.associations) {
            if (association->kind == "ActionTarget") {
                marks_[association->target_id] = Mark::Target;
            } else if (association->kind == "TriggeringSource" || association->kind == "ActionTargetingSource") {
                marks_.try_emplace(association->target_id, Mark::Source);
            }
        }
    }
    for (const auto& [cardId, cardView] : cardViews_) {
        const auto mark = marks_.find(cardId);
        cardView->setMarked(mark != marks_.end() ? mark->second : Mark::None);
        const int timesChosen = interaction_.timesChosen(cardId);
        const int order = interaction_.orderOf(cardId);
        cardView->setTarget(interaction_.isLegalTarget(cardId) || order > 0, timesChosen > 0,
                            order > 0       ? "#" + std::to_string(order)
                            : timesChosen > 1 ? "x" + std::to_string(timesChosen)
                                              : "");
        cardView->setDamage(interaction_.damageOn(cardId));
        cardView->setWaiting(interaction_.isWaitingFor(cardId) || interaction_.isQueued(cardId));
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
    if (isGameOver() && !isSideboardBegun_) {
        sideboardPanel_->set_visible(false); // as in MTGO, the results come first
    }
}

void HasteTable::showResults() {
    const protocol::GameInfoT& game = gameState_.game();
    if (!isGameOver()) {
        resultsPanel_->set_visible(false);
        return;
    }
    godot::String text = "The game is a draw.";
    if (!game.winner_seats.empty()) {
        godot::PackedStringArray names;
        for (const std::uint8_t seat : game.winner_seats) {
            const auto winner = gameState_.playersBySeat().find(seat);
            names.push_back(winner != gameState_.playersBySeat().end() ? toGodot(winner->second.name) : godot::String("?"));
        }
        text = godot::String(", ").join(names) + " wins!";
    }
    const ResultsPanel::Next next = game.is_match_over ? ResultsPanel::Next::Lobby
        : sideboard_.isOpen() && !isSideboardBegun_ ? ResultsPanel::Next::Sideboarding : ResultsPanel::Next::Nothing;
    if (resultsGameId_ != game.game_id) {
        resultsGameId_ = game.game_id;
        resultsPanel_->show(text, next);
    } else if (resultsPanel_->is_visible()) {
        resultsPanel_->show(text, next); // sideboarding or the end of the match may be announced after the game ends
    }
    const Rect& field = layout_.localField;
    resultsPanel_->reset_size();
    resultsPanel_->set_size({std::min(420.0F, field.width * 0.6F), 0});
    resultsPanel_->set_position({field.x + (field.width - resultsPanel_->get_size().x) / 2, field.y - resultsPanel_->get_size().y / 2});
}

void HasteTable::updatePreview(double delta) {
    const std::int32_t cardId = sideboard_.isOpen() || stackWindow_.isDragging() || columnDrag_ ? 0
        : isDragging() ? heldCard_->cardId : cardAt(layout_, mousePosition_.x, mousePosition_.y);
    if (cardId != hoveredCardId_) {
        for (const std::int32_t changedId : {hoveredCardId_, cardId}) {
            if (const auto view = cardViews_.find(changedId); view != cardViews_.end()) {
                view->second->setHovered(changedId == cardId);
            }
        }
        hoveredCardId_ = cardId;
        hoverSeconds_ = 0;
    }
    constexpr double HoverDelay = 0.3;
    // Holding the button (a drag, or a click that may become one) restarts the hover delay.
    const bool isHolding = godot::Input::get_singleton()->is_mouse_button_pressed(godot::MOUSE_BUTTON_LEFT) || stackWindow_.isDragging() || columnDrag_;
    hoverSeconds_ = isHolding || cardId == 0 ? 0 : hoverSeconds_ + delta;
    const bool isZooming = isKeyHeld(godot::KEY_Q);
    const bool isShown = isZooming || godot::Input::get_singleton()->is_mouse_button_pressed(godot::MOUSE_BUTTON_RIGHT) || hoverSeconds_ >= HoverDelay;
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
        const bool isInHand = known != layout_.cards.end() && contains(layout_.handArea, placement.x, placement.y);
        const Rect area = layoutPreview(placement, ratio, get_size().x, get_size().y, isZooming ? 0.85F : 0.45F, isInHand);
        preview_->set_texture(picture);
        preview_->set_position({area.x, area.y});
        preview_->set_size({area.width, area.height});
    }
}

void HasteTable::syncCards() {
    // A new game: the previous hand order no longer applies.
    if (gameState_.game().game_id != shownGameId_) {
        shownGameId_ = gameState_.game().game_id;
        cardImages_.trim();
        handOrder_.clear();
        isSideboardBegun_ = false;
    }
    layout_ = layoutTable(gameState_, get_size().x, get_size().y, openPile_, pileRow_, handOrder_, stackWindowArea(), settings_.tableOptions());
    const Rect& chatArea = layout_.chatArea;
    chatPanel_->set_position({chatArea.x, chatArea.y});
    chatPanel_->set_size({chatArea.width, chatArea.height});
    const Rect& field = layout_.opponentField;
    choicePanel_->set_position({field.x + field.width * 0.2F, get_size().y * 0.12F});
    choicePanel_->set_size({field.width * 0.6F, 0}); // height 0: ChoicePanel sizes itself to its content
    sideboardPanel_->set_position({0, layout_.titleBar.height});
    sideboardPanel_->set_size({chatArea.x, get_size().y - layout_.titleBar.height});
    showSideboard();
    showResults();
    showLog();
    const Rect& hand = layout_.handArea;
    shortcutBar_->reset_size();
    shortcutBar_->set_position({hand.x + hand.width - shortcutBar_->get_size().x, hand.y + hand.height - shortcutBar_->get_size().y});
    const Rect& toolbar = layout_.toolbar;
    const float buttonSide = std::min(toolbar.height, toolbar.width / static_cast<float>(toolbarButtons_.size()) - 4);
    for (std::size_t index = 0; index < toolbarButtons_.size(); ++index) {
        toolbarButtons_[index]->set_position({toolbar.x + static_cast<float>(index) * (buttonSide + 4), toolbar.y + (toolbar.height - buttonSide) / 2});
        toolbarButtons_[index]->set_size({buttonSide, buttonSide});
    }
    stackWindow_.place(layout_.stackArea);
    const float titleHeight = layout_.titleBar.height;
    for (godot::Button* button : {fullScreenButton_, closeButton_}) {
        const float slot = button == closeButton_ ? 1 : 2;
        button->set_position({-slot * (titleHeight + 12), 0});
        button->set_size({titleHeight + 12, titleHeight});
    }
    if (!layout_.openPile) {
        openPile_.reset(); // its last card left the pile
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
        // Cards in the stack window, including triggers waiting to go on the stack, follow the window instantly while it is
        // dragged.
        const bool isInStack = isInStackWindow(card.zone);
        const bool isInstant = !settings_.areAnimationsOn || (stackWindow_.isDragging() && isInStack);
        cardView->setLayer(isInStack ? StackLayer + 1 : 0);
        cardView->moveTo(heldCard_ && heldCard_->cardId == placement.cardId ? *heldCard_ : placement, isInstant);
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

std::optional<int> HasteTable::columnEdgeAt(const godot::Vector2& position) const {
    constexpr float Reach = 5; // on each side of the edge
    const Rect& field = layout_.opponentField;
    if (position.y < field.y) {
        return std::nullopt; // over the title bar
    }
    if (std::abs(position.x - field.x) <= Reach) {
        return 0;
    }
    if (std::abs(position.x - (field.x + field.width)) <= Reach) {
        return 1;
    }
    return std::nullopt;
}

void HasteTable::loadStones() {
    const auto load = [&](godot::Ref<godot::Texture2D>& stone, const char* name) {
        const godot::String path = cardImages_.folder().path_join("backgrounds").path_join(name);
        if (stone.is_null() && godot::FileAccess::file_exists(path)) {
            const godot::Ref<godot::Image> image = godot::Image::load_from_file(path);
            if (image.is_valid() && !image->is_empty()) {
                stone = godot::ImageTexture::create_from_image(image);
                queue_redraw();
            }
        }
    };
    load(fieldStone_, "field.png");
    load(activeFieldStone_, "field_active.png");
    load(combatStone_, "combat.png");
}

// Resize arrows over the column edges and the stack window's corner, also while they are dragged.
void HasteTable::showCursor() {
    CursorShape shape = CURSOR_ARROW;
    if (columnDrag_ || columnEdgeAt(mousePosition_)) {
        shape = CURSOR_HSIZE;
    } else if (stackWindow_.isResizing()
               || (!stackWindow_.isDragging() && StackWindow::gripAt(layout_.stackArea, mousePosition_) == StackWindow::Grip::Corner)) {
        shape = CURSOR_FDIAGSIZE;
    }
    set_default_cursor_shape(shape);
    stackWindow_.setCursor(shape);
}

std::optional<Rect> HasteTable::stackWindowArea() const {
    return StackWindow::areaOf(settings_.stackShare, get_size());
}

void HasteTable::saveSettings() {
    settings_.save();
}


// A click on a key of the shortcut bar acts like pressing that key.
void HasteTable::pressShortcut(godot::Key keycode) {
    godot::Ref<godot::InputEventKey> key;
    key.instantiate();
    key->set_keycode(keycode);
    key->set_pressed(true);
    pressKey(**key);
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
        showWindowMode(); // F11, the menu and the button all change the window size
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
    const bool hasGame = gameState_.hasSnapshot();
    chatPanel_->set_visible(hasGame);
    shortcutBar_->set_visible(hasGame);
    for (godot::Button* button : toolbarButtons_) {
        button->set_visible(hasGame);
    }
    if (!hasGame) {
        draw_string(font, {0, get_size().y / 2}, status_, godot::HORIZONTAL_ALIGNMENT_CENTER, get_size().x, 20, Grey);
        return;
    }

    drawTitleBar();
    drawFrames();
    drawFields();
    const auto activePlayer = gameState_.playersBySeat().find(gameState_.game().active_seat);
    drawStepBar(*this, StepBarView{
        .layout = layout_,
        .game = gameState_.game(),
        .activePlayerName = activePlayer != gameState_.playersBySeat().end() ? toGodot(activePlayer->second.name) : "",
        .font = serif_,
        .lockIcon = icons_[static_cast<std::size_t>(settings_.areStepsLocked ? Icon::Locked : Icon::Unlocked)],
        .areStepsLocked = settings_.areStepsLocked,
        .hoveredHalf = hoveredStepHalf_,
        .mousePosition = mousePosition_,
    });
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        drawPlayer(player);
    }
    drawPileIcons();
    drawGraveyardEdges();
    drawPrompt(layout_.promptArea);
    if (isDragging()) {
        drawBox(*this, withMargin(layout_.localField, 4), withAlpha(Accent, 0.12F), 6, 2, withAlpha(Accent, 0.7F));
    }
}


void HasteTable::drawStone(const Rect& area, const godot::Color& color, float grainAlpha, const godot::Ref<godot::Texture2D>& stone) {
    if (stone.is_valid()) {
        draw_texture_rect(stone, toGodot(area), true);
        return;
    }
    draw_rect(toGodot(area), color);
    draw_texture_rect(grain_, toGodot(area), true, withAlpha(color.lightened(0.45F), grainAlpha));
}

// The match description, as in the title of MTGO's game window. The window buttons sit at its right end.
void HasteTable::drawTitleBar() {
    const Rect& bar = layout_.titleBar;
    drawGradient(*this, bar, TitleBarTop, TitleBarBottom);
    draw_line({bar.x, bar.y + bar.height - 0.5F}, {bar.x + bar.width, bar.y + bar.height - 0.5F}, Black);
    const protocol::GameInfoT& game = gameState_.game();
    std::string opponents;
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        if (!player.is_local) {
            opponents += (opponents.empty() ? "" : ", ") + player.name;
        }
    }
    const int playerCount = static_cast<int>(gameState_.playersBySeat().size());
    godot::String title = game.match_id == 0 ? godot::String("Replay") : godot::vformat("(%s): %s: Vs. %s",
        playerCount == 2 ? godot::String("1-on-1") : godot::vformat("%d players", playerCount), toGodot(game.format_name), toGodot(opponents));
    if (game.match_id != 0) {
        title += godot::vformat("        Match # %d - Game # %d", game.match_id, game.game_id);
    }
    const int fontSize = static_cast<int>(bar.height * 0.5F);
    draw_string(get_theme_default_font(), {bar.x + 12, bar.y + bar.height / 2 + static_cast<float>(fontSize) * 0.36F}, title,
                godot::HORIZONTAL_ALIGNMENT_LEFT, bar.width - 200, fontSize, White);
}

// The dark frames around the sections of the left column and around the hand, as in MTGO.
void HasteTable::drawFrames() {
    std::vector<Rect> sections{layout_.opponentPanel, layout_.promptArea, layout_.localPanel, layout_.toolbar};
    for (const PilePlace& place : layout_.piles) {
        if (place.fan.width > 0) {
            sections.push_back(place.fan);
        }
    }
    for (const Rect& section : sections) {
        drawBox(*this, withMargin(section, -4), FrameFill, 3, 1, FrameBorder);
    }
    drawBox(*this, withMargin(layout_.handArea, -5), HandFill, 3, 1, FrameBorder);
}

// Stone battlefields: light for the active player, dark for the other. During combat the red zone lies between them.
void HasteTable::drawFields() {
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        const bool isAtTheBottom = &panelOf(player) == &layout_.localPanel;
        const Rect field = withMargin(isAtTheBottom ? layout_.localField : layout_.opponentField, 3);
        const bool isActive = gameState_.game().active_seat == seat;
        drawStone(field, isActive ? FieldOfActive : FieldOfOther, 0.2F, isActive ? activeFieldStone_ : fieldStone_);
        // A raised edge: a dark line outside, a light one inside.
        drawBox(*this, field, {0, 0, 0, 0}, 6, 2, {0, 0, 0, 0.55F});
        drawBox(*this, withMargin(field, 3), {0, 0, 0, 0}, 6, 1, withAlpha(FieldBorder, 0.85F));
    }
    if (const Rect& zone = layout_.redZone; zone.height > 0) {
        drawStone(zone, RedZoneStone, 0.55F, combatStone_);
        for (const float y : {zone.y, zone.y + zone.height}) {
            draw_line({zone.x, y}, {zone.x + zone.width, y}, RedZoneEdge, 3);
        }
    }
}


// The badge border shows whether a card in the pile can be targeted or played.
void HasteTable::drawPileIcons() {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    for (const PilePlace& place : layout_.piles) {
        if (place.icon.width == 0) {
            continue;
        }
        godot::Color border = BadgeTop.lightened(0.35F);
        for (const auto& [cardId, card] : gameState_.cardsById()) {
            const bool isInPile = card.zone_seat == place.pile.seat
                && ((place.pile.kind == PileKind::Graveyard && card.zone == protocol::Zone::Graveyard)
                    || (place.pile.kind == PileKind::Exile && card.zone == protocol::Zone::Exile));
            if (isInPile && interaction_.isLegalTarget(cardId)) {
                border = LegalTarget;
                break;
            }
            if (isInPile && playableCardIds_.contains(cardId)) {
                border = PlayableInPile;
            }
        }
        if (openPile_ == place.pile) {
            border = White;
        }
        const float side = std::min(place.icon.width, place.icon.height) * 0.92F;
        const Rect badge{place.icon.x + (place.icon.width - side) / 2, place.icon.y + (place.icon.height - side) / 2, side, side};
        drawBadgeShape(*this, place.pile.kind == PileKind::Revealed ? eyeOf(badge) : shieldOf(badge), border);
        if (place.pile.kind == PileKind::Exile) { // MTGO draws a cross over the exile badge
            const Rect cross = withMargin(badge, side * 0.24F);
            const godot::Color dark = BadgeTop.lightened(0.15F);
            draw_line({cross.x, cross.y}, {cross.x + cross.width, cross.y + cross.height}, dark, side * 0.1F, true);
            draw_line({cross.x + cross.width, cross.y}, {cross.x, cross.y + cross.height}, dark, side * 0.1F, true);
        }
        const int fontSize = static_cast<int>(side * 0.56F);
        const godot::Vector2 baseline(badge.x, badge.y + side * 0.47F + static_cast<float>(fontSize) * 0.36F);
        const godot::String count = godot::String::num_int64(static_cast<std::int64_t>(place.cardCount));
        draw_string_outline(font, baseline, count, godot::HORIZONTAL_ALIGNMENT_CENTER, side, fontSize, 3, BadgeBottom);
        draw_string(font, baseline, count, godot::HORIZONTAL_ALIGNMENT_CENTER, side, fontSize, White);
    }
}

// Only the top card of a graveyard is shown; the edges drawn behind it show there are more.
void HasteTable::drawGraveyardEdges() {
    for (const PilePlace& place : layout_.piles) {
        if (place.shownCount != 1 || place.cardCount < 2) {
            continue;
        }
        const auto top = std::ranges::find_if(layout_.cards, [&](const CardPlacement& placement) {
            return contains(place.fan, placement.x, placement.y);
        });
        if (top == layout_.cards.end()) {
            continue;
        }
        const int edgeCount = place.cardCount > 2 ? 2 : 1;
        for (int edge = edgeCount; edge > 0; --edge) {
            const auto shift = static_cast<float>(edge) * 4;
            drawBox(*this, {top->x - top->width / 2 + shift, top->y - top->height / 2 - shift, top->width, top->height},
                    HandFill, static_cast<int>(top->height * 0.03F), 1, PileCardEdge);
        }
    }
}

void HasteTable::showLog() {
    std::string localName;
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        if (player.is_local) {
            localName = player.name;
        }
    }
    chatPanel_->setOptions(settings_.isChatShown, settings_.isLogShown, settings_.isIgnoringChat, localName);
    chatPanel_->showLines(gameState_.chatLines(), symbolImages_);
}

const Rect& HasteTable::panelOf(const protocol::PlayerT& player) const {
    const bool hasLocalPlayer =
        std::ranges::any_of(gameState_.playersBySeat(), [](const auto& entry) { return entry.second.is_local; });
    const bool isAtTheBottom = hasLocalPlayer ? player.is_local : player.seat == 1;
    return isAtTheBottom ? layout_.localPanel : layout_.opponentPanel;
}

void HasteTable::drawPlayer(const protocol::PlayerT& player) {
    godot::Ref<godot::Texture2D> avatar = avatarImages_.find(player.avatar_id);
    if (avatar.is_null()) {
        avatar = avatarImages_.find(0); // the default avatar, for players who have none
    }
    const auto mark = marks_.find(player.target_id);
    drawPlayerPanel(*this, PlayerPanelView{
        .player = player,
        .area = panelOf(player),
        .isActive = gameState_.game().active_seat == player.seat,
        .isClockRunning = gameState_.game().clock_seat == player.seat,
        .clockSeconds = shownClockSeconds(player),
        .font = get_theme_default_font(),
        .serif = serif_,
        .avatar = avatar,
        .symbols = symbolImages_,
        .timesChosen = interaction_.timesChosen(player.target_id),
        .isLegalTarget = interaction_.isLegalTarget(player.target_id),
        .damage = interaction_.damageOn(player.target_id),
        .mark = mark != marks_.end() ? mark->second : Mark::None,
    });
}


bool HasteTable::isGameOver() const {
    return gameState_.hasSnapshot() && gameState_.game().status == protocol::GameStatus::Finished;
}

// MTGO's options, followed by Haste's own: All Attack and Cancel Attacks, named as in MTG Arena, and after the game,
// sideboarding or returning to the lobby.
std::vector<HasteTable::PromptButton> HasteTable::promptButtons() const {
    std::vector<PromptButton> buttons;
    for (const Interaction::Button& button : interaction_.buttons(gameState_)) {
        buttons.push_back({button.text, button.isDefault, Extra::None});
    }
    if (gameState_.game().phase == protocol::Phase::DeclareAttackers && !isAttackingAll_ && !isCancelAttack_) {
        if (nextAttacker(gameState_)) {
            buttons.push_back({"All Attack", false, Extra::AttackAll});
        }
        if (nextWithdrawal(gameState_)) {
            buttons.push_back({"Cancel Attacks", false, Extra::CancelAttacks});
        }
    }
    if (isGameOver() && gameState_.game().is_match_over) {
        buttons.push_back({"Return to Lobby", true, Extra::ReturnToLobby});
    } else if (isGameOver() && sideboard_.isOpen() && !isSideboardBegun_) {
        buttons.push_back({"Begin Sideboard", true, Extra::BeginSideboarding});
    }
    return buttons;
}

// Like MTGO's, the buttons are left-aligned and only as wide as their text.
std::vector<Rect> HasteTable::promptButtonAreas(const std::vector<PromptButton>& buttons) const {
    constexpr float Padding = 24;
    constexpr float MinWidth = 90;
    std::vector<Rect> areas = layoutButtons(layout_.promptArea, buttons.size());
    const godot::Ref<godot::Font> font = get_theme_default_font();
    for (std::size_t index = 0; index < areas.size(); ++index) {
        const float textWidth = font->get_string_size(toGodot(buttons[index].text), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 14).x;
        areas[index].width = std::min(areas[index].width, std::max(MinWidth, textWidth + Padding));
        areas[index].height -= 4; // leave a gap between buttons
        areas[index].y += 2;
    }
    return areas;
}

void HasteTable::pressExtra(Extra extra) {
    if (extra == Extra::BeginSideboarding) {
        isSideboardBegun_ = true;
        resultsPanel_->set_visible(false);
        showSideboard();
        queue_redraw();
    } else if (extra == Extra::ReturnToLobby) {
        get_tree()->quit(); // the lobby is MTGO itself
    } else if (extra == Extra::AttackAll || extra == Extra::CancelAttacks) {
        isAttackingAll_ = extra == Extra::AttackAll;
        isCancelAttack_ = extra == Extra::CancelAttacks;
        attackerSentId_ = 0;
        attackNext();
        queue_redraw();
    }
}


void HasteTable::attackNext() {
    if (!isAttackingAll_ && !isCancelAttack_) {
        return;
    }
    if (gameState_.game().phase != protocol::Phase::DeclareAttackers) {
        isAttackingAll_ = false;
        isCancelAttack_ = false;
        return;
    }
    if (const auto sent = gameState_.cardsById().find(attackerSentId_); sent != gameState_.cardsById().end()) {
        const protocol::CardT& card = sent->second;
        const bool isPending = isAttackingAll_ ? !card.is_attacking && canStillAttack(card) : card.is_attacking && canStillWithdraw(card);
        if (isPending) {
            return; // MTGO has not applied the previous one yet
        }
    }
    const std::optional<Attack> next = isAttackingAll_ ? nextAttacker(gameState_) : nextWithdrawal(gameState_);
    if (!next) {
        isAttackingAll_ = false;
        isCancelAttack_ = false;
        return;
    }
    attackerSentId_ = next->cardId;
    protocol::CommandT command;
    command.kind = protocol::CommandKind::Action;
    command.card_id = next->cardId;
    command.action_id = next->actionId;
    send(command);
}

// The prompt box in the left column: light when the player has to answer, grey while waiting, as in MTGO.
void HasteTable::drawPrompt(const Rect& area) {
    const protocol::GameInfoT& game = gameState_.game();
    const godot::Ref<godot::Font> font = get_theme_default_font();
    const std::vector<PromptButton> buttons = promptButtons();
    const bool isMyTurnToAnswer = !buttons.empty();
    drawBox(*this, area, isMyTurnToAnswer ? Prompt : PromptWaiting, 3, 1, PromptBorder);

    const float x = area.x + 10;
    const float textWidth = area.width - 20;
    // Show the active automation, otherwise steps that pass by themselves look like a bug.
    const bool isYielding = std::ranges::any_of(game.stops, [](const auto& stop) { return stop->is_yield_to_mine || stop->is_yield_to_theirs; });
    const godot::String automation = isOn(protocol::MenuKind::YieldThisTurn) ? "Passing the whole turn (5 clears)"
        : isYielding ? "Passing until the marked step (5 clears)"
        : isOn(protocol::MenuKind::NoPossiblePlay) ? "Passing when there is no play (8)"
        : status_;
    float textTop = area.y + 12;
    if (!automation.is_empty()) {
        draw_string(font, {x, area.y + 22}, automation, godot::HORIZONTAL_ALIGNMENT_LEFT, textWidth, 12, Automation);
        textTop = area.y + 32;
    }
    // The text stays above the buttons; what does not fit scrolls with the mouse wheel.
    const std::vector<Rect> buttonAreas = promptButtonAreas(buttons);
    float textBottom = area.y + area.height - 8;
    for (const Rect& buttonArea : buttonAreas) {
        textBottom = std::min(textBottom, buttonArea.y - 6);
    }
    const std::string text = interaction_.text(gameState_);
    if (text != promptText_) {
        promptText_ = text;
        promptFirstLine_ = 0;
    }
    constexpr int FontSize = 14;
    const int shownLines = std::max(1, static_cast<int>((textBottom - textTop) / font->get_height(FontSize)));
    const int lineCount = drawText(*this, font, symbolImages_, text, {x, textTop, textWidth, 0}, FontSize, shownLines, PromptText, promptFirstLine_);
    promptHiddenLines_ = std::max(0, lineCount - shownLines);
    promptFirstLine_ = std::min(promptFirstLine_, promptHiddenLines_);
    if (promptFirstLine_ > 0) {
        draw_string(font, {area.x + area.width - 16, textTop + 10}, godot::String::utf8("\u25B2"), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Automation);
    }
    if (promptFirstLine_ < promptHiddenLines_) {
        draw_string(font, {area.x + area.width - 16, textBottom - 2}, godot::String::utf8("\u25BC"), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Automation);
    }

    for (std::size_t index = 0; index < buttons.size(); ++index) {
        const Rect& buttonArea = buttonAreas[index];
        const bool isHovered = contains(buttonArea, mousePosition_.x, mousePosition_.y);
        // A raised look: a lighter top, a highlight line above and a dark border.
        const float shade = interaction_.isWaiting() ? 0.15F : isHovered ? 0.1F : 0;
        drawGradient(*this, buttonArea, PromptButtonTop.lightened(shade), PromptButtonBottom.lightened(shade));
        drawBox(*this, buttonArea, {0, 0, 0, 0}, 2, 1, buttons[index].isDefault ? Accent : PromptButtonBorder);
        draw_line({buttonArea.x + 2, buttonArea.y + 1.5F}, {buttonArea.x + buttonArea.width - 2, buttonArea.y + 1.5F}, {1, 1, 1, 0.35F});
        // Shrink the font until the label fits on one line, down to 9 points; below that it wraps to two lines.
        const godot::String label = toGodot(buttons[index].text);
        const float room = buttonArea.width - 16;
        int fontSize = 14;
        while (fontSize > 9 && font->get_string_size(label, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x > room) {
            --fontSize;
        }
        const bool isTwoLines = font->get_string_size(label, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x > room;
        const float labelTop = buttonArea.y + (buttonArea.height - font->get_height(fontSize) * (isTwoLines ? 2.0F : 1.0F)) / 2;
        drawText(*this, font, symbolImages_, buttons[index].text, {buttonArea.x + 8, labelTop, room, 0}, fontSize, 1, White);
    }
}

} // namespace haste
