#pragma once

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>
#include <vector>

#include "card_images.h"
#include "card_view.h"
#include "chat_panel.h"
#include "choice_panel.h"
#include "core/frame_reader.h"
#include "core/inbox.h"
#include "core/interaction.h"
#include "core/replay.h"
#include "core/sideboard.h"
#include "icons.h"
#include "sideboard_panel.h"

#ifdef _WIN32
#include "pipe/pipe_client.h"
#endif

namespace haste {

// The game table: plays the game in MTGO through the pipe or, started with `-- --replay=<file.frames>`, shows a recorded one.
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
        CardPlacement placement; // where the card was when it was taken
        godot::Vector2 start;
        bool hasMoved = false;
    };

    // Half of a step in the bar: above, the stop for the opponent's turn; below, the one for ours.
    struct StepHalf {
        Haste::Protocol::Phase phase = Haste::Protocol::Phase::Unknown;
        bool isMine = false;

        bool operator==(const StepHalf&) const = default;
    };

    void buildNodes();
    void startReplay(const godot::String& path);
    void readPipe();
    void handle(const Haste::Protocol::Envelope& envelope);
    void syncCards();
    void click(float x, float y);
    void rightClick(const godot::Vector2& position);
    void pressKey(const godot::InputEventKey& key);
    // A card in the hand is played when the button is released: on the card itself, or over the battlefield.
    bool startDrag(const godot::Vector2& position);
    void drag(const godot::Vector2& position);
    void drop(const godot::Vector2& position);
    bool isDragging() const { return drag_ && drag_->hasMoved; }
    void clickCard(std::int32_t cardId, Interaction::Click click = Interaction::Click::Use);
    void reorderHand(std::int32_t cardId, float x);
    // False when there is no damage to divide there.
    bool clickDamage(float x, float y);
    void cancel();
    void openPile(std::optional<Pile> pile, int firstRow = 0);
    void showOpenPile(int childIndex);
    void sendCommand(Haste::Protocol::PassMode pass = Haste::Protocol::PassMode::Once);
    void send(Haste::Protocol::CommandT& command);
    void sendMenu(int menuKind); // a MenuKind, as the signals of Godot can carry it
    void sendStop(const StepHalf& stepHalf, bool isYield);
    void openMenu(const godot::Vector2& position);
    void onMenuPressed(int id);
    void toggleFullScreen();
    // Its button shows what a click does: leave the full screen, or go back to it.
    void showWindowMode();
    bool isKeyHeld(godot::Key key) const;
    std::optional<StepHalf> stepHalfAt(const godot::Vector2& position) const;
    bool isOn(Haste::Protocol::MenuKind menuKind) const;
    void showInteraction();
    void showPictures();
    godot::Ref<godot::Texture2D> pictureOf(const Haste::Protocol::CardT& card);
    void showSideboard();
    void updatePreview();
    // With the mana symbols in it, "{G}", as pictures.
    void drawText(const std::string& text, const Rect& area, int fontSize, int maxLines, const godot::Color& color);
    void showLog();
    void drawFields();
    void drawStepBar();
    void drawPileIcons();
    void drawPlayer(const Haste::Protocol::PlayerT& player, const Rect& area);
    void drawIconCount(Icon icon, int count, const Rect& area, const godot::Color& color);
    void drawPrompt(const Rect& area);
    const Rect& panelOf(const Haste::Protocol::PlayerT& player) const;
    int shownClockSeconds(const Haste::Protocol::PlayerT& player) const;

    GameState gameState_;
    Interaction interaction_;
    Sideboard sideboard_;
    TableLayout layout_;
    std::unordered_map<std::int32_t, CardView*> cardViews_; // owned by the scene tree
    CardImages cardImages_;
    CardImages symbolImages_; // by TextPiece.symbolId
    CardImages avatarImages_; // by Player.avatar_id
    std::array<godot::Ref<godot::Texture2D>, IconCount> icons_; // by Icon
    std::unordered_set<std::int32_t> playableCardIds_;
    std::optional<Drag> drag_;
    std::optional<CardPlacement> heldCard_; // where the player has put a card, until MTGO answers
    std::vector<std::int32_t> handOrder_;
    std::optional<Pile> openPile_;
    int pileRow_ = 0;
    godot::ColorRect* pileBackground_ = nullptr; // behind the cards of the open pile; owned by the scene tree
    godot::Label* pileTitle_ = nullptr; // its child
    godot::TextureRect* preview_ = nullptr; // the card under the mouse, big; owned by the scene tree
    ChatPanel* chatPanel_ = nullptr; // these are owned by the scene tree too
    ChoicePanel* choicePanel_ = nullptr;
    SideboardPanel* sideboardPanel_ = nullptr;
    godot::PopupMenu* menu_ = nullptr;
    godot::ConfirmationDialog* concedeDialog_ = nullptr;
    godot::Label* shortcuts_ = nullptr;
    godot::Button* fullScreenButton_ = nullptr;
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
    std::unique_ptr<PipeClient> pipeClient_; // after inbox_: its thread must stop first
#endif
};

} // namespace haste
