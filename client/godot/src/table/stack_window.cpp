#include "table/stack_window.h"

#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/core/memory.hpp>

#include "common/theme.h"
#include "core/texts.h"

namespace haste {

namespace {

constexpr float TitleHeight = 32;
constexpr float CornerSize = 18;

} // namespace

void StackWindow::build(godot::Control& parent, const godot::Ref<godot::Font>& titleFont) {
    using godot::Control;

    panel_ = memnew(godot::Panel);
    // The table handles the clicks: PASS lets them through to it.
    panel_->set_mouse_filter(Control::MOUSE_FILTER_PASS);
    panel_->set_z_index(StackLayer);
    panel_->set_visible(false);
    godot::Ref<godot::StyleBoxFlat> background;
    background.instantiate();
    background->set_bg_color(theme::StackBackground);
    background->set_border_width_all(2);
    background->set_border_color(theme::StackBorder);
    background->set_corner_radius_all(6);
    panel_->add_theme_stylebox_override("panel", background);

    godot::Label* title = memnew(godot::Label);
    title->set_text(texts::StackTitle);
    title->add_theme_font_override("font", titleFont);
    title->add_theme_font_size_override("font_size", 17);
    title->add_theme_color_override("font_color", theme::Accent);
    godot::Ref<godot::StyleBoxFlat> titleBox;
    titleBox.instantiate();
    titleBox->set_bg_color(theme::Black);
    titleBox->set_content_margin(godot::SIDE_LEFT, 8);
    titleBox->set_corner_radius(godot::CORNER_TOP_LEFT, 5);
    titleBox->set_corner_radius(godot::CORNER_TOP_RIGHT, 5);
    title->add_theme_stylebox_override("normal", titleBox);
    title->set_vertical_alignment(godot::VERTICAL_ALIGNMENT_CENTER);
    title->set_anchors_and_offsets_preset(Control::PRESET_TOP_WIDE);
    title->set_offset(godot::SIDE_LEFT, 2);
    title->set_offset(godot::SIDE_RIGHT, -2);
    title->set_offset(godot::SIDE_TOP, 2);
    title->set_offset(godot::SIDE_BOTTOM, TitleHeight - 2);
    panel_->add_child(title);

    godot::Label* grip = memnew(godot::Label); // the resize handle
    grip->set_text(godot::String::utf8("\u25E2"));
    grip->add_theme_color_override("font_color", theme::White);
    grip->add_theme_font_size_override("font_size", 12);
    grip->set_anchors_and_offsets_preset(Control::PRESET_BOTTOM_RIGHT);
    grip->set_offset(godot::SIDE_LEFT, -16);
    grip->set_offset(godot::SIDE_TOP, -CornerSize);
    panel_->add_child(grip);

    parent.add_child(panel_);
}

std::optional<Rect> StackWindow::areaOf(const std::optional<godot::Rect2>& share, godot::Vector2 tableSize) {
    if (!share) {
        return std::nullopt;
    }
    return Rect{share->position.x * tableSize.x, share->position.y * tableSize.y, share->size.x * tableSize.x,
                share->size.y * tableSize.y};
}

StackWindow::Grip StackWindow::gripAt(const Rect& area, godot::Vector2 position) {
    if (area.width == 0 || !contains(area, position.x, position.y)) {
        return Grip::None;
    }
    if (position.x > area.x + area.width - CornerSize && position.y > area.y + area.height - CornerSize) {
        return Grip::Corner;
    }
    return position.y < area.y + TitleHeight ? Grip::Title : Grip::None;
}

void StackWindow::place(const Rect& area) {
    panel_->set_visible(area.width > 0);
    panel_->get_parent()->move_child(panel_, panel_->get_parent()->get_child_count() - 1);
    panel_->set_position({area.x, area.y});
    panel_->set_size({area.width, area.height});
}

void StackWindow::setCursor(godot::Control::CursorShape shape) {
    panel_->set_default_cursor_shape(shape); // the mouse is over the panel, not over the table
}

bool StackWindow::startDrag(const Rect& area, godot::Vector2 position) {
    const Grip grip = gripAt(area, position);
    if (grip == Grip::None) {
        return false;
    }
    drag_ = Drag{grip == Grip::Corner, position, area};
    return true;
}

std::optional<godot::Rect2> StackWindow::dragTo(godot::Vector2 position, godot::Vector2 tableSize) const {
    if (!drag_) {
        return std::nullopt;
    }
    Rect area = drag_->startArea;
    const godot::Vector2 moved = position - drag_->start;
    if (drag_->isResize) {
        area.width += moved.x;
        area.height += moved.y;
    } else {
        area.x += moved.x;
        area.y += moved.y;
    }
    return godot::Rect2(area.x / tableSize.x, area.y / tableSize.y, area.width / tableSize.x, area.height / tableSize.y);
}

bool StackWindow::endDrag() {
    const bool wasDragging = drag_.has_value();
    drag_.reset();
    return wasDragging;
}

} // namespace haste
