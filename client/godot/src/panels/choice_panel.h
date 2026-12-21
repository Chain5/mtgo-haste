#pragma once

#include <functional>

#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/spin_box.hpp>

#include "cards/card_images.h"
#include "core/interaction/choice_list.h"
#include "haste_generated.h"

namespace haste {

// For questions with too many answers for the prompt buttons: a searchable list, a grid of card pictures, or a
// number field.
class ChoicePanel : public godot::PanelContainer {
    GDCLASS(ChoicePanel, godot::PanelContainer)

public:
    // Called with the chosen list index, or with the number entered.
    std::function<void(int)> onChoose;
    std::function<void()> onCancel;

    // Null hides the panel. If the question is the same as before, the text the player typed is kept.
    void showAction(const Haste::Protocol::ActionT* action, const GameState& gameState, CardImages& cardImages);
    void onNewPicture(CardImages& cardImages);
    // While this is true, keys type letters instead of triggering commands.
    bool isWriting() const;

    void _ready() override;

protected:
    static void _bind_methods() {}

private:
    void fillList(CardImages* cardImages);
    void onTextChanged(const godot::String& text);
    void onItemClicked(int item, const godot::Vector2& position, int mouseButton);
    void onSubmitted(const godot::String& text);
    void onKey(const godot::Ref<godot::InputEvent>& event);
    void chooseItem(int item);
    void chooseNumber();

    Haste::Protocol::ActionT action_;
    ChoiceList choiceList_;
    godot::LineEdit* search_ = nullptr; // these are owned by the scene tree
    godot::ItemList* list_ = nullptr;
    godot::Control* numberRow_ = nullptr;
    godot::SpinBox* number_ = nullptr;
};

} // namespace haste
