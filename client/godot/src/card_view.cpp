#include "card_view.h"

#include <algorithm>
#include <cmath>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

namespace haste {

namespace {

constexpr float GlideSpeed = 14; // per second: nine tenths of the way in about 160 ms
constexpr float RightAngle = 1.5707963F;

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

godot::String toGodot(const std::string& text) {
    return godot::String::utf8(text.c_str());
}

} // namespace

void CardView::setCard(const Haste::Protocol::CardT& card) {
    card_ = card;
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    queue_redraw();
}

void CardView::setTarget(bool isLegal, int timesChosen) {
    if (isLegal != isLegalTarget_ || timesChosen != timesChosen_) {
        isLegalTarget_ = isLegal;
        timesChosen_ = timesChosen;
        queue_redraw();
    }
}

void CardView::moveTo(const CardPlacement& placement) {
    targetPose_ = {{placement.x, placement.y}, {placement.width, placement.height}, placement.isTapped ? RightAngle : 0};
    if (!hasPose_) {
        pose_ = targetPose_;
        hasPose_ = true;
        applyPose();
    }
    set_process(true);
}

void CardView::startFrom(const CardView& previousView) {
    pose_ = previousView.pose_;
    hasPose_ = previousView.hasPose_;
}

void CardView::_process(double delta) {
    // Exponential: the same movement at 60 and at 144 Hz.
    const auto weight = static_cast<float>(1 - std::exp(-GlideSpeed * delta));
    pose_.center = pose_.center.lerp(targetPose_.center, weight);
    pose_.size = pose_.size.lerp(targetPose_.size, weight);
    pose_.angle += (targetPose_.angle - pose_.angle) * weight;

    const bool hasArrived = pose_.center.distance_to(targetPose_.center) < 0.3F
        && pose_.size.distance_to(targetPose_.size) < 0.3F && std::abs(pose_.angle - targetPose_.angle) < 0.003F;
    if (hasArrived) {
        pose_ = targetPose_;
        set_process(false);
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
}

void CardView::_draw() {
    const godot::Vector2 size = get_size();
    const float unit = size.y / 100;

    godot::Ref<godot::StyleBoxFlat> face;
    face.instantiate();
    face->set_bg_color(faceColor(card_));
    face->set_corner_radius_all(static_cast<int>(5 * unit));
    face->set_border_width_all(static_cast<int>(std::max(1.0F, 1.5F * unit)));
    // Lands that can give mana are left out: they nearly always can. On the stack the actions are only automatic answers.
    const bool isUsable = card_.zone != Haste::Protocol::Zone::Stack
        && std::ranges::any_of(card_.actions, [](const auto& action) { return !action->is_mana; });
    if (timesChosen_ > 0) {
        face->set_border_color({0.4F, 0.95F, 0.45F});
        face->set_border_width_all(static_cast<int>(4 * unit));
    } else if (isLegalTarget_) {
        face->set_border_color({1, 0.75F, 0.25F});
        face->set_border_width_all(static_cast<int>(3 * unit));
    } else if (card_.is_attacking || card_.is_blocking) {
        face->set_border_color({0.95F, 0.35F, 0.3F});
    } else if (isUsable) {
        face->set_border_color({0.45F, 0.85F, 0.95F});
    } else {
        face->set_border_color({0.06F, 0.06F, 0.08F});
    }
    draw_style_box(face, {{0, 0}, size});
    if (card_.is_hidden) {
        return;
    }

    const godot::Ref<godot::Font> font = get_theme_default_font();
    const float padding = 4 * unit;
    const float textWidth = size.x - 2 * padding;
    const auto write = [&](const godot::String& text, float y, float height, godot::HorizontalAlignment alignment,
                           const godot::Color& color) {
        const int fontSize = std::max(6, static_cast<int>(height * unit));
        draw_string(font, {padding, y * unit}, text, alignment, textWidth, fontSize, color);
    };
    const godot::Color white(0.95F, 0.95F, 0.95F);
    const godot::Color grey(0.72F, 0.74F, 0.78F);

    if (timesChosen_ > 1) {
        write(godot::vformat("x%d", timesChosen_), 40, 16, godot::HORIZONTAL_ALIGNMENT_CENTER, {0.4F, 0.95F, 0.45F});
    }
    write(toGodot(card_.name), 12, 8, godot::HORIZONTAL_ALIGNMENT_LEFT, white);
    write(toGodot(card_.types), 60, 6, godot::HORIZONTAL_ALIGNMENT_LEFT, grey);

    float counterY = 70;
    for (const auto& counter : card_.counters) {
        write(toGodot(counter->name) + godot::vformat(" x%d", counter->count), counterY, 6, godot::HORIZONTAL_ALIGNMENT_LEFT, white);
        counterY += 7;
    }
    if (card_.types.find("Creature") != std::string::npos) {
        const godot::Color color = card_.damage > 0 ? godot::Color(1, 0.5F, 0.45F) : white;
        write(godot::vformat("%d/%d", card_.power, card_.toughness - card_.damage), 94, 12, godot::HORIZONTAL_ALIGNMENT_RIGHT, color);
    } else if (card_.loyalty > 0) {
        write(godot::vformat("%d", card_.loyalty), 94, 12, godot::HORIZONTAL_ALIGNMENT_RIGHT, white);
    }
}

} // namespace haste
