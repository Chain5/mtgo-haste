#include "panels/results_panel.h"

#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include "common/theme.h"
#include "core/texts.h"

namespace haste {

namespace {

godot::Ref<godot::StyleBoxFlat> boxOf(const godot::Color& color, int margin, int border = 0, const godot::Color& borderColor = {}) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_content_margin_all(static_cast<float>(margin));
    box->set_border_width_all(border);
    box->set_border_color(borderColor);
    return box;
}

} // namespace

void ResultsPanel::_ready() {
    add_theme_stylebox_override("panel", boxOf({0.1F, 0.1F, 0.11F}, 0, 2, {0.42F, 0.44F, 0.48F}));
    godot::VBoxContainer* rows = memnew(godot::VBoxContainer);
    rows->add_theme_constant_override("separation", 0);
    add_child(rows);

    godot::HBoxContainer* header = memnew(godot::HBoxContainer);
    rows->add_child(header);
    godot::Label* title = memnew(godot::Label);
    title->set_text(texts::ResultsTitle);
    title->set_h_size_flags(SIZE_EXPAND_FILL);
    godot::Ref<godot::SystemFont> serif;
    serif.instantiate();
    godot::PackedStringArray names;
    for (const char* name : {"Georgia", "Times New Roman", "DejaVu Serif", "serif"}) {
        names.push_back(name);
    }
    serif->set_font_names(names);
    title->add_theme_font_override("font", serif);
    title->add_theme_font_size_override("font_size", 18);
    title->add_theme_color_override("font_color", theme::Accent);
    title->add_theme_stylebox_override("normal", boxOf(theme::Black, 8));
    header->add_child(title);
    godot::Button* close = memnew(godot::Button);
    close->set_text(godot::String::utf8("\u2715"));
    close->set_focus_mode(FOCUS_NONE);
    close->add_theme_stylebox_override("normal", boxOf(theme::Black, 8, 1, theme::Grey));
    close->add_theme_stylebox_override("hover", boxOf({0.2F, 0.2F, 0.22F}, 8, 1, theme::White));
    close->add_theme_stylebox_override("pressed", boxOf(theme::Black, 8, 1, theme::White));
    close->connect("pressed", callable_mp(static_cast<godot::CanvasItem*>(this), &godot::CanvasItem::hide));
    header->add_child(close);

    text_ = memnew(godot::Label);
    text_->set_horizontal_alignment(godot::HORIZONTAL_ALIGNMENT_CENTER);
    text_->set_vertical_alignment(godot::VERTICAL_ALIGNMENT_CENTER);
    text_->set_custom_minimum_size({0, 140});
    text_->add_theme_font_size_override("font_size", 20);
    text_->add_theme_color_override("font_color", theme::White);
    rows->add_child(text_);

    godot::HBoxContainer* footer = memnew(godot::HBoxContainer);
    footer->set_alignment(godot::BoxContainer::ALIGNMENT_END);
    footer->add_theme_constant_override("separation", 0);
    rows->add_child(footer);
    nextButton_ = memnew(godot::Button);
    nextButton_->set_focus_mode(FOCUS_NONE);
    nextButton_->add_theme_font_size_override("font_size", 13);
    nextButton_->add_theme_color_override("font_color", theme::White);
    nextButton_->add_theme_stylebox_override("normal", boxOf({0.16F, 0.16F, 0.17F}, 10, 1, {0.42F, 0.44F, 0.48F}));
    nextButton_->add_theme_stylebox_override("hover", boxOf({0.24F, 0.24F, 0.26F}, 10, 1, theme::White));
    nextButton_->add_theme_stylebox_override("pressed", boxOf({0.1F, 0.1F, 0.11F}, 10, 1, theme::White));
    nextButton_->connect("pressed", callable_mp(this, &ResultsPanel::onNextPressed));
    footer->add_child(nextButton_);
    set_visible(false);
}

void ResultsPanel::show(const godot::String& text, Next next) {
    next_ = next;
    text_->set_text(text);
    nextButton_->set_text(next == Next::Sideboarding ? texts::BeginSideboarding : texts::ReturnToLobbyButton);
    nextButton_->set_visible(next != Next::Nothing);
    set_visible(true);
}

void ResultsPanel::onNextPressed() {
    set_visible(false);
    if (onNext) {
        onNext(next_);
    }
}

} // namespace haste
