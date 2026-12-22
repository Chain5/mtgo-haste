#include "panels/choice_panel.h"

#include <algorithm>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include "common/theme.h"
#include "core/texts.h"

namespace haste {

namespace {

constexpr std::size_t MaxShown = 200; // more are slow to lay out, and nobody reads them: the player types another letter
constexpr int FontSize = 16;
const godot::Vector2i PictureSize(220, 302);

} // namespace

void ChoicePanel::_ready() {
    godot::Ref<godot::StyleBoxFlat> background;
    background.instantiate();
    background->set_bg_color(theme::Overlay);
    background->set_border_color({0.5F, 0.52F, 0.56F});
    background->set_border_width_all(1);
    background->set_corner_radius_all(8);
    background->set_content_margin_all(16);
    add_theme_stylebox_override("panel", background);

    godot::VBoxContainer* rows = memnew(godot::VBoxContainer);
    add_child(rows);
    search_ = memnew(godot::LineEdit);
    search_->set_placeholder(texts::ChoiceSearchPlaceholder);
    search_->add_theme_font_size_override("font_size", FontSize);
    search_->connect("text_changed", callable_mp(this, &ChoicePanel::onTextChanged));
    search_->connect("text_submitted", callable_mp(this, &ChoicePanel::onSubmitted));
    search_->connect("gui_input", callable_mp(this, &ChoicePanel::onKey));
    rows->add_child(search_);

    list_ = memnew(godot::ItemList);
    list_->set_v_size_flags(SIZE_EXPAND_FILL);
    list_->add_theme_font_size_override("font_size", FontSize);
    list_->set_fixed_icon_size(PictureSize);
    list_->connect("item_clicked", callable_mp(this, &ChoicePanel::onItemClicked));
    list_->connect("item_activated", callable_mp(this, &ChoicePanel::chooseItem));
    rows->add_child(list_);

    numberRow_ = memnew(godot::HBoxContainer);
    rows->add_child(numberRow_);
    number_ = memnew(godot::SpinBox);
    number_->set_h_size_flags(SIZE_EXPAND_FILL);
    number_->set_update_on_text_changed(true);
    number_->get_line_edit()->add_theme_font_size_override("font_size", 24);
    number_->get_line_edit()->connect("text_submitted", callable_mp(this, &ChoicePanel::onSubmitted));
    number_->get_line_edit()->connect("gui_input", callable_mp(this, &ChoicePanel::onKey));
    numberRow_->add_child(number_);
    godot::Button* okButton = memnew(godot::Button);
    okButton->set_text(texts::ChoiceOk);
    okButton->set_custom_minimum_size({100, 48});
    okButton->connect("pressed", callable_mp(this, &ChoicePanel::chooseNumber));
    numberRow_->add_child(okButton);
    set_visible(false);
}

void ChoicePanel::showAction(const Haste::Protocol::ActionT* action, const GameState& gameState, CardImages& cardImages) {
    if (action == nullptr) {
        set_visible(false);
        return;
    }
    const bool isSame = action_ == *action;
    if (isSame && is_visible()) {
        return;
    }
    action_ = *action;
    set_visible(true);
    const bool isNumber = action_.number != nullptr;
    const bool isOfCards = !action_.choice_catalog_ids.empty();
    search_->set_visible(!isNumber && !isOfCards);
    list_->set_visible(!isNumber);
    numberRow_->set_visible(isNumber);
    list_->set_custom_minimum_size({0, get_viewport_rect().size.y * 0.5F});
    set_size({get_size().x, 0}); // shrink to the height of its content
    if (isNumber) {
        number_->set_min(action_.number->minimum);
        number_->set_max(action_.number->maximum);
        number_->set_value(action_.number->initial);
        number_->get_line_edit()->grab_focus();
        number_->get_line_edit()->edit();
        number_->get_line_edit()->select_all();
        return;
    }
    choiceList_ = ChoiceList(action_.choices, gameState);
    if (!isSame) {
        search_->clear();
    }
    list_->set_icon_mode(isOfCards ? godot::ItemList::ICON_MODE_TOP : godot::ItemList::ICON_MODE_LEFT);
    list_->set_max_columns(isOfCards ? 0 : 1);
    fillList(&cardImages);
    if (!isOfCards) {
        search_->grab_focus();
        search_->edit();
    }
}

void ChoicePanel::onNewPicture(CardImages& cardImages) {
    if (is_visible() && !action_.choice_catalog_ids.empty()) {
        fillList(&cardImages);
    }
}

bool ChoicePanel::isWriting() const {
    return search_->has_focus() || number_->get_line_edit()->has_focus();
}

void ChoicePanel::fillList(CardImages* cardImages) {
    list_->clear();
    for (const std::size_t index : choiceList_.find(search_->get_text().utf8().get_data(), MaxShown)) {
        godot::Ref<godot::Texture2D> picture;
        if (cardImages != nullptr && index < action_.choice_catalog_ids.size()) {
            picture = cardImages->find(action_.choice_catalog_ids[index]);
        }
        const int item = list_->add_item(godot::String::utf8(action_.choices[index].c_str()), picture);
        list_->set_item_metadata(item, static_cast<int>(index));
        list_->set_item_tooltip_enabled(item, false);
    }
}

void ChoicePanel::onTextChanged(const godot::String& /*text*/) {
    fillList(nullptr); // only name lists are searchable, and they have no pictures
}

void ChoicePanel::onItemClicked(int item, const godot::Vector2& /*position*/, int mouseButton) {
    if (mouseButton == godot::MOUSE_BUTTON_LEFT) {
        chooseItem(item);
    }
}

void ChoicePanel::onSubmitted(const godot::String& /*text*/) {
    if (action_.number) {
        chooseNumber();
    } else if (list_->get_item_count() > 0) {
        chooseItem(0);
    }
}

void ChoicePanel::onKey(const godot::Ref<godot::InputEvent>& event) {
    const godot::Ref<godot::InputEventKey> key = event;
    if (key.is_valid() && key->is_pressed() && key->get_keycode() == godot::KEY_ESCAPE) {
        accept_event();
        onCancel();
    }
}

void ChoicePanel::chooseItem(int item) {
    onChoose(list_->get_item_metadata(item));
}

void ChoicePanel::chooseNumber() {
    number_->apply();
    onChoose(static_cast<int>(number_->get_value()));
}

} // namespace haste
