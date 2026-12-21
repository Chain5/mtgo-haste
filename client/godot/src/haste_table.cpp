#include "haste_table.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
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
#include <godot_cpp/classes/config_file.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/core/memory.hpp>
#include <initializer_list>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "core/frame_writer.h"
#include "core/playable.h"
#include "core/prompt_text.h"
#include "core/table_layout.h"
#include "theme.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

using namespace theme;

const godot::Color Dark(0.04F, 0.05F, 0.06F);

constexpr float DragDistance = 8; // less is a click

constexpr std::array<const char*, 12> StepNames{"Untap", "Upkeep", "Draw", "First Main", "Begin Combat", "Attack",
                                                "Block", "Damage", "End Combat", "Second Main", "End", "Cleanup"};
// In the bar, as MTGO writes them.
constexpr std::array<const char*, 12> StepLabels{"Untap", "Upkeep", "Draw", "Main", "Begin Combat", "Attack",
                                                 "Block", "Damage", "End Combat", "Main", "End", "Cleanup"};
constexpr std::array<const char*, 5> PileNames{"Graveyard", "Exile", "Revealed", "Command and effects", "Sideboard"};

// The entries of the menu that are not MTGO's. Those are numbered by their MenuKind.
// The z index of the stack window: over the chat, the shortcut bar and the cards; its cards one above.
constexpr int StackLayer = 2;

enum ClientMenu {
    ViewSideboard = 100, ViewShortcuts, FullScreen, Close, OpenMenu, OpenChatMenu,
    RedZoneOpen, StepBarShown, Animations, RestoreDefaults, HideChat, HideLog, IgnoreChat
};

// Where the window and the rows were left, from one game to the next.
constexpr const char* SettingsPath = "user://haste.cfg";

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
    loadStones();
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
    set_texture_repeat(TEXTURE_REPEAT_ENABLED); // for the stone of the table
    grain_ = makeGrain();

    stackPanel_ = memnew(godot::Panel);
    // Over everything, the chat too: the last child, for the mouse, and drawn above. The table handles what it gets.
    stackPanel_->set_mouse_filter(MOUSE_FILTER_PASS);
    stackPanel_->set_z_index(StackLayer);
    stackPanel_->set_visible(false);
    godot::Ref<godot::StyleBoxFlat> stackBox;
    stackBox.instantiate();
    stackBox->set_bg_color({0.2F, 0.21F, 0.23F, 0.97F});
    stackBox->set_border_width_all(2);
    stackBox->set_border_color({0.05F, 0.05F, 0.05F});
    stackBox->set_corner_radius_all(6);
    godot::Ref<godot::SystemFont> serif;
    serif.instantiate();
    godot::PackedStringArray serifNames; // MTGO's, on Windows; the others where there is no Georgia
    for (const char* name : {"Georgia", "Times New Roman", "DejaVu Serif", "serif"}) {
        serifNames.push_back(name);
    }
    serif->set_font_names(serifNames);
    serif->set_font_weight(700);
    serif_ = serif;
    stackPanel_->add_theme_stylebox_override("panel", stackBox);
    godot::Label* stackTitle = memnew(godot::Label);
    stackTitle->set_text("The Stack");
    stackTitle->add_theme_font_override("font", serif_);
    stackTitle->add_theme_font_size_override("font_size", 17);
    stackTitle->add_theme_color_override("font_color", Accent);
    godot::Ref<godot::StyleBoxFlat> titleBox;
    titleBox.instantiate();
    titleBox->set_bg_color(Black);
    titleBox->set_content_margin(godot::SIDE_LEFT, 8);
    titleBox->set_corner_radius(godot::CORNER_TOP_LEFT, 5);
    titleBox->set_corner_radius(godot::CORNER_TOP_RIGHT, 5);
    stackTitle->add_theme_stylebox_override("normal", titleBox);
    stackTitle->set_vertical_alignment(godot::VERTICAL_ALIGNMENT_CENTER);
    stackTitle->set_anchors_and_offsets_preset(PRESET_TOP_WIDE);
    stackTitle->set_offset(godot::SIDE_LEFT, 2);
    stackTitle->set_offset(godot::SIDE_RIGHT, -2);
    stackTitle->set_offset(godot::SIDE_TOP, 2);
    stackTitle->set_offset(godot::SIDE_BOTTOM, 30);
    stackPanel_->add_child(stackTitle);
    godot::Label* grip = memnew(godot::Label); // the corner that sizes it
    grip->set_text(godot::String::utf8("\u25E2"));
    grip->add_theme_color_override("font_color", White);
    grip->add_theme_font_size_override("font_size", 12);
    grip->set_anchors_and_offsets_preset(PRESET_BOTTOM_RIGHT);
    grip->set_offset(godot::SIDE_LEFT, -16);
    grip->set_offset(godot::SIDE_TOP, -18);
    stackPanel_->add_child(grip);
    add_child(stackPanel_);

    resultsPanel_ = memnew(ResultsPanel);
    resultsPanel_->set_z_index(StackLayer + 4);
    resultsPanel_->onNext = [this](ResultsPanel::Next next) {
        pressExtra(next == ResultsPanel::Next::Lobby ? Extra::ReturnToLobby : Extra::BeginSideboarding);
    };
    add_child(resultsPanel_);

    shortcutBar_ = memnew(ShortcutBar);
    // Over the hand, as in MTGO, but under the card the mouse is on (z 1).
    shortcutBar_->set_z_index(0);
    shortcutBar_->onKey = [this](godot::Key keycode) { pressShortcut(keycode); };
    shortcutBar_->onExpandedChanged = [this](bool) {
        saveSettings();
        hasChanged_ = true; // its size changes: it goes back to its corner
    };
    add_child(shortcutBar_);
    loadSettings();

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
    preview_->set_z_index(StackLayer + 3); // above the card under the mouse, also in the stack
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

    icons_ = loadIcons();
    // MTGO's toolbar, under the left column.
    const std::array<std::pair<Icon, const char*>, 3> tools{{
        {Icon::Settings, "Menu"}, {Icon::Chat, "Chat"}, {Icon::Keyboard, "Keyboard shortcuts (F1)"}}};
    for (const auto& [icon, tooltip] : tools) {
        godot::Button* button = memnew(godot::Button);
        button->set_button_icon(icons_[static_cast<std::size_t>(icon)]);
        button->set_expand_icon(true);
        button->set_icon_alignment(godot::HORIZONTAL_ALIGNMENT_CENTER);
        button->set_tooltip_text(tooltip);
        button->set_focus_mode(FOCUS_NONE);
        button->add_theme_constant_override("icon_max_width", 30);
        for (const auto& [state, color] : std::initializer_list<std::pair<const char*, godot::Color>>{
                 {"normal", {0.14F, 0.14F, 0.15F}}, {"hover", {0.22F, 0.22F, 0.24F}}, {"pressed", {0.08F, 0.08F, 0.09F}}}) {
            godot::Ref<godot::StyleBoxFlat> box;
            box.instantiate();
            box->set_bg_color(color);
            box->set_border_width_all(1);
            box->set_border_color({0.36F, 0.37F, 0.4F});
            box->set_corner_radius_all(3);
            box->set_content_margin_all(6);
            button->add_theme_stylebox_override(state, box);
        }
        toolbarButtons_.push_back(button);
        add_child(button);
    }
    toolbarButtons_[0]->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(OpenMenu)));
    toolbarButtons_[1]->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(OpenChatMenu)));
    toolbarButtons_[2]->connect("pressed", callable_mp(this, &HasteTable::onMenuPressed).bind(static_cast<int>(ViewShortcuts)));

    fullScreenButton_ = memnew(godot::Button);
    fullScreenButton_->set_focus_mode(FOCUS_NONE);
    fullScreenButton_->set_flat(true);
    fullScreenButton_->add_theme_constant_override("icon_max_width", 18); // as big as the cross beside it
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
    closeButton_->set_focus_mode(FOCUS_NONE); // the keys are for the game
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
        loadStones(); // the agent copies them when it draws its first card: maybe after the client has started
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
            // A clock or a life total alone does not change what the player can do.
            if (update->is_snapshot() || update->game() != nullptr || (update->cards() != nullptr && !update->cards()->empty())
                || (update->removed_card_ids() != nullptr && !update->removed_card_ids()->empty())) {
                interaction_.onTableChanged(gameState_);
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
        hasChanged_ = true;
    } else if (const protocol::Sideboarding* sideboarding = envelope.message_as_Sideboarding()) {
        sideboard_.apply(*sideboarding);
        hasChanged_ = true;
    }
}

