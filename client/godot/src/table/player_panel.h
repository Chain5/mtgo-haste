#pragma once

#include <optional>

#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include "cards/card_images.h"
#include "common/icons.h"
#include "core/interaction/interaction.h"
#include "core/layout/table_layout.h"

namespace haste {

struct PlayerPanelView {
    const Haste::Protocol::PlayerT& player;
    Rect area;
    bool isActive = false; // the player whose turn it is
    bool isClockRunning = false; // the player who has to act
    int clockSeconds = 0;
    godot::Ref<godot::Font> font;
    godot::Ref<godot::Font> serif; // for the life total
    godot::Ref<godot::Texture2D> avatar; // null while it is not loaded
    CardImages& symbols;
    // While the player chooses targets.
    int timesChosen = 0;
    bool isLegalTarget = false;
    std::optional<Interaction::Damage> damage;
    Mark mark = Mark::None; // when the player is a source or target of something on the stack
};

// A player's panel in the left column, as in MTGO: the clock and the library and hand counts on top, then the square
// avatar with the name under it and the life total on it.
void drawPlayerPanel(godot::CanvasItem& canvas, const PlayerPanelView& view);

} // namespace haste
