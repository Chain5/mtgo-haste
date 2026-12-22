#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/texture_rect.hpp>

#include "cards/card_images.h"
#include "cards/card_view.h"
#include "common/icons.h"
#include "core/game/sideboard.h"
#include "core/interaction/interaction.h"
#include "core/stream/frame_reader.h"
#include "core/stream/inbox.h"
#include "core/stream/replay.h"
#include "panels/chat_panel.h"
#include "panels/choice_panel.h"
#include "panels/results_panel.h"
#include "panels/shortcut_bar.h"
#include "panels/sideboard_panel.h"
#include "table/stack_window.h"
#include "table/step_bar.h"
#include "table/table_settings.h"

#ifdef _WIN32
#include "pipe/pipe_client.h"
#endif

namespace haste {

// The game table. It plays the game in MTGO through the pipe or, when started with `-- --replay=<file.frames>`, shows a
// recorded game. It owns the game state and routes input; the drawing of the step bar, the player panels and the stack
// window lives in their own files.
class HasteTable : public godot::Control {
    GDCLASS(HasteTable, godot::Control)

public:
    void _ready() override;
    void _process(double delta) override;
    void _draw() override;
    void _gui_input(const godot::Ref<godot::InputEvent>& event) override;
    void _unhandled_key_input(const godot::Ref<godot::InputEvent>& event) override;
    godot::String _get_tooltip(const godot::Vector2& position) const override;
    void _notification(int what);

protected:
    static void _bind_methods() {}

private:
    struct Drag {
        CardPlacement placement; // where the card was when the drag started
        godot::Vector2 start;
        bool hasMoved = false;
    };

    // Prompt buttons that Haste adds to MTGO's options.
    enum class Extra { None, BeginSideboarding, ReturnToLobby, AttackAll, CancelAttacks };

    struct PromptButton {
        std::string text;
        bool isDefault = false;
        Extra extra = Extra::None;
    };

    // Setup.
    void buildNodes();
    void buildShortcutsHelp();
    void buildToolbar();
    void buildWindowButtons();
    void startReplay(const godot::String& path);
    // Loads MTGO's stone textures, which the agent copies. Missing ones are retried on the next call.
    void loadStones();

    // Messages from the agent or the replay.
    void readPipe();
    void handle(const Haste::Protocol::Envelope& envelope);

    // Input.
    void click(float x, float y);
    // On a card it only shows the card big. Elsewhere it cancels what was started or, if nothing was, opens the menu.
    void rightClick(const godot::Vector2& position);
    void pressKey(const godot::InputEventKey& key);
    void pressShortcut(godot::Key keycode);
    void onMouseMotion(const godot::Vector2& position);
    void onMouseWheel(godot::MouseButton button, const godot::Vector2& position);
    // A card in the hand is played when the button is released on the card itself or over the battlefield.
    bool startDrag(const godot::Vector2& position);
    void drag(const godot::Vector2& position);
    void drop(const godot::Vector2& position);
    bool isDragging() const { return drag_ && drag_->hasMoved; }
    void clickCard(std::int32_t cardId, Interaction::Click click = Interaction::Click::Use);
    void reorderHand(std::int32_t cardId, float x);
    // False when there is no damage to divide at (x, y).
    bool clickDamage(float x, float y);
    void cancel();
    // False while the player is typing, when keys are letters.
    bool isKeyHeld(godot::Key key) const;
    // 0 is the edge between the left column and the battlefields, 1 the edge before the chat.
    std::optional<int> columnEdgeAt(const godot::Vector2& position) const;
    void showCursor();

    // Menus.
    void openMenu(const godot::Vector2& position);
    void openChatMenu(const godot::Vector2& position);
    void onMenuPressed(int id);
    void toggleFullScreen();
    // Updates the window button to show what a click does: leave full screen, or enter it.
    void showWindowMode();

    // Commands to the agent.
    void sendCommand(Haste::Protocol::PassMode pass = Haste::Protocol::PassMode::Once);
    void send(Haste::Protocol::CommandT& command);
    void sendMenu(int menuKind); // an int, because Godot signals cannot carry a MenuKind
    void sendStop(const StepHalf& stepHalf, bool isYield);
    void pressExtra(Extra extra);
    // All Attack and Cancel Attacks send one creature at a time, each after MTGO has applied the previous one.
    void attackNext();

    // Updating the nodes from the game state.
    void syncCards();
    void showInteraction();
    void showPictures();
    godot::Ref<godot::Texture2D> pictureOf(const Haste::Protocol::CardT& card);
    void showSideboard();
    // Shown once when the game ends; the player may close it. Its button follows what MTGO offers next.
    void showResults();
    void showLog();
    void openPile(std::optional<Pile> pile, int firstRow = 0);
    void showOpenPile(int childIndex);
    // Shows the card big after hovering for a while, or at once with Q or the right button. Never during a drag.
    void updatePreview(double delta);
    void saveSettings();