void HasteTable::_gui_input(const godot::Ref<godot::InputEvent>& event) {
    if (const godot::Ref<godot::InputEventMouseMotion> motion = event; motion.is_valid()) {
        const godot::Vector2 lastPosition = mousePosition_;
        mousePosition_ = motion->get_position();
        if (columnDrag_) {
            const float width = get_size().x;
            if (*columnDrag_ == 0) {
                leftShare_ = std::clamp(mousePosition_.x / width, MinLeftShare, MaxLeftShare);
            } else {
                rightShare_ = std::clamp(1 - mousePosition_.x / width, MinRightShare, MaxRightShare);
            }
            hasChanged_ = true;
            return;
        }
        showCursor();
        if (stackDrag_) {
            Rect area = stackDrag_->startArea;
            const godot::Vector2 moved = mousePosition_ - stackDrag_->start;
            if (stackDrag_->isResize) {
                area.width += moved.x;
                area.height += moved.y;
            } else {
                area.x += moved.x;
                area.y += moved.y;
            }
            const godot::Vector2 size = get_size();
            stackShare_ = godot::Rect2(area.x / size.x, area.y / size.y, area.width / size.x, area.height / size.y);
            hasChanged_ = true;
            return;
        }
        drag(mousePosition_);
        // What lights under the mouse: the buttons of the prompt, the lock of the steps.
        const auto isOverButton = [&](const godot::Vector2& position) {
            return contains(layout_.promptArea, position.x, position.y) || contains(layout_.stepLock, position.x, position.y);
        };
        if (isOverButton(lastPosition) || isOverButton(mousePosition_)) {
            queue_redraw();
        }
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
        if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT && (stackDrag_ || columnDrag_)) {
            stackDrag_.reset();
            columnDrag_.reset();
            saveSettings();
        } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT) {
            drop(mouse->get_position());
        }
        return;
    }
    chatPanel_->stopWriting();
    shortcuts_->set_visible(false);
    if (mouse->get_button_index() == godot::MOUSE_BUTTON_RIGHT) {
        rightClick(mouse->get_position());
    } else if (mouse->get_button_index() == godot::MOUSE_BUTTON_LEFT) {
        columnDrag_ = columnEdgeAt(mouse->get_position());
        if (!columnDrag_ && !startStackDrag(mouse->get_position()) && !startDrag(mouse->get_position())) {
            click(mouse->get_position().x, mouse->get_position().y);
        }
    } else if ((mouse->get_button_index() == godot::MOUSE_BUTTON_WHEEL_UP || mouse->get_button_index() == godot::MOUSE_BUTTON_WHEEL_DOWN)
               && contains(layout_.promptArea, mouse->get_position().x, mouse->get_position().y)) {
        const int step = mouse->get_button_index() == godot::MOUSE_BUTTON_WHEEL_UP ? -1 : 1;
        promptFirstLine_ = std::clamp(promptFirstLine_ + step, 0, promptHiddenLines_);
        queue_redraw();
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
        areStepsLocked_ = !areStepsLocked_;
        hoveredStepHalf_.reset();
        saveSettings();
    } else if (isOnStackWindow && cardAt(layout_, x, y) == 0) {
        return; // between the cards of the stack, not on the table under it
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
    menu_->add_separator("Display Settings:");
    const auto addCheck = [&](int id, const godot::String& text, bool isOn) {
        menu_->add_check_item(text, id);
        menu_->set_item_checked(-1, isOn);
    };
    addCheck(RedZoneOpen, "Keep the \"Red Zone\" always open", isRedZoneAlwaysOpen_);
    addCheck(StepBarShown, "Show Phase Ladder", isStepBarShown_);
    addCheck(Animations, "Enable Animations", areAnimationsOn_);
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

// MTGO's menu of the chat button.
void HasteTable::openChatMenu(const godot::Vector2& position) {
    menu_->clear();
    menu_->reset_size();
    for (const auto& [id, text, isOn] : std::initializer_list<std::tuple<int, const char*, bool>>{
             {HideChat, "Hide Chat", !isChatShown_}, {HideLog, "Hide Game Log", !isLogShown_}, {IgnoreChat, "Ignore Chat", isIgnoringChat_}}) {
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
        isRedZoneAlwaysOpen_ = !isRedZoneAlwaysOpen_;
        break;
    case StepBarShown:
        isStepBarShown_ = !isStepBarShown_;
        break;
    case Animations:
        areAnimationsOn_ = !areAnimationsOn_;
        break;
    case RestoreDefaults:
        isRedZoneAlwaysOpen_ = false;
        isStepBarShown_ = true;
        areAnimationsOn_ = true;
        stackShare_.reset();
        leftShare_ = TableOptions{}.leftShare;
        rightShare_ = TableOptions{}.rightShare;
        break;
    case HideChat:
        isChatShown_ = !isChatShown_;
        break;
    case HideLog:
        isLogShown_ = !isLogShown_;
        break;
    case IgnoreChat:
        isIgnoringChat_ = !isIgnoringChat_;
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
    if (id >= RedZoneOpen && id <= IgnoreChat) { // a setting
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

// Not while the player writes: there it is a letter.
bool HasteTable::isKeyHeld(godot::Key key) const {
    return !chatPanel_->isWriting() && !choicePanel_->isWriting() && godot::Input::get_singleton()->is_key_pressed(key);
}

std::optional<HasteTable::StepHalf> HasteTable::stepHalfAt(const godot::Vector2& position) const {
    if (areStepsLocked_) {
        return std::nullopt;
    }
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
    if (contains(layout_.stepLock, position.x, position.y)) {
        return areStepsLocked_ ? "The stops are locked: click to change them again" : "Lock the stops, so that a click does not change them";
    }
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
    // As MTGO: blue on what is on the stack and on its source, orange on its targets.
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
    if (isGameOver() && !isSideboardBegun_) {
        sideboardPanel_->set_visible(false); // first the Results, as in MTGO
    }
}

// Once, when the game ends; the player may close it. Its button follows what MTGO offers next.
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
        resultsPanel_->show(text, next); // the sideboarding, or the end of the match, may come after the end of the game
    }
    const Rect& field = layout_.localField;
    resultsPanel_->reset_size();
    resultsPanel_->set_size({std::min(420.0F, field.width * 0.6F), 0});
    resultsPanel_->set_position({field.x + (field.width - resultsPanel_->get_size().x) / 2, field.y - resultsPanel_->get_size().y / 2});
}

void HasteTable::updatePreview(double delta) {
    const std::int32_t cardId = sideboard_.isOpen() || stackDrag_ || columnDrag_ ? 0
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
    // A drag, or a click that may become one, starts the wait over.
    const bool isHolding = godot::Input::get_singleton()->is_mouse_button_pressed(godot::MOUSE_BUTTON_LEFT) || stackDrag_ || columnDrag_;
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
    // A new game: the order of the old hand means nothing
    if (gameState_.game().game_id != shownGameId_) {
        shownGameId_ = gameState_.game().game_id;
        cardImages_.trim();
        handOrder_.clear();
        isSideboardBegun_ = false;
    }
    layout_ = layoutTable(gameState_, get_size().x, get_size().y, openPile_, pileRow_, handOrder_, stackWindow(), tableOptions());
    const Rect& chatArea = layout_.chatArea;
    chatPanel_->set_position({chatArea.x, chatArea.y});
    chatPanel_->set_size({chatArea.width, chatArea.height});
    const Rect& field = layout_.opponentField;
    choicePanel_->set_position({field.x + field.width * 0.2F, get_size().y * 0.12F});
    choicePanel_->set_size({field.width * 0.6F, 0}); // a number needs no more; for a list, see ChoicePanel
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
    stackPanel_->set_visible(layout_.stackArea.width > 0);
    showStackWindow();
    const float titleHeight = layout_.titleBar.height;
    for (godot::Button* button : {fullScreenButton_, closeButton_}) {
        const float slot = button == closeButton_ ? 1 : 2;
        button->set_position({-slot * (titleHeight + 12), 0});
        button->set_size({titleHeight + 12, titleHeight});
    }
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
        // The stack follows its window at once, while it is dragged.
        // Also the triggers waiting to go on the stack: they are in its window too.
        const bool isInStack = isInStackWindow(card.zone);
        const bool isInstant = !areAnimationsOn_ || (stackDrag_ && isInStack);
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
        return std::nullopt; // the title bar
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

// Held by its title it moves, by its corner it grows.
HasteTable::StackGrip HasteTable::stackGripAt(const godot::Vector2& position) const {
    constexpr float TitleHeight = 32;
    constexpr float CornerSize = 18;
    const Rect& area = layout_.stackArea;
    if (area.width == 0 || !contains(area, position.x, position.y)) {
        return StackGrip::None;
    }
    if (position.x > area.x + area.width - CornerSize && position.y > area.y + area.height - CornerSize) {
        return StackGrip::Corner;
    }
    return position.y < area.y + TitleHeight ? StackGrip::Title : StackGrip::None;
}

bool HasteTable::startStackDrag(const godot::Vector2& position) {
    const StackGrip grip = stackGripAt(position);
    if (grip == StackGrip::None) {
        return false;
    }
    stackDrag_ = StackDrag{grip == StackGrip::Corner, position, layout_.stackArea};
    return true;
}

// The arrows of the edges and of the stack's corner, also while they are dragged.
void HasteTable::showCursor() {
    CursorShape shape = CURSOR_ARROW;
    if (columnDrag_ || columnEdgeAt(mousePosition_)) {
        shape = CURSOR_HSIZE;
    } else if ((stackDrag_ && stackDrag_->isResize) || (!stackDrag_ && stackGripAt(mousePosition_) == StackGrip::Corner)) {
        shape = CURSOR_FDIAGSIZE;
    }
    set_default_cursor_shape(shape);
    stackPanel_->set_default_cursor_shape(shape); // the mouse is on it, not on the table
}

std::optional<Rect> HasteTable::stackWindow() const {
    if (!stackShare_) {
        return std::nullopt;
    }
    const godot::Vector2 size = get_size();
    return Rect{stackShare_->position.x * size.x, stackShare_->position.y * size.y, stackShare_->size.x * size.x, stackShare_->size.y * size.y};
}

void HasteTable::loadSettings() {
    godot::Ref<godot::ConfigFile> settings;
    settings.instantiate();
    if (settings->load(SettingsPath) != godot::OK) {
        return;
    }
    areStepsLocked_ = settings->get_value("table", "steps_locked", false);
    isRedZoneAlwaysOpen_ = settings->get_value("table", "red_zone_open", false);
    isStepBarShown_ = settings->get_value("table", "phase_ladder", true);
    areAnimationsOn_ = settings->get_value("table", "animations", true);
    isChatShown_ = settings->get_value("chat", "chat_shown", true);
    isLogShown_ = settings->get_value("chat", "log_shown", true);
    isIgnoringChat_ = settings->get_value("chat", "ignoring", false);
    shortcutBar_->setExpanded(settings->get_value("table", "shortcut_bar", true));
    leftShare_ = settings->get_value("table", "left_column", leftShare_);
    rightShare_ = settings->get_value("table", "chat_column", rightShare_);
    const godot::Variant stack = settings->get_value("table", "stack_window", godot::Variant());
    if (stack.get_type() == godot::Variant::RECT2) {
        stackShare_ = stack;
    }
}

void HasteTable::saveSettings() {
    godot::Ref<godot::ConfigFile> settings;
    settings.instantiate();
    settings->set_value("table", "steps_locked", areStepsLocked_);
    settings->set_value("table", "red_zone_open", isRedZoneAlwaysOpen_);
    settings->set_value("table", "phase_ladder", isStepBarShown_);
    settings->set_value("table", "animations", areAnimationsOn_);
    settings->set_value("chat", "chat_shown", isChatShown_);
    settings->set_value("chat", "log_shown", isLogShown_);
    settings->set_value("chat", "ignoring", isIgnoringChat_);
    settings->set_value("table", "shortcut_bar", shortcutBar_->isExpanded());
    if (stackShare_) {
        settings->set_value("table", "stack_window", *stackShare_);
    }
    settings->set_value("table", "left_column", leftShare_);
    settings->set_value("table", "chat_column", rightShare_);
    settings->save(SettingsPath);
}

// A key of the shortcut bar, clicked: as if it were pressed.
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
    drawStepBar();
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        drawPlayer(player, panelOf(player));
    }
    drawPileIcons();
    drawGraveyardEdges();
    drawPrompt(layout_.promptArea);
    if (isDragging()) {
        drawBox(*this, withMargin(layout_.localField, 4), withAlpha(Accent, 0.12F), 6, 2, withAlpha(Accent, 0.7F));
    }
}

int HasteTable::drawText(const std::string& text, const Rect& area, int fontSize, int maxLines, const godot::Color& color, int firstLine) {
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
        if (piece.text == "\n" || line < firstLine || line >= firstLine + maxLines) {
            x += piece.text == "\n" ? 0 : width;
            continue; // counted, not drawn
        }
        const float top = area.y + static_cast<float>(line - firstLine) * lineHeight;
        if (picture.is_valid()) {
            draw_texture_rect(picture, {area.x + x, top + (lineHeight - symbolSize) / 2, symbolSize, symbolSize}, false);
        } else {
            draw_string(font, {area.x + x, top + ascent}, word, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize, color);
        }
        x += width;
    }
    return x > 0 ? line + 1 : line;
}

