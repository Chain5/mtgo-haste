#include "cards/card_view.h"

#include <algorithm>
#include <cmath>
#include <string>

#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/time.hpp>

#include "common/theme.h"

namespace haste {

namespace {

constexpr float GlideSpeed = 14; // per second: covers 90% of the distance in about 160 ms
constexpr float HoverSpeed = 20;
constexpr float HoverScale = 1.1F;
constexpr float RightAngle = 1.5707963F;
constexpr float CornerRadius = 3; // in hundredths of the card's height, matching the card pictures
using theme::ChosenTarget;
using theme::Grey;
using theme::White;
const godot::Color DamageColor(1, 0.3F, 0.26F);
const godot::Color BadgeColor(0.05F, 0.05F, 0.07F, 0.88F);

godot::Color faceColor(const Haste::Protocol::CardT& card) {
    const auto is = [&](const char* type) { return card.types.find(type) != std::string::npos; };
    if (card.is_hidden || card.is_face_down) {
        return {0.24F, 0.2F, 0.3F};
    }
    if (is("Creature")) {
        return {0.27F, 0.36F, 0.3F};
    }
    if (is("Land")) {
        return {0.38F, 0.32F, 0.24F};
    }
    if (is("Artifact")) {
        return {0.34F, 0.37F, 0.41F};
    }
    if (is("Instant") || is("Sorcery")) {
        return {0.24F, 0.32F, 0.46F};
    }
    return {0.4F, 0.3F, 0.38F};
}

} // namespace

void drawDamage(godot::CanvasItem& canvas, const godot::Ref<godot::Font>& font, const godot::Rect2& area,
                const Interaction::Damage& damage) {
    const float height = area.size.y;
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(BadgeColor);
    box->set_corner_radius_all(static_cast<int>(height / 5));
    canvas.draw_style_box(box, area);

    const auto write = [&](int third, const godot::String& text, const godot::Color& color) {
        const float width = area.size.x / 3;
        canvas.draw_string(font, {area.position.x + static_cast<float>(third) * width, area.position.y + height * 0.8F}, text,
                           godot::HORIZONTAL_ALIGNMENT_CENTER, width, std::max(8, static_cast<int>(height * 0.8F)), color);
    };
    const godot::Color disabled(0.35F, 0.36F, 0.4F);
    write(0, "<", damage.canDecrease ? White : disabled);
    write(1, godot::String::num_int64(damage.amount), damage.amount > 0 ? DamageColor : Grey);
    write(2, ">", damage.canIncrease ? White : disabled);
}

void CardView::setCard(const Haste::Protocol::CardT& card) {
    card_ = card;
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    set_texture_repeat(TEXTURE_REPEAT_DISABLED); // the table tiles its stone texture; cards must not
    queue_redraw();
}

void CardView::setPicture(const godot::Ref<godot::Texture2D>& picture) {
    if (picture != picture_) {
        picture_ = picture;
        set_texture_filter(TEXTURE_FILTER_LINEAR_WITH_MIPMAPS);
        queue_redraw();
    }
}

void CardView::setPlayable(bool isPlayable) {
    if (isPlayable != isPlayable_) {
        isPlayable_ = isPlayable;
        queue_redraw();
    }
}

void CardView::setWaiting(bool isWaiting) {
    if (isWaiting != isWaiting_) {
        isWaiting_ = isWaiting;
        queue_redraw();
    }
}

void CardView::setTarget(bool isLegal, bool isChosen, const std::string& label) {
    if (isLegal != isLegalTarget_ || isChosen != isChosenTarget_ || label != targetLabel_) {
        isLegalTarget_ = isLegal;
        isChosenTarget_ = isChosen;
        targetLabel_ = label;
        queue_redraw();
    }
}

void CardView::setDamage(const std::optional<Interaction::Damage>& damage) {
    if (damage != damage_) {
        damage_ = damage;
        queue_redraw();
    }
}

void CardView::setMarked(Mark mark) {
    if (mark != mark_) {
        mark_ = mark;
        queue_redraw();
    }
}

godot::Vector2 CardView::shownSize() const {
    return {get_size().x, get_size().y * shownShare_};
}

void CardView::setHovered(bool isHovered) {
    isHovered_ = isHovered;
    set_z_index(layer_ + (isHovered ? 1 : 0));
    set_process(true);
}

void CardView::setLayer(int layer) {
    layer_ = layer;
    set_z_index(layer_ + (isHovered_ ? 1 : 0));
}

void CardView::moveTo(const CardPlacement& placement, bool isInstant) {
    const float shownShare = placement.visibleHeight > 0 ? placement.visibleHeight / placement.height : 1;
    if (shownShare != shownShare_) {
        shownShare_ = shownShare;
        queue_redraw();
    }
    targetPose_ = {{placement.x, placement.y}, {placement.width, placement.height}, placement.isTapped ? RightAngle : 0};
    if (!hasPose_ || isInstant) {
        pose_ = targetPose_;
        hasPose_ = true;
        applyPose();
    }
    set_process(true);
}

void CardView::dragTo(const CardPlacement& placement) {
    moveTo(placement);
    pose_.center = targetPose_.center;
    applyPose();
}

void CardView::startFrom(const CardView& previousView) {
    pose_ = previousView.pose_;
    hasPose_ = previousView.hasPose_;
}

void CardView::_process(double delta) {
    // Exponential smoothing: the motion looks the same at 60 Hz and at 144 Hz.
    const auto weight = static_cast<float>(1 - std::exp(-GlideSpeed * delta));
    pose_.center = pose_.center.lerp(targetPose_.center, weight);
    pose_.size = pose_.size.lerp(targetPose_.size, weight);
    pose_.angle += (targetPose_.angle - pose_.angle) * weight;

    // Hovering only scales the node, so nothing needs to be redrawn.
    const float targetScale = isHovered_ ? HoverScale : 1;
    hoverScale_ += (targetScale - hoverScale_) * static_cast<float>(1 - std::exp(-HoverSpeed * delta));

    const bool hasArrived = std::abs(hoverScale_ - targetScale) < 0.001F && pose_.center.distance_to(targetPose_.center) < 0.3F
        && pose_.size.distance_to(targetPose_.size) < 0.3F && std::abs(pose_.angle - targetPose_.angle) < 0.003F;
    if (hasArrived) {
        pose_ = targetPose_;
        hoverScale_ = targetScale;
        set_process(card_.is_summoning_sick); // its waves animate forever
    }

    // The waves move slowly: 30 redraws a second look the same as one per frame. Counted on the shared clock,
    // so all the summoning-sick cards redraw in the same frame.
    constexpr std::uint64_t WaveFrameMs = 33;
    const std::uint64_t waveFrame = godot::Time::get_singleton()->get_ticks_msec() / WaveFrameMs;
    if (card_.is_summoning_sick && waveFrame != lastWaveFrame_) {
        lastWaveFrame_ = waveFrame;
        queue_redraw();
    }
    applyPose();
}

void CardView::applyPose() {
    if (get_size() != pose_.size) {
        set_size(pose_.size);
        queue_redraw();
    }
    set_pivot_offset(pose_.size / 2);
    set_position(pose_.center - pose_.size / 2);
    set_rotation(pose_.angle);
    set_scale({hoverScale_, hoverScale_});
}

void CardView::_draw() {
    if (picture_.is_valid()) {
        drawPicture();
    } else {
        drawAsText();
    }
    drawState();
}

void CardView::drawPicture() {
    const godot::Vector2 size = get_size();
    if (picture_->get_width() > picture_->get_height()) {
        // A split card is drawn sideways, like the printed card.
        draw_set_transform({0, size.y}, -RightAngle);
        draw_texture_rect(picture_, {{0, 0}, {size.y, size.x}}, false);
        draw_set_transform({0, 0});
    } else if (shownShare_ < 1) {
        const godot::Vector2 pictureSize = picture_->get_size();
        draw_texture_rect_region(picture_, {{0, 0}, shownSize()}, {{0, 0}, {pictureSize.x, pictureSize.y * shownShare_}});
    } else {
        draw_texture_rect(picture_, {{0, 0}, size}, false);
    }
}

void CardView::drawAsText() {
    const godot::Vector2 size = get_size();
    const float unit = size.y / 100;
    godot::Ref<godot::StyleBoxFlat> face;
    face.instantiate();
    face->set_bg_color(faceColor(card_));
    face->set_corner_radius_all(static_cast<int>(CornerRadius * unit));
    face->set_border_width_all(static_cast<int>(std::max(1.0F, 1.5F * unit)));
    face->set_border_color({0.06F, 0.06F, 0.08F});
    draw_style_box(face, {{0, 0}, shownSize()});
    if (!card_.is_hidden) {
        write(card_.name, 12, 8, godot::HORIZONTAL_ALIGNMENT_LEFT, White);
        write(card_.types, 60, 6, godot::HORIZONTAL_ALIGNMENT_LEFT, Grey);
    }
}

// Draws the card's current state on top of its printed face.
void CardView::drawState() {
    const godot::Vector2 size = get_size();
    const float unit = size.y / 100;
    if (isWaiting_) {
        drawBox({{0, 0}, shownSize()}, {1, 1, 1, 0.25F}, CornerRadius);
    }
    if (shownShare_ < 1) { // only a name strip shows in a pile: just mark whether it can be chosen or played
        if (isChosenTarget_ || isLegalTarget_ || isPlayable_) {
            godot::Ref<godot::StyleBoxFlat> outline;
            outline.instantiate();
            outline->set_draw_center(false);
            outline->set_border_color(isChosenTarget_ ? ChosenTarget : isLegalTarget_ ? theme::LegalTarget : godot::Color(0.88F, 0.94F, 1));
            outline->set_border_width_all(2);
            draw_style_box(outline, {{0, 0}, shownSize()});
        }
        return;
    }
    if (card_.is_hidden) {
        return;
    }
    if (card_.is_summoning_sick) {
        drawSummoningSickness();
    }

    // MTGO gives an ability on the stack the catalog id, and therefore the picture, of its source card, so the
    // ability's name is written over it.
    if (picture_.is_valid() && card_.name.find(" Ability from ") != std::string::npos) {
        drawBox({{0, 40 * unit}, {size.x, 11 * unit}}, BadgeColor, 0);
        write(card_.name.substr(0, card_.name.find(" from ")), 48, 7, godot::HORIZONTAL_ALIGNMENT_CENTER, White);
    }
    if (!card_.dungeon_room.empty()) {
        drawBox({{0, 40 * unit}, {size.x, 11 * unit}}, BadgeColor, 0);
        write(card_.dungeon_room, 48, 7, godot::HORIZONTAL_ALIGNMENT_CENTER, White);
    }
    float counterY = 62;
    for (const auto& counter : card_.counters) {
        drawBox({{0, (counterY - 7) * unit}, {size.x * 0.75F, 9 * unit}}, BadgeColor, 2);
        write(counter->count == 1 ? counter->name : std::to_string(counter->count) + "x " + counter->name, counterY, 7, godot::HORIZONTAL_ALIGNMENT_LEFT, White);
        counterY += 10;
    }

    const bool isCreature = card_.types.find("Creature") != std::string::npos;
    const bool isOnBattlefield = card_.zone == Haste::Protocol::Zone::Battlefield;
    if ((isCreature || card_.loyalty > 0) && (isOnBattlefield || picture_.is_null())) {
        // MTGO's power/toughness box: black on light gray, red when the card is damaged.
        const godot::Color color = card_.damage > 0 ? godot::Color(0.8F, 0.1F, 0.08F) : godot::Color(0.05F, 0.05F, 0.05F);
        drawBox({{size.x - 34 * unit, size.y - 16 * unit}, {34 * unit, 16 * unit}}, {0.91F, 0.91F, 0.9F, 0.95F}, CornerRadius);
        write(isCreature ? std::to_string(card_.power) + "/" + std::to_string(card_.toughness - card_.damage)
                         : std::to_string(card_.loyalty),
              96, 12, godot::HORIZONTAL_ALIGNMENT_RIGHT, color);
    }
    if (!targetLabel_.empty()) {
        drawBox({{0, 24 * unit}, {size.x, 22 * unit}}, BadgeColor, 0);
        write(targetLabel_, 41, 17, godot::HORIZONTAL_ALIGNMENT_CENTER, ChosenTarget);
    }

    if (damage_) {
        const Rect area = layoutDamage(CardPlacement{0, 0, 0, size.x, size.y});
        draw_set_transform(size / 2, -targetPose_.angle); // stays upright even on a tapped card
        drawDamage(*this, get_theme_default_font(), {area.x, area.y, area.width, area.height}, *damage_);
        draw_set_transform({0, 0});
    }

    if (mark_ != Mark::None) { // stays upright even on a tapped card, as in MTGO
        const float uprightHeight = targetPose_.angle != 0 ? size.x : size.y;
        draw_set_transform(size / 2, -targetPose_.angle);
        drawMark(*this, mark_, {0, -uprightHeight / 2 + uprightHeight * 0.02F}, size.x * 0.46F);
        draw_set_transform({0, 0});
    }
    if (isChosenTarget_) {
        drawOutline(ChosenTarget, 4);
    } else if (isLegalTarget_ || damage_) {
        drawOutline(theme::LegalTarget, 3);
    } else if (card_.is_attacking || card_.is_blocking) {
        drawGlow({0.95F, 0.08F, 0.06F}); // MTGO's red
    } else if (isPlayable_) {
        drawOutline({0.88F, 0.94F, 1}, 2.5F); // MTGO's light frame for playable cards
    }
}

// A thick frame plus a halo that fades out beyond the card's edge.
void CardView::drawGlow(const godot::Color& color) {
    const float unit = get_size().y / 100;
    for (int ring = 3; ring >= 1; --ring) {
        godot::Ref<godot::StyleBoxFlat> glow;
        glow.instantiate();
        glow->set_draw_center(false);
        glow->set_border_color({color.r, color.g, color.b, 0.22F});
        glow->set_border_width_all(static_cast<int>(std::max(1.0F, 1.5F * unit)));
        glow->set_expand_margin_all(static_cast<float>(ring) * 1.5F * unit);
        glow->set_corner_radius_all(static_cast<int>((CornerRadius + static_cast<float>(ring)) * unit));
        draw_style_box(glow, {{0, 0}, get_size()});
    }
    drawOutline(color, 3);
}

// The card is grayed out, with waves that start from the center and fade out before reaching the edge.
void CardView::drawSummoningSickness() {
    constexpr int WaveCount = 3;
    constexpr double WaveSeconds = 5;
    constexpr float FullTurn = 4 * RightAngle;

    const godot::Vector2 size = get_size();
    drawBox({{0, 0}, size}, {0.2F, 0.22F, 0.26F, 0.5F}, CornerRadius);
    // Every card uses the same clock, so they all pulse together.
    const double waves = static_cast<double>(godot::Time::get_singleton()->get_ticks_msec()) / 1000 / WaveSeconds;
    for (int index = 0; index < WaveCount; ++index) {
        const auto progress = static_cast<float>(std::fmod(waves + static_cast<double>(index) / WaveCount, 1.0));
        draw_arc(size / 2, std::max(1.0F, progress * size.x / 2), 0, FullTurn, 48, {0.85F, 0.92F, 1, 0.8F * (1 - progress)},
                 std::max(1.5F, size.y * 0.024F), true);
    }
}

void CardView::drawBox(const godot::Rect2& area, const godot::Color& color, float cornerRadius) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_corner_radius_all(static_cast<int>(cornerRadius * get_size().y / 100));
    draw_style_box(box, area);
}

void CardView::drawOutline(const godot::Color& color, float thickness) {
    const float unit = get_size().y / 100;
    godot::Ref<godot::StyleBoxFlat> outline;
    outline.instantiate();
    outline->set_draw_center(false);
    outline->set_border_color(color);
    outline->set_border_width_all(static_cast<int>(std::max(2.0F, thickness * unit)));
    outline->set_corner_radius_all(static_cast<int>(CornerRadius * unit));
    draw_style_box(outline, {{0, 0}, get_size()});
}

// baseline and height are in hundredths of the card's height.
void CardView::write(const std::string& text, float baseline, float height, godot::HorizontalAlignment alignment,
                     const godot::Color& color) {
    const float unit = get_size().y / 100;
    const float padding = 4 * unit;
    draw_string(get_theme_default_font(), {padding, baseline * unit}, godot::String::utf8(text.c_str()), alignment,
                get_size().x - 2 * padding, std::max(6, static_cast<int>(height * unit)), color);
}

} // namespace haste
