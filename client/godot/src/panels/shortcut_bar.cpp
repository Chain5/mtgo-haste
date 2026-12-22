#include "panels/shortcut_bar.h"

#include <array>
#include <string_view>

#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include "common/icons.h"
#include "common/theme.h"
#include "core/texts.h"

namespace haste {

namespace {

struct Shortcut {
    const char* text;
    const char* key;
    godot::Key keycode; // KEY_NONE for keys that are held or clicked: those are shown for reference only
};

// Same keys as MTGO's bar, which has no 7.
constexpr std::array<Shortcut, 12> Shortcuts{{
    {texts::BarFullText, texts::BarRightClick, godot::KEY_NONE},
    {texts::BarLargeCard, "Q", godot::KEY_NONE},
    {texts::BarAutoMana, "W", godot::KEY_NONE},
    {texts::BarOkPass, "1", godot::KEY_1},
    {texts::BarPassUntilResponse, "2", godot::KEY_2},
    {texts::BarYes, "3", godot::KEY_3},
    {texts::BarNo, "4", godot::KEY_4},
    {texts::BarClearAutomation, "5", godot::KEY_5},
    {texts::BarPassTurn, "6", godot::KEY_6},
    {texts::BarAutoPass, "8", godot::KEY_8},
    {texts::BarYieldUntilEnd, "0", godot::KEY_0},
    {texts::BarKeepPriority, "CTRL", godot::KEY_NONE},
}};

godot::Ref<godot::StyleBoxFlat> keyBox(const godot::Color& color, const godot::Color& border) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_border_width_all(2);
    box->set_border_color(border);
    box->set_corner_radius_all(6);
    box->set_content_margin_all(4);
    return box;
}

} // namespace

void ShortcutBar::_ready() {
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_theme_constant_override("separation", 2);
    keys_ = memnew(godot::HBoxContainer);
    keys_->add_theme_constant_override("separation", 6);
    add_child(keys_);
    for (const Shortcut& shortcut : Shortcuts) {
        godot::VBoxContainer* column = memnew(godot::VBoxContainer);
        column->add_theme_constant_override("separation", 2);
        keys_->add_child(column);
        godot::Label* text = memnew(godot::Label);
        text->set_text(shortcut.text);
        text->set_horizontal_alignment(godot::HORIZONTAL_ALIGNMENT_CENTER);
        text->add_theme_font_size_override("font_size", 9);
        text->add_theme_constant_override("line_spacing", -2);
        text->add_theme_color_override("font_color", theme::White);
        text->add_theme_color_override("font_outline_color", theme::Black);
        text->add_theme_constant_override("outline_size", 4);
        column->add_child(text);
        godot::Button* key = memnew(godot::Button);
        key->set_text(shortcut.key);
        key->set_focus_mode(FOCUS_NONE);
        key->set_custom_minimum_size({46, 40});
        key->add_theme_font_size_override("font_size", shortcut.keycode == godot::KEY_NONE && std::string_view(shortcut.key).size() > 1 ? 12 : 17);
        key->add_theme_color_override("font_color", theme::White);
        key->add_theme_color_override("font_hover_color", theme::White);
        key->add_theme_stylebox_override("normal", keyBox({0.04F, 0.04F, 0.045F, 0.9F}, {0.75F, 0.75F, 0.78F}));
        key->add_theme_stylebox_override("hover", keyBox({0.16F, 0.16F, 0.18F, 0.95F}, theme::White));
        key->add_theme_stylebox_override("pressed", keyBox({0.25F, 0.25F, 0.28F, 0.95F}, theme::White));
        key->add_theme_stylebox_override("disabled", keyBox({0.04F, 0.04F, 0.045F, 0.9F}, {0.75F, 0.75F, 0.78F}));
        key->add_theme_color_override("font_disabled_color", theme::White);
        key->set_disabled(shortcut.keycode == godot::KEY_NONE);
        if (shortcut.keycode != godot::KEY_NONE) {
            key->connect("pressed", callable_mp(this, &ShortcutBar::onKeyPressed).bind(static_cast<int>(shortcut.keycode)));
        }
        column->add_child(key);
    }

    arrow_ = memnew(godot::Button);
    arrow_->set_flat(true);
    arrow_->set_focus_mode(FOCUS_NONE);
    arrow_->set_v_size_flags(SIZE_SHRINK_BEGIN);
    arrow_->add_theme_color_override("font_color", theme::Grey);
    arrow_->add_theme_color_override("font_hover_color", theme::White);
    arrow_->connect("pressed", callable_mp(this, &ShortcutBar::onArrowPressed));
    keyboard_ = makeIcon(KeyboardShape, "#d8d8d8", 1.2F);
    arrow_->set_vertical_icon_alignment(godot::VERTICAL_ALIGNMENT_BOTTOM);
    arrow_->add_theme_constant_override("h_separation", 0);
    add_child(arrow_);
    setExpanded(isExpanded_);
}

void ShortcutBar::setExpanded(bool isExpanded) {
    isExpanded_ = isExpanded;
    if (keys_ != nullptr) {
        keys_->set_visible(isExpanded);
        arrow_->set_text(godot::String::utf8(isExpanded ? "\u25BC" : "\u25B2"));
        arrow_->set_button_icon(isExpanded ? godot::Ref<godot::Texture2D>() : keyboard_); // when collapsed, MTGO shows a keyboard under the arrow
        arrow_->set_tooltip_text(isExpanded ? texts::HideKeysTooltip : texts::ShowKeysTooltip);
        reset_size();
    }
}

void ShortcutBar::onKeyPressed(int keycode) {
    if (onKey) {
        onKey(static_cast<godot::Key>(keycode));
    }
}

void ShortcutBar::onArrowPressed() {
    setExpanded(!isExpanded_);
    if (onExpandedChanged) {
        onExpandedChanged(isExpanded_);
    }
}

} // namespace haste