void HasteTable::drawStone(const Rect& area, const godot::Color& color, float grainAlpha, const godot::Ref<godot::Texture2D>& stone) {
    if (stone.is_valid()) {
        draw_texture_rect(stone, toGodot(area), true);
        return;
    }
    draw_rect(toGodot(area), color);
    draw_texture_rect(grain_, toGodot(area), true, withAlpha(color.lightened(0.45F), grainAlpha));
}

// The match, as in the title of MTGO's window. The buttons of the window are on its right.
void HasteTable::drawTitleBar() {
    const Rect& bar = layout_.titleBar;
    drawGradient(*this, bar, {0.24F, 0.25F, 0.27F}, {0.13F, 0.13F, 0.14F});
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

// The sections of the left column and the hand, each in its dark frame, as MTGO's.
void HasteTable::drawFrames() {
    const godot::Color fill(0.1F, 0.1F, 0.11F);
    const godot::Color border(0.25F, 0.26F, 0.28F);
    std::vector<Rect> sections{layout_.opponentPanel, layout_.promptArea, layout_.localPanel, layout_.toolbar};
    for (const PilePlace& place : layout_.piles) {
        if (place.fan.width > 0) {
            sections.push_back(place.fan);
        }
    }
    for (const Rect& section : sections) {
        drawBox(*this, withMargin(section, -4), fill, 3, 1, border);
    }
    drawBox(*this, withMargin(layout_.handArea, -5), {0.12F, 0.12F, 0.13F}, 3, 1, border);
}

// The battlefield of who plays the turn is light, the other dark, both of stone. In combat the red zone is between them.
void HasteTable::drawFields() {
    for (const auto& [seat, player] : gameState_.playersBySeat()) {
        const bool isAtTheBottom = &panelOf(player) == &layout_.localPanel;
        const Rect field = withMargin(isAtTheBottom ? layout_.localField : layout_.opponentField, 3);
        const bool isActive = gameState_.game().active_seat == seat;
        drawStone(field, isActive ? FieldOfActive : FieldOfOther, 0.2F, isActive ? activeFieldStone_ : fieldStone_);
        // A raised edge: dark outside, light inside.
        drawBox(*this, field, {0, 0, 0, 0}, 6, 2, {0, 0, 0, 0.55F});
        drawBox(*this, withMargin(field, 3), {0, 0, 0, 0}, 6, 1, withAlpha(FieldBorder, 0.85F));
    }
    if (const Rect& zone = layout_.redZone; zone.height > 0) {
        drawStone(zone, {0.32F, 0.03F, 0.04F}, 0.55F, combatStone_);
        for (const float y : {zone.y, zone.y + zone.height}) {
            draw_line({zone.x, y}, {zone.x + zone.width, y}, {0.13F, 0.01F, 0.01F}, 3);
        }
    }
}

void HasteTable::showStackWindow() {
    const Rect& area = layout_.stackArea;
    move_child(stackPanel_, get_child_count() - 1); // the first to get the mouse
    stackPanel_->set_position({area.x, area.y});
    stackPanel_->set_size({area.width, area.height});
}

// In every step two triangles: above, where the player stops in the opponent's turn; below, in their own.
void HasteTable::drawStepBar() {
    if (layout_.stepBar.height == 0) {
        return; // hidden in the settings
    }
    const protocol::GameInfoT& game = gameState_.game();
    const Rect bar{layout_.turnArea.x, layout_.turnArea.y, layout_.stepLock.x + layout_.stepLock.width - layout_.turnArea.x, layout_.turnArea.height};
    drawGradient(*this, bar, {0.15F, 0.15F, 0.16F}, StepBar);
    draw_line({bar.x, bar.y + 0.5F}, {bar.x + bar.width, bar.y + 0.5F}, {0.32F, 0.32F, 0.34F});
    const Rect& turn = layout_.turnArea;
    const auto activePlayer = gameState_.playersBySeat().find(game.active_seat);
    const int turnFontSize = static_cast<int>(turn.height * 0.42F);
    draw_string(serif_, {turn.x + 8, turn.y + turn.height / 2 + static_cast<float>(turnFontSize) * 0.36F},
                godot::vformat("Turn %d: %s", game.turn, activePlayer != gameState_.playersBySeat().end() ? toGodot(activePlayer->second.name) : ""),
                godot::HORIZONTAL_ALIGNMENT_LEFT, turn.width - 8, turnFontSize, White);

    const std::array<Rect, 12> steps = layoutSteps(layout_.stepBar);
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const Rect& step = steps[index];
        const auto phase = static_cast<protocol::Phase>(index + 1);
        const bool isCurrent = game.phase == phase;
        if (isCurrent) {
            const Rect pill{step.x + 4, step.y + step.height * 0.14F, step.width - 8, step.height * 0.72F};
            const int radius = static_cast<int>(pill.height / 2);
            for (int ring = 3; ring >= 1; --ring) { // the orange halo
                drawBox(*this, withMargin(pill, -static_cast<float>(ring) * 1.5F), {0, 0, 0, 0}, radius + ring * 2, 2,
                        withAlpha(CurrentStep, 0.18F));
            }
            drawGradient(*this, withMargin(pill, 2), {0.2F, 0.2F, 0.21F}, Black);
            drawBox(*this, pill, {0, 0, 0, 0}, radius, 2, CurrentStep);
        }
        int fontSize = static_cast<int>(step.height * 0.4F);
        const int minFontSize = static_cast<int>(step.height * 0.3F); // smaller, nobody reads it
        while (fontSize > minFontSize && serif_->get_string_size(StepLabels[index], godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x > step.width - 6) {
            --fontSize; // "Begin Combat" whole, as MTGO writes it
        }
        draw_string(serif_, {step.x, step.y + step.height / 2 + static_cast<float>(fontSize) * 0.36F}, StepLabels[index],
                    godot::HORIZONTAL_ALIGNMENT_CENTER, step.width, fontSize, isCurrent ? White : StepText);

        const auto stop = std::ranges::find_if(game.stops, [&](const auto& candidate) { return candidate->phase == phase; });
        if (stop == game.stops.end() || index == 0 || index + 1 == steps.size()) {
            continue;
        }
        for (const bool isMine : {false, true}) {
            const bool isSet = isMine ? (*stop)->is_set_on_mine : (*stop)->is_set_on_theirs;
            const bool isYield = isMine ? (*stop)->is_yield_to_mine : (*stop)->is_yield_to_theirs;
            const bool isHovered = hoveredStepHalf_ == StepHalf{phase, isMine};
            const godot::Color color = isYield ? ChosenTarget : isSet ? White : godot::Color(1, 1, 1, isHovered ? 0.5F : 0.12F);
            const float middle = step.x + step.width / 2;
            const float size = step.height * 0.14F;
            const float tip = isMine ? step.y + step.height - size : step.y + size; // pointing at the bar, from its edges
            const float base = isMine ? step.y + step.height : step.y;
            godot::PackedVector2Array triangle;
            triangle.push_back({middle, tip});
            triangle.push_back({middle + size * 1.3F, base});
            triangle.push_back({middle - size * 1.3F, base});
            draw_colored_polygon(triangle, color);
        }
    }

    const Rect lock = withMargin(layout_.stepLock, layout_.stepLock.height * 0.22F);
    const bool isHovered = contains(layout_.stepLock, mousePosition_.x, mousePosition_.y);
    draw_texture_rect(icons_[static_cast<std::size_t>(areStepsLocked_ ? Icon::Locked : Icon::Unlocked)], toGodot(lock), false,
                      areStepsLocked_ || isHovered ? White : StepText);
}

namespace {

// MTGO's blue badges: a shield, a diamond, an eye.
godot::PackedVector2Array shieldOf(const Rect& area) {
    godot::PackedVector2Array shape;
    const float x = area.x;
    const float y = area.y;
    const float w = area.width;
    const float h = area.height;
    for (const auto& [px, py] : std::initializer_list<std::pair<float, float>>{
             {0.08F, 0.12F}, {0.5F, 0}, {0.92F, 0.12F}, {0.92F, 0.55F}, {0.78F, 0.8F}, {0.5F, 1}, {0.22F, 0.8F}, {0.08F, 0.55F}}) {
        shape.push_back({x + px * w, y + py * h});
    }
    return shape;
}

godot::PackedVector2Array diamondOf(const Rect& area) {
    godot::PackedVector2Array shape;
    shape.push_back({area.x + area.width / 2, area.y});
    shape.push_back({area.x + area.width, area.y + area.height / 2});
    shape.push_back({area.x + area.width / 2, area.y + area.height});
    shape.push_back({area.x, area.y + area.height / 2});
    return shape;
}

godot::PackedVector2Array eyeOf(const Rect& area) {
    godot::PackedVector2Array shape;
    constexpr int Points = 24;
    for (int index = 0; index < Points; ++index) {
        const float angle = static_cast<float>(index) * 6.2831853F / Points;
        shape.push_back({area.x + area.width / 2 + std::cos(angle) * area.width / 2,
                         area.y + area.height / 2 + std::sin(angle) * area.height * 0.36F});
    }
    return shape;
}

void drawBadgeShape(godot::CanvasItem& canvas, const godot::PackedVector2Array& shape, const godot::Color& border) {
    canvas.draw_colored_polygon(shape, BadgeBottom);
    godot::PackedVector2Array outline = shape;
    outline.push_back(shape[0]);
    canvas.draw_polyline(outline, border, 1.5F, true);
}

} // namespace

// The color tells that one of the cards of a pile can be chosen or used.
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
                border = {0.55F, 1, 1};
            }
        }
        if (openPile_ == place.pile) {
            border = White;
        }
        const float side = std::min(place.icon.width, place.icon.height) * 0.92F;
        const Rect badge{place.icon.x + (place.icon.width - side) / 2, place.icon.y + (place.icon.height - side) / 2, side, side};
        drawBadgeShape(*this, place.pile.kind == PileKind::Revealed ? eyeOf(badge) : shieldOf(badge), border);
        if (place.pile.kind == PileKind::Exile) { // MTGO crosses it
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

// Only the newest card of a graveyard is shown: the edges of the others, behind it, tell that there are more.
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
                    {0.12F, 0.12F, 0.13F}, static_cast<int>(top->height * 0.03F), 1, {0.55F, 0.57F, 0.6F});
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
    chatPanel_->setOptions(isChatShown_, isLogShown_, isIgnoringChat_, localName);
    chatPanel_->showLines(gameState_.chatLines(), symbolImages_);
}

