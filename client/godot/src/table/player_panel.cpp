#include "table/player_panel.h"

#include <algorithm>
#include <cstddef>
#include <string>

#include "cards/card_view.h"
#include "common/draw_utils.h"
#include "common/theme.h"
#include "core/texts.h"

namespace haste {

namespace {

// The clock in a pill, the library count in a diamond and the hand count in a shield.
void drawCounts(godot::CanvasItem& canvas, const PlayerPanelView& view, const Rect& counts) {
    const Rect clock = withMargin({counts.x, counts.y, counts.width * 0.46F, counts.height}, 2);
    const int clockFontSize = static_cast<int>(clock.height * 0.66F);
    drawBox(canvas, clock, view.isClockRunning ? theme::ClockRunning : theme::ClockIdle, static_cast<int>(clock.height / 2), 2,
            view.isClockRunning ? theme::ClockRunningBorder : theme::ClockIdleBorder);
    canvas.draw_string(view.font, {clock.x, clock.y + clock.height / 2 + static_cast<float>(clockFontSize) * 0.36F},
                       godot::vformat("%d:%02d", view.clockSeconds / 60, view.clockSeconds % 60), godot::HORIZONTAL_ALIGNMENT_CENTER,
                       clock.width, clockFontSize, view.isClockRunning ? theme::White : theme::ClockIdleText);

    const float side = counts.height;
    const godot::Color border = theme::BadgeTop.lightened(0.35F);
    const auto drawCount = [&](const godot::PackedVector2Array& shape, const Rect& area, int count) {
        drawBadgeShape(canvas, shape, border);
        const int fontSize = static_cast<int>(area.height * 0.56F);
        const godot::Vector2 baseline(area.x, area.y + area.height / 2 + static_cast<float>(fontSize) * 0.36F);
        canvas.draw_string(view.font, baseline, godot::String::num_int64(count), godot::HORIZONTAL_ALIGNMENT_CENTER, area.width, fontSize,
                           theme::White);
    };
    const Rect library{counts.x + counts.width * 0.52F, counts.y, side * 1.25F, side};
    const Rect hand{counts.x + counts.width * 0.52F + side * 1.45F, counts.y + side * 0.04F, side * 0.92F, side * 0.92F};
    drawCount(diamondOf(library), library, view.player.library_count);
    drawCount(shieldOf(hand), hand, view.player.hand_count);
}

void drawAvatar(godot::CanvasItem& canvas, const PlayerPanelView& view, const PanelLayout& panel) {
    const Rect& avatar = panel.avatar;
    const Rect& picture = panel.picture;
    drawBox(canvas, avatar, theme::Black, 6, view.isActive ? 3 : 1, view.isActive ? theme::Accent : theme::AvatarBorder);
    if (view.avatar.is_valid()) {
        // The slot is square: crop a non-square picture equally on both sides.
        const godot::Vector2 size = view.avatar->get_size();
        const float shownSide = std::min(size.x, size.y);
        canvas.draw_texture_rect_region(view.avatar, toGodot(picture), {(size - godot::Vector2(shownSide, shownSide)) / 2, {shownSide, shownSide}});
    } else {
        drawGradient(canvas, picture, theme::AvatarPlaceholderTop, theme::AvatarPlaceholderBottom);
    }
    // Darken the bottom of the picture so the life total stands out.
    drawGradient(canvas, {picture.x, picture.y + picture.height * 0.55F, picture.width, picture.height * 0.45F}, {0, 0, 0, 0}, {0, 0, 0, 0.55F});

    const float nameHeight = avatar.y + avatar.height - (picture.y + picture.height);
    const int nameSize = static_cast<int>(std::min(nameHeight * 0.62F, 15.0F));
    canvas.draw_string(view.font, {avatar.x, picture.y + picture.height + nameHeight / 2 + static_cast<float>(nameSize) * 0.36F},
                       toGodot(view.player.name), godot::HORIZONTAL_ALIGNMENT_CENTER, avatar.width, nameSize, theme::White);

    // The life total: a drop shadow, a dark outline, then the number.
    const int lifeSize = static_cast<int>(picture.height * 0.5F);
    const godot::String life = godot::String::num_int64(view.player.life);
    const godot::Vector2 lifePosition(picture.x, picture.y + picture.height * 0.93F);
    const float lifeWidth = picture.width - picture.width * 0.06F;
    canvas.draw_string(view.serif, lifePosition + godot::Vector2(3, 3), life, godot::HORIZONTAL_ALIGNMENT_RIGHT, lifeWidth, lifeSize,
                       {0, 0, 0, 0.75F});
    canvas.draw_string_outline(view.serif, lifePosition, life, godot::HORIZONTAL_ALIGNMENT_RIGHT, lifeWidth, lifeSize, 5, {0, 0, 0, 0.9F});
    canvas.draw_string(view.serif, lifePosition, life, godot::HORIZONTAL_ALIGNMENT_RIGHT, lifeWidth, lifeSize,
                       view.player.life <= 5 ? theme::LowLife : theme::White);
}

// Poison, energy and dungeons, only when nonzero, then the mana pool.
void drawExtras(godot::CanvasItem& canvas, const PlayerPanelView& view, const Rect& picture) {
    const Haste::Protocol::PlayerT& player = view.player;
    const float unit = picture.height / 100;
    std::string marks;
    if (player.poison > 0) {
        marks += texts::Poison + std::to_string(player.poison) + "\n";
    }
    if (player.energy > 0) {
        marks += texts::Energy + std::to_string(player.energy) + "\n";
    }
    if (player.dungeons_completed > 0) {
        marks += texts::Dungeons + std::to_string(player.dungeons_completed) + "\n";
    }
    drawText(canvas, view.font, view.symbols, marks, {picture.x + 6, picture.y + 6 * unit, picture.width - 12, 0}, static_cast<int>(11 * unit), 2,
             theme::White);
    std::string mana;
    for (const auto& pool : player.mana) {
        mana += std::to_string(pool->amount) + "{" + "?WUBRGC"[static_cast<std::size_t>(pool->color)] + "}  "; // indexed by Color
    }
    drawText(canvas, view.font, view.symbols, mana, {picture.x + 6, picture.y + 30 * unit, picture.width * 0.5F, 0}, static_cast<int>(12 * unit), 2,
             theme::White);
}

} // namespace

void drawPlayerPanel(godot::CanvasItem& canvas, const PlayerPanelView& view) {
    const PanelLayout panel = layoutPanel(view.area);
    const Rect& picture = panel.picture;
    drawCounts(canvas, view, panel.counts);
    drawAvatar(canvas, view, panel);
    drawExtras(canvas, view, picture);

    if (view.mark != Mark::None) {
        drawMark(canvas, view.mark, {picture.x + picture.width * 0.3F, picture.y + picture.height * 0.06F}, picture.width * 0.42F);
    }
    if (view.timesChosen > 1) {
        canvas.draw_string(view.font, {picture.x + 10, picture.y + 40 * (picture.height / 100)}, godot::vformat("x%d", view.timesChosen),
                           godot::HORIZONTAL_ALIGNMENT_LEFT, -1, 24, theme::ChosenTarget);
    }
    if (view.timesChosen > 0) {
        canvas.draw_rect(toGodot(panel.avatar), theme::ChosenTarget, false, 4);
    } else if (view.isLegalTarget || view.damage) {
        canvas.draw_rect(toGodot(panel.avatar), theme::LegalTarget, false, 4);
    }
    if (view.damage) {
        drawDamage(canvas, view.font, toGodot(layoutDamage(view.area)), *view.damage);
    }
}

} // namespace haste
