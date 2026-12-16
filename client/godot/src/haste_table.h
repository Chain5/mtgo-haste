#pragma once

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "card_images.h"
#include "card_view.h"
#include "core/frame_reader.h"
#include "core/inbox.h"
#include "core/interaction.h"
#include "core/replay.h"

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
    void _notification(int what);

protected:
    static void _bind_methods() {}

private:
    void startReplay(const godot::String& path);
    void readPipe();
    void handle(const Haste::Protocol::Envelope& envelope);
    void syncCards();
    void click(float x, float y);
    void clickCard(std::int32_t cardId);
    // False when there is no damage to divide there.
    bool clickDamage(float x, float y);
    void cancel();
    void openPile(std::optional<Pile> pile, int firstRow = 0);
    void showOpenPile(int childIndex);
    void sendCommand();
    void showInteraction();
    void showPictures();
    void updatePreview(double delta);
    void drawPiles();
    void drawPlayer(const Haste::Protocol::PlayerT& player, const Rect& area);
    void drawPrompt(const Rect& area);
    const Rect& panelOf(const Haste::Protocol::PlayerT& player) const;
    int shownClockSeconds(const Haste::Protocol::PlayerT& player) const;

    GameState gameState_;
    Interaction interaction_;
    TableLayout layout_;
    std::unordered_map<std::int32_t, CardView*> cardViews_; // owned by the scene tree
    CardImages cardImages_;
    std::unordered_set<std::int32_t> playableCardIds_;
    std::optional<Pile> openPile_;
    int pileRow_ = 0;
    godot::ColorRect* pileBackground_ = nullptr; // behind the cards of the open pile; owned by the scene tree
    godot::Label* pileTitle_ = nullptr; // its child
    godot::TextureRect* preview_ = nullptr; // the card under the mouse, big; owned by the scene tree
    godot::Vector2 mousePosition_ = {-1, -1};
    std::int32_t hoveredCardId_ = 0;
    double hoverSeconds_ = 0;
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