const Rect& HasteTable::panelOf(const protocol::PlayerT& player) const {
    const bool hasLocalPlayer =
        std::ranges::any_of(gameState_.playersBySeat(), [](const auto& entry) { return entry.second.is_local; });
    const bool isAtTheBottom = hasLocalPlayer ? player.is_local : player.seat == 1;
    return isAtTheBottom ? layout_.localPanel : layout_.opponentPanel;
}

// As MTGO: the clock and the counts in blue badges, the avatar with the name under it and the life on it.
// The clock, the library in a diamond and the hand in a shield, as MTGO's.
void HasteTable::drawCounts(const protocol::PlayerT& player, const PanelLayout& panel) {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    const Rect& counts = panel.counts;
    // Whose clock runs is who has to act.
    const int clockSeconds = shownClockSeconds(player);
    const bool isClockRunning = gameState_.game().clock_seat == player.seat;
    const Rect clock = withMargin({counts.x, counts.y, counts.width * 0.46F, counts.height}, 2);
    const int clockFontSize = static_cast<int>(clock.height * 0.66F);
    drawBox(*this, clock, isClockRunning ? godot::Color(0.13F, 0.48F, 1) : godot::Color(0.07F, 0.07F, 0.08F), static_cast<int>(clock.height / 2), 2,
            isClockRunning ? godot::Color(0.75F, 0.87F, 1) : godot::Color(0.5F, 0.2F, 0.16F));
    draw_string(font, {clock.x, clock.y + clock.height / 2 + static_cast<float>(clockFontSize) * 0.36F},
                godot::vformat("%d:%02d", clockSeconds / 60, clockSeconds % 60), godot::HORIZONTAL_ALIGNMENT_CENTER, clock.width,
                clockFontSize, isClockRunning ? White : godot::Color(0.82F, 0.82F, 0.84F));

    const float side = counts.height;
    const godot::Color border = BadgeTop.lightened(0.35F);
    const auto drawCount = [&](const godot::PackedVector2Array& shape, const Rect& area, int count) {
        drawBadgeShape(*this, shape, border);
        const int fontSize = static_cast<int>(area.height * 0.56F);
        const godot::Vector2 baseline(area.x, area.y + area.height / 2 + static_cast<float>(fontSize) * 0.36F);
        draw_string(font, baseline, godot::String::num_int64(count), godot::HORIZONTAL_ALIGNMENT_CENTER, area.width, fontSize, White);
    };
    const Rect library{counts.x + counts.width * 0.52F, counts.y, side * 1.25F, side};
    const Rect hand{counts.x + counts.width * 0.52F + side * 1.45F, counts.y + side * 0.04F, side * 0.92F, side * 0.92F};
    drawCount(diamondOf(library), library, player.library_count);
    drawCount(shieldOf(hand), hand, player.hand_count);
}

