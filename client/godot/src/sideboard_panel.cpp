#include "sideboard_panel.h"

#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/v_scroll_bar.hpp>

namespace haste {

namespace {

constexpr int FontSize = 16;
constexpr int LowTimeSeconds = 30;
const godot::Vector2i PictureSize(132, 181);
const godot::Color White(0.95F, 0.95F, 0.95F);
const godot::Color Grey(0.65F, 0.68F, 0.72F);
const godot::Color Accent(0.45F, 0.85F, 0.95F);
const godot::Color Warning(1, 0.75F, 0.25F);

godot::Label* addLabel(godot::Node& parent, int fontSize, const godot::Color& color) {
    godot::Label* label = memnew(godot::Label);
    label->add_theme_font_size_override("font_size", fontSize);
    label->add_theme_color_override("font_color", color);
    parent.add_child(label);
    return label;
}

godot::Button* addButton(godot::Node& parent, const godot::String& text) {
    godot::Button* button = memnew(godot::Button);
    button->set_text(text);
    button->set_focus_mode(godot::Control::FOCUS_NONE); // Space is OK all the time: it must not submit
    button->set_custom_minimum_size({180, 48});
    button->add_theme_font_size_override("font_size", FontSize);
    parent.add_child(button);
    return button;
}

} // namespace

void SideboardPanel::_ready() {
    godot::Ref<godot::StyleBoxFlat> background;
    background.instantiate();
    background->set_bg_color({0.06F, 0.07F, 0.09F});
    background->set_content_margin_all(16);
    add_theme_stylebox_override("panel", background);

    godot::VBoxContainer* rows = memnew(godot::VBoxContainer);
    rows->add_theme_constant_override("separation", 10);
    add_child(rows);

    godot::HBoxContainer* header = memnew(godot::HBoxContainer);
    rows->add_child(header);
    titleLabel_ = addLabel(*header, 22, White);
    titleLabel_->set_h_size_flags(SIZE_EXPAND_FILL);
    timeLabel_ = addLabel(*header, 26, Accent);

    godot::HBoxContainer* sides = memnew(godot::HBoxContainer);
    sides->set_v_size_flags(SIZE_EXPAND_FILL);
    sides->add_theme_constant_override("separation", 16);
    rows->add_child(sides);
    for (const Side side : {Main, Reserve}) {
        godot::VBoxContainer* column = memnew(godot::VBoxContainer);
        column->set_h_size_flags(SIZE_EXPAND_FILL);
        column->set_stretch_ratio(side == Main ? 2.0F : 1.0F);
        sides->add_child(column);
        countLabels_[side] = addLabel(*column, FontSize, Accent);
        godot::ItemList* list = memnew(godot::ItemList);
        list->set_v_size_flags(SIZE_EXPAND_FILL);
        list->set_focus_mode(FOCUS_NONE);
        list->set_icon_mode(godot::ItemList::ICON_MODE_TOP);
        list->set_max_columns(0);
        list->set_fixed_icon_size(PictureSize);
        list->set_fixed_column_width(PictureSize.x + 8);
        list->set_max_text_lines(2);
        list->set_texture_filter(TEXTURE_FILTER_LINEAR_WITH_MIPMAPS);
        list->add_theme_font_size_override("font_size", 14);
        list->connect("item_clicked", callable_mp(this, &SideboardPanel::onItemClicked).bind(static_cast<int>(side)));
        column->add_child(list);
        lists_[side] = list;
    }

    godot::HBoxContainer* footer = memnew(godot::HBoxContainer);
    rows->add_child(footer);
    noteLabel_ = addLabel(*footer, FontSize, Grey);
    noteLabel_->set_h_size_flags(SIZE_EXPAND_FILL);
    noteLabel_->set_autowrap_mode(godot::TextServer::AUTOWRAP_WORD_SMART);
    undoButton_ = addButton(*footer, "Undo the changes");
    undoButton_->connect("pressed", callable_mp(this, &SideboardPanel::onUndo));
    submitButton_ = addButton(*footer, "Submit the deck");
    godot::Ref<godot::StyleBoxFlat> submitBackground;
    submitBackground.instantiate();
    submitBackground->set_bg_color({0.15F, 0.4F, 0.48F});
    submitBackground->set_corner_radius_all(4);
    submitButton_->add_theme_stylebox_override("normal", submitBackground);
    submitButton_->connect("pressed", callable_mp(this, &SideboardPanel::onSubmitPressed));
    set_visible(false);
}

void SideboardPanel::show(Sideboard& sideboard, CardImages& cardImages, const godot::String& title) {
    sideboard_ = &sideboard;
    cardImages_ = &cardImages;
    titleLabel_->set_text(title);
    refresh();
}

void SideboardPanel::refresh() {
    const Sideboard& sideboard = *sideboard_;
    set_visible(sideboard.isOpen());
    if (!sideboard.isOpen()) {
        return;
    }
    countLabels_[Main]->set_text(godot::vformat("Main deck: %d", sideboard.mainCount()));
    countLabels_[Reserve]->set_text(godot::vformat("Sideboard: %d", sideboard.sideboardCount()));
    fillList(Main);
    fillList(Reserve);

    const std::string problem = sideboard.problem();
    const bool hasToFix = !sideboard.refusal().empty() || !problem.empty();
    noteLabel_->set_text(sideboard.isSubmitted()      ? godot::String("Deck submitted. Waiting for the next game")
                         : !sideboard.refusal().empty() ? godot::String::utf8(sideboard.refusal().c_str())
                         : hasToFix                     ? godot::String(problem.c_str())
                             : godot::String("Click: move a copy to the other side.   Shift + click: move all of them.   Right click (hold) or Z: see it big."));
    noteLabel_->add_theme_color_override("font_color", sideboard.isSubmitted() ? Accent : hasToFix ? Warning : Grey);
    undoButton_->set_disabled(sideboard.isSubmitted() || !sideboard.hasChanged());
    submitButton_->set_disabled(sideboard.isSubmitted() || !problem.empty());
    showTime();
}

void SideboardPanel::showTime() {
    if (!is_visible()) {
        return;
    }
    const int seconds = sideboard_->secondsLeft();
    timeLabel_->set_text(godot::vformat("%d:%02d", seconds / 60, seconds % 60));
    timeLabel_->add_theme_color_override("font_color", seconds <= LowTimeSeconds ? Warning : Accent);
}

std::int32_t SideboardPanel::hoveredCatalogId() const {
    if (!is_visible_in_tree()) {
        return 0;
    }
    for (godot::ItemList* list : lists_) {
        const godot::Vector2 position = list->get_local_mouse_position();
        if (!godot::Rect2({}, list->get_size()).has_point(position)) {
            continue;
        }
        if (const int item = list->get_item_at_position(position, true); item >= 0) {
            return sideboard_->cards()[static_cast<std::size_t>(static_cast<int>(list->get_item_metadata(item)))].catalog_id;
        }
    }
    return 0;
}

void SideboardPanel::fillList(Side side) {
    godot::ItemList* list = lists_[side];
    const double scrolled = list->get_v_scroll_bar()->get_value();
    list->clear();
    for (std::size_t index = 0; index < sideboard_->cards().size(); ++index) {
        const Haste::Protocol::DeckCardT& card = sideboard_->cards()[index];
        const int count = side == Main ? card.main_count : card.sideboard_count;
        if (count == 0) {
            continue;
        }
        const int item = list->add_item(godot::vformat("%d x %s", count, godot::String::utf8(card.name.c_str())), cardImages_->find(card.catalog_id), false);
        list->set_item_metadata(item, static_cast<int>(index));
        list->set_item_tooltip_enabled(item, false);
    }
    list->get_v_scroll_bar()->set_deferred("value", scrolled);
}

void SideboardPanel::onItemClicked(int item, const godot::Vector2& /*position*/, int mouseButton, int side) {
    if (mouseButton != godot::MOUSE_BUTTON_LEFT) {
        return;
    }
    const auto card = static_cast<std::size_t>(static_cast<int>(lists_[static_cast<std::size_t>(side)]->get_item_metadata(item)));
    const int count = godot::Input::get_singleton()->is_key_pressed(godot::KEY_SHIFT) ? sideboard_->mainCount() + sideboard_->sideboardCount() : 1;
    if (side == Main) {
        sideboard_->toSideboard(card, count);
    } else {
        sideboard_->toMain(card, count);
    }
    callable_mp(this, &SideboardPanel::refresh).call_deferred(); // the list is still handling the click
}

void SideboardPanel::onUndo() {
    sideboard_->undoChanges();
    refresh();
}

void SideboardPanel::onSubmitPressed() {
    onSubmit();
    refresh();
}

} // namespace haste
