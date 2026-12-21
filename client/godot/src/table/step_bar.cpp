#include "table/step_bar.h"

#include <algorithm>
#include <array>
#include <cstddef>

#include "common/draw_utils.h"
#include "common/theme.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

constexpr std::array<const char*, 12> StepNames{"Untap", "Upkeep", "Draw", "First Main", "Begin Combat", "Attack",
                                                "Block", "Damage", "End Combat", "Second Main", "End", "Cleanup"};
// The labels MTGO writes on the bar.
constexpr std::array<const char*, 12> StepLabels{"Untap", "Upkeep", "Draw", "Main", "Begin Combat", "Attack",
                                                 "Block", "Damage", "End Combat", "Main", "End", "Cleanup"};

// The gold ring around the current step.
void drawCurrentStep(godot::CanvasItem& canvas, const Rect& step) {
    const Rect pill{step.x + 4, step.y + step.height * 0.14F, step.width - 8, step.height * 0.72F};
    const int radius = static_cast<int>(pill.height / 2);
    for (int ring = 3; ring >= 1; --ring) { // the halo
        drawBox(canvas, withMargin(pill, -static_cast<float>(ring) * 1.5F), {0, 0, 0, 0}, radius + ring * 2, 2,
                withAlpha(theme::CurrentStep, 0.18F));
    }
    drawGradient(canvas, withMargin(pill, 2), theme::CurrentStepFill, theme::Black);
    drawBox(canvas, pill, {0, 0, 0, 0}, radius, 2, theme::CurrentStep);
}

// A triangle pointing at the middle of the step from its top edge (their turn) or its bottom edge (our turn).
void drawStop(godot::CanvasItem& canvas, const Rect& step, bool isMine, const godot::Color& color) {
    const float middle = step.x + step.width / 2;
    const float size = step.height * 0.14F;
    const float tip = isMine ? step.y + step.height - size : step.y + size;
    const float base = isMine ? step.y + step.height : step.y;
    godot::PackedVector2Array triangle;
    triangle.push_back({middle, tip});
    triangle.push_back({middle + size * 1.3F, base});
    triangle.push_back({middle - size * 1.3F, base});
    canvas.draw_colored_polygon(triangle, color);
}

} // namespace

std::optional<StepHalf> stepHalfAt(const TableLayout& layout, bool areStepsLocked, godot::Vector2 position) {
    if (areStepsLocked || layout.openPile) {
        return std::nullopt;
    }
    const std::array<Rect, 12> steps = layoutSteps(layout.stepBar);
    for (std::size_t index = 1; index + 1 < steps.size(); ++index) {
        if (contains(steps[index], position.x, position.y)) {
            return StepHalf{static_cast<protocol::Phase>(index + 1), position.y >= steps[index].y + steps[index].height / 2};
        }
    }
    return std::nullopt;
}

godot::String stepBarTooltip(const TableLayout& layout, bool areStepsLocked, godot::Vector2 position) {
    if (contains(layout.stepLock, position.x, position.y)) {
        return areStepsLocked ? "The stops are locked: click to change them again" : "Lock the stops, so that a click does not change them";
    }
    if (const std::optional<StepHalf> stepHalf = stepHalfAt(layout, areStepsLocked, position)) {
        return godot::vformat(stepHalf->isMine ? "%s, your turn" : "%s, their turn", StepNames[static_cast<std::size_t>(stepHalf->phase) - 1])
            + "\nClick: stop here, or not\nRight click: pass until here";
    }
    return {};
}

void drawStepBar(godot::CanvasItem& canvas, const StepBarView& view) {
    const TableLayout& layout = view.layout;
    if (layout.stepBar.height == 0) {
        return; // hidden in the settings
    }
    const Rect& turn = layout.turnArea;
    const Rect bar{turn.x, turn.y, layout.stepLock.x + layout.stepLock.width - turn.x, turn.height};
    drawGradient(canvas, bar, theme::StepBarTop, theme::StepBar);
    canvas.draw_line({bar.x, bar.y + 0.5F}, {bar.x + bar.width, bar.y + 0.5F}, theme::StepBarLine);
    const int turnFontSize = static_cast<int>(turn.height * 0.42F);
    canvas.draw_string(view.font, {turn.x + 8, turn.y + turn.height / 2 + static_cast<float>(turnFontSize) * 0.36F},
                       godot::vformat("Turn %d: %s", view.game.turn, view.activePlayerName), godot::HORIZONTAL_ALIGNMENT_LEFT,
                       turn.width - 8, turnFontSize, theme::White);

    const std::array<Rect, 12> steps = layoutSteps(layout.stepBar);
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const Rect& step = steps[index];
        const auto phase = static_cast<protocol::Phase>(index + 1);
        const bool isCurrent = view.game.phase == phase;
        if (isCurrent) {
            drawCurrentStep(canvas, step);
        }
        // Shrink the font until the whole label fits, as MTGO does with "Begin Combat", but not below a readable size.
        int fontSize = static_cast<int>(step.height * 0.4F);
        const int minFontSize = static_cast<int>(step.height * 0.3F);
        while (fontSize > minFontSize
               && view.font->get_string_size(StepLabels[index], godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x > step.width - 6) {
            --fontSize;
        }
        canvas.draw_string(view.font, {step.x, step.y + step.height / 2 + static_cast<float>(fontSize) * 0.36F}, StepLabels[index],
                           godot::HORIZONTAL_ALIGNMENT_CENTER, step.width, fontSize, isCurrent ? theme::White : theme::StepText);

        const auto stop = std::ranges::find_if(view.game.stops, [&](const auto& candidate) { return candidate->phase == phase; });
        if (stop == view.game.stops.end() || index == 0 || index + 1 == steps.size()) {
            continue;
        }
        for (const bool isMine : {false, true}) {
            const bool isSet = isMine ? (*stop)->is_set_on_mine : (*stop)->is_set_on_theirs;
            const bool isYield = isMine ? (*stop)->is_yield_to_mine : (*stop)->is_yield_to_theirs;
            const bool isHovered = view.hoveredHalf == StepHalf{phase, isMine};
            const godot::Color color = isYield ? theme::ChosenTarget
                : isSet                        ? theme::White
                                               : godot::Color(1, 1, 1, isHovered ? 0.5F : 0.12F);
            drawStop(canvas, step, isMine, color);
        }
    }

    const Rect lock = withMargin(layout.stepLock, layout.stepLock.height * 0.22F);
    const bool isHovered = contains(layout.stepLock, view.mousePosition.x, view.mousePosition.y);
    canvas.draw_texture_rect(view.lockIcon, toGodot(lock), false, view.areStepsLocked || isHovered ? theme::White : theme::StepText);
}

} // namespace haste