// MTGO's blue arrowhead with a sight in it, over the top of a picture.
// As MTGO: the counts on top, the square avatar with the name under it and the life on it, the piles under it.
void HasteTable::drawPlayer(const protocol::PlayerT& player, const Rect& area) {
    const godot::Ref<godot::Font> font = get_theme_default_font();
    const PanelLayout panel = layoutPanel(area);
    const bool isActive = gameState_.game().active_seat == player.seat;
    drawCounts(player, panel);

    const Rect& avatar = panel.avatar;
    const Rect& picture = panel.picture;
    drawBox(*this, avatar, Black, 6, isActive ? 3 : 1, isActive ? Accent : godot::Color(0.3F, 0.32F, 0.36F));
    godot::Ref<godot::Texture2D> texture = avatarImages_.find(player.avatar_id);
    if (texture.is_null()) {
        texture = avatarImages_.find(0); // of who has none
    }
    if (texture.is_valid()) {
        // The pictures are square, and so is the place: a side that is not would be cut, half on each side.
        const godot::Vector2 size = texture->get_size();
        const float shownSide = std::min(size.x, size.y);
        draw_texture_rect_region(texture, toGodot(picture), {(size - godot::Vector2(shownSide, shownSide)) / 2, {shownSide, shownSide}});
    } else {
        drawGradient(*this, picture, {0.2F, 0.23F, 0.28F}, {0.12F, 0.14F, 0.17F});
    }
    drawGradient(*this, {picture.x, picture.y + picture.height * 0.55F, picture.width, picture.height * 0.45F}, {0, 0, 0, 0}, {0, 0, 0, 0.55F});

    const float nameHeight = avatar.y + avatar.height - (picture.y + picture.height);
    const int nameSize = static_cast<int>(std::min(nameHeight * 0.62F, 15.0F));
    draw_string(font, {avatar.x, picture.y + picture.height + nameHeight / 2 + static_cast<float>(nameSize) * 0.36F}, toGodot(player.name),
                godot::HORIZONTAL_ALIGNMENT_CENTER, avatar.width, nameSize, White);
    const int lifeSize = static_cast<int>(picture.height * 0.5F);
    const godot::String life = godot::String::num_int64(player.life);
    const godot::Vector2 lifePosition(picture.x, picture.y + picture.height * 0.93F);
    const float lifeWidth = picture.width - picture.width * 0.06F;
    draw_string(serif_, lifePosition + godot::Vector2(3, 3), life, godot::HORIZONTAL_ALIGNMENT_RIGHT, lifeWidth, lifeSize, {0, 0, 0, 0.75F});
    draw_string_outline(serif_, lifePosition, life, godot::HORIZONTAL_ALIGNMENT_RIGHT, lifeWidth, lifeSize, 5, {0, 0, 0, 0.9F});
    draw_string(serif_, lifePosition, life, godot::HORIZONTAL_ALIGNMENT_RIGHT, lifeWidth, lifeSize,
                player.life <= 5 ? godot::Color(1, 0.42F, 0.36F) : White);

    const float unit = picture.height / 100;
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
    drawText(marks, {picture.x + 6, picture.y + 6 * unit, picture.width - 12, 0}, static_cast<int>(11 * unit), 2, White);
    std::string mana;
    for (const auto& pool : player.mana) {
        mana += std::to_string(pool->amount) + "{" + "?WUBRGC"[static_cast<std::size_t>(pool->color)] + "}  "; // in the order of Color
    }
    drawText(mana, {picture.x + 6, picture.y + 30 * unit, picture.width * 0.5F, 0}, static_cast<int>(12 * unit), 2, White);

    const int timesChosen = interaction_.timesChosen(player.target_id);
    const std::optional<Interaction::Damage> damage = interaction_.damageOn(player.target_id);
    if (const auto mark = marks_.find(player.target_id); mark != marks_.end()) {
        drawMark(*this, mark->second, {picture.x + picture.width * 0.3F, picture.y + picture.height * 0.06F}, picture.width * 0.42F);
    }
    if (timesChosen > 1) {
        draw_string(font, {picture.x + 10, picture.y + 40 * unit}, godot::vformat("x%d", timesChosen), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 24, ChosenTarget);
    }
    if (timesChosen > 0) {
        draw_rect(toGodot(avatar), ChosenTarget, false, 4);
    } else if (interaction_.isLegalTarget(player.target_id) || damage) {
        draw_rect(toGodot(avatar), LegalTarget, false, 4);
    }
    if (damage) {
        drawDamage(*this, font, toGodot(layoutDamage(area)), *damage);
    }
}

