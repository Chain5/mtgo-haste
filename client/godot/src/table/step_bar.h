#pragma once

#include <optional>

#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/vector2.hpp>

#include "core/layout/table_layout.h"
#include "haste_generated.h"

// The step bar (MTGO's "phase ladder") under the battlefields: the turn, the twelve steps and the stops set on them.
namespace haste {

// Each step is split in two halves: the top one is the stop in the opponent's turn, the bottom one the stop in ours.
struct StepHalf {
    Haste::Protocol::Phase phase = Haste::Protocol::Phase::Unknown;
    bool isMine = false;

    bool operator==(const StepHalf&) const = default;
};

struct StepBarView {
    const TableLayout& layout;
    const Haste::Protocol::GameInfoT& game;
    godot::String activePlayerName;
    godot::Ref<godot::Font> font;
    godot::Ref<godot::Texture2D> lockIcon; // locked or unlocked, matching areStepsLocked
    bool areStepsLocked = false;
    std::optional<StepHalf> hoveredHalf;
    godot::Vector2 mousePosition;
};

// Empty when the stops are locked, when a pile covers the bar, or on the untap and cleanup steps, which have no stops.
std::optional<StepHalf> stepHalfAt(const TableLayout& layout, bool areStepsLocked, godot::Vector2 position);
// Empty when position is not on the bar.
godot::String stepBarTooltip(const TableLayout& layout, bool areStepsLocked, godot::Vector2 position);
void drawStepBar(godot::CanvasItem& canvas, const StepBarView& view);

} // namespace haste