    // Drawing.
    void drawTitleBar();
    void drawFrames();
    void drawFields();
    void drawPileIcons();
    void drawGraveyardEdges();
    void drawPlayer(const Haste::Protocol::PlayerT& player);
    void drawPrompt(const Rect& area);
    // MTGO's stone texture when the agent has copied it, otherwise the color with grain on it.
    void drawStone(const Rect& area, const godot::Color& color, float grainAlpha, const godot::Ref<godot::Texture2D>& stone);

    // Queries.
    bool isOn(Haste::Protocol::MenuKind menuKind) const;
    bool isGameOver() const;
    std::vector<PromptButton> promptButtons() const;
    std::vector<Rect> promptButtonAreas(const std::vector<PromptButton>& buttons) const;
    std::optional<StepHalf> stepHalfAt(const godot::Vector2& position) const;
    std::optional<Rect> stackWindowArea() const;
    const Rect& panelOf(const Haste::Protocol::PlayerT& player) const;
    int shownClockSeconds(const Haste::Protocol::PlayerT& player) const;

    GameState gameState_;
    Interaction interaction_;
    Sideboard sideboard_;
    TableLayout layout_;
    TableSettings settings_;
    StackWindow stackWindow_;
    std::unordered_map<std::int32_t, CardView*> cardViews_; // owned by the scene tree
    CardImages cardImages_;
    CardImages symbolImages_; // by TextPiece.symbolId
    CardImages avatarImages_; // by Player.avatar_id
    std::array<godot::Ref<godot::Texture2D>, IconCount> icons_; // by Icon
    std::unordered_set<std::int32_t> playableCardIds_;
    std::optional<Drag> drag_;
    std::optional<CardPlacement> heldCard_; // where the player dropped a card, until MTGO answers
    std::vector<std::int32_t> handOrder_;
    std::optional<Pile> openPile_;
    int pileRow_ = 0;

    // Child nodes, all owned by the scene tree.
    godot::ColorRect* pileBackground_ = nullptr; // behind the cards of the open pile
    godot::Label* pileTitle_ = nullptr; // child of pileBackground_
    godot::TextureRect* preview_ = nullptr; // the card under the mouse, big
    ChatPanel* chatPanel_ = nullptr;
    ChoicePanel* choicePanel_ = nullptr;
    SideboardPanel* sideboardPanel_ = nullptr;
    godot::PopupMenu* menu_ = nullptr;
    godot::ConfirmationDialog* concedeDialog_ = nullptr;
    godot::Label* shortcuts_ = nullptr;
    godot::Button* fullScreenButton_ = nullptr;
    godot::Button* closeButton_ = nullptr;
    std::vector<godot::Button*> toolbarButtons_;
    ResultsPanel* resultsPanel_ = nullptr;
    ShortcutBar* shortcutBar_ = nullptr;

    godot::Ref<godot::Texture2D> grain_;
    // MTGO's stone textures, copied by the agent. Without them, grain_ is drawn over a plain color.
    godot::Ref<godot::Texture2D> fieldStone_;
    godot::Ref<godot::Texture2D> activeFieldStone_;
    godot::Ref<godot::Texture2D> combatStone_;
    godot::Ref<godot::Font> serif_; // MTGO's font for the life totals, the steps and the titles
    // Sources and targets of what is on the stack, cards or players.
    std::unordered_map<std::int32_t, Mark> marks_;
    std::optional<int> columnDrag_; // the edge being dragged
    double hoverSeconds_ = 0;
    // The prompt text scrolls with the mouse wheel when it does not fit above the buttons.
    int promptFirstLine_ = 0;
    int promptHiddenLines_ = 0; // set by drawPrompt: how far the text can scroll
    std::string promptText_; // the text promptFirstLine_ refers to
    bool isAttackingAll_ = false;
    bool isCancelAttack_ = false;
    std::int32_t attackerSentId_ = 0; // the last creature sent by All Attack or Cancel Attacks
    bool isSideboardBegun_ = false; // set after the game results
    std::int32_t resultsGameId_ = 0; // the game whose results were shown
    std::optional<StepHalf> hoveredStepHalf_;
    godot::Vector2 mousePosition_ = {-1, -1};
    std::int32_t hoveredCardId_ = 0;
    std::int32_t shownGameId_ = 0;
    bool hasChanged_ = false;
    double secondsSinceUpdate_ = 0;
    godot::String status_;

    std::optional<Replay> replay_;
    FrameReader frameReader_;
    Inbox inbox_;
#ifdef _WIN32
    std::unique_ptr<PipeClient> pipeClient_; // declared after inbox_, so it is destroyed first and its thread stops before inbox_ goes
#endif
};

} // namespace haste