bool HasteTable::isGameOver() const {
    return gameState_.hasSnapshot() && gameState_.game().status == protocol::GameStatus::Finished;
}

// MTGO's options, then ours: at the end of the game, to change the deck or to leave.
std::vector<HasteTable::PromptButton> HasteTable::promptButtons() const {
    std::vector<PromptButton> buttons;
    for (const Interaction::Button& button : interaction_.buttons(gameState_)) {
        buttons.push_back({button.text, button.isDefault, Extra::None});
    }
    if (gameState_.game().phase == protocol::Phase::DeclareAttackers && !isAttackingAll_ && nextAttacker()) {
        buttons.push_back({"Attack All", false, Extra::AttackAll});
    }
    if (isGameOver() && gameState_.game().is_match_over) {
        buttons.push_back({"Return to Lobby", true, Extra::ReturnToLobby});
    } else if (isGameOver() && sideboard_.isOpen() && !isSideboardBegun_) {
        buttons.push_back({"Begin Sideboard", true, Extra::BeginSideboarding});
    }
    return buttons;
}

// MTGO's buttons are as wide as their text, on the left.
std::vector<Rect> HasteTable::promptButtonAreas(const std::vector<PromptButton>& buttons) const {
    constexpr float Padding = 24;
    constexpr float MinWidth = 90;
    std::vector<Rect> areas = layoutButtons(layout_.promptArea, buttons.size());
    const godot::Ref<godot::Font> font = get_theme_default_font();
    for (std::size_t index = 0; index < areas.size(); ++index) {
        const float textWidth = font->get_string_size(toGodot(buttons[index].text), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 14).x;
        areas[index].width = std::min(areas[index].width, std::max(MinWidth, textWidth + Padding));
        areas[index].height -= 4; // smaller, and apart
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
        get_tree()->quit(); // MTGO is the lobby
    } else if (extra == Extra::AttackAll) {
        isAttackingAll_ = true;
        attackerSentId_ = 0;
        attackNext();
        queue_redraw();
    }
}

