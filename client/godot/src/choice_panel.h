#pragma once

#include <functional>
#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/spin_box.hpp>

#include "card_images.h"
#include "core/choice_list.h"
#include "haste_generated.h"

namespace haste {

// What has too many answers for the buttons of the prompt: a list to search in, a card to look at, or a number to write.
class ChoicePanel : public godot::PanelContainer {
    GDCLASS(ChoicePanel, godot::PanelContainer)

public:
    // The index in the list, or the number.
    std::function<void(int)> onChoose;
    std::function<void()> onCancel;

    // Null hides it. For the same question as before, what the player wrote stays.
    void showAction(const Haste::Protocol::ActionT* action, const GameState& gameState, CardImages& cardImages);
    void onNewPicture(CardImages& cardImages);
    // Until this is false, the keys are letters and not commands.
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