std::optional<std::pair<std::int32_t, std::uint32_t>> HasteTable::nextAttacker() const {
    std::optional<std::pair<std::int32_t, std::uint32_t>> found;
    for (const auto& [cardId, card] : gameState_.cardsById()) {
        if (card.zone != protocol::Zone::Battlefield || card.is_attacking) {
            continue;
        }
        for (const auto& action : card.actions) {
            if (!action->name.starts_with("Attack ") || !action->confirm_text.empty() || action->must_use_mtgo) {
                continue; // an attack with a cost is the player's to pay
            }
            const bool isAtPlayer = std::ranges::any_of(gameState_.playersBySeat(), [&](const auto& entry) {
                return action->name == "Attack " + entry.second.name;
            });
            if (isAtPlayer) {
                return std::pair{cardId, action->id};
            }
            if (!found) {
                found = {cardId, action->id}; // a planeswalker, if nothing else
            }
        }
    }
    return found;
}

void HasteTable::attackNext() {
    if (!isAttackingAll_) {
        return;
    }
    if (gameState_.game().phase != protocol::Phase::DeclareAttackers) {
        isAttackingAll_ = false;
        return;
    }
    if (const auto sent = gameState_.cardsById().find(attackerSentId_); sent != gameState_.cardsById().end() && !sent->second.is_attacking) {
        const bool canStillAttack = std::ranges::any_of(sent->second.actions, [](const auto& action) { return action->name.starts_with("Attack "); });
        if (canStillAttack) {
            return; // MTGO has not taken it yet
        }
    }
    const auto next = nextAttacker();
    if (!next) {
        isAttackingAll_ = false;
        return;
    }
    attackerSentId_ = next->first;
    protocol::CommandT command;
    command.kind = protocol::CommandKind::Action;
    command.card_id = next->first;
    command.action_id = next->second;
    send(command);
}

// In the left column, light when the player has to answer and grey while they wait, as MTGO's.
void HasteTable::drawPrompt(const Rect& area) {
    const protocol::GameInfoT& game = gameState_.game();
    const godot::Ref<godot::Font> font = get_theme_default_font();
    const std::vector<PromptButton> buttons = promptButtons();
    const bool isMyTurnToAnswer = !buttons.empty();
    drawBox(*this, area, isMyTurnToAnswer ? Prompt : godot::Color(0.66F, 0.67F, 0.69F), 3, 1, {0.42F, 0.44F, 0.48F});

    const float x = area.x + 10;
    const float textWidth = area.width - 20;
    // What MTGO will do by itself: otherwise a step that passes looks like a mistake.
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
    // Over the buttons, never under them: what does not fit scrolls with the wheel.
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
    const int lineCount = drawText(text, {x, textTop, textWidth, 0}, FontSize, shownLines, PromptText, promptFirstLine_);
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
        // Raised: lighter at the top, a light line above and a dark one below.
        const float shade = interaction_.isWaiting() ? 0.15F : isHovered ? 0.1F : 0;
        drawGradient(*this, buttonArea, godot::Color(0.5F, 0.51F, 0.53F).lightened(shade), godot::Color(0.27F, 0.28F, 0.3F).lightened(shade));
        drawBox(*this, buttonArea, {0, 0, 0, 0}, 2, 1, buttons[index].isDefault ? Accent : godot::Color(0.12F, 0.12F, 0.13F));
        draw_line({buttonArea.x + 2, buttonArea.y + 1.5F}, {buttonArea.x + buttonArea.width - 2, buttonArea.y + 1.5F}, {1, 1, 1, 0.35F});
        // The whole label on one line: smaller when it does not fit.
        const godot::String label = toGodot(buttons[index].text);
        const float room = buttonArea.width - 16;
        int fontSize = 14;
        // Let the font be smaller if it doesn't fit
        while (fontSize > 9 && font->get_string_size(label, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x > room) {
            --fontSize;
        }
        const bool isTwoLines = font->get_string_size(label, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x > room;
        const float labelTop = buttonArea.y + (buttonArea.height - font->get_height(fontSize) * (isTwoLines ? 2.0F : 1.0F)) / 2;
        drawText(buttons[index].text, {buttonArea.x + 8, labelTop, room, 0}, fontSize, 1, White);
    }
}

} // namespace haste
