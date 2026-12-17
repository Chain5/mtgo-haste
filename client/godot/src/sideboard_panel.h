#pragma once

#include <array>
#include <functional>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/panel_container.hpp>

#include "card_images.h"
#include "core/sideboard.h"

namespace haste {

// Between two games: the main deck on the left and the sideboard on the right. A click moves a copy to the other side.
class SideboardPanel : public godot::PanelContainer {
    GDCLASS(SideboardPanel, godot::PanelContainer)

public:
    std::function<void()> onSubmit;

    // Hides it when there is nothing to change.
    void show(Sideboard& sideboard, CardImages& cardImages, const godot::String& title);
    // The only part that changes by itself.
    void showTime();
    // The card under the mouse, or 0.
    std::int32_t hoveredCatalogId() const;

    void _ready() override;

protected:
    static void _bind_methods() {}

private:
    enum Side { Main, Reserve };

    void fillList(Side side);
    void onItemClicked(int item, const godot::Vector2& position, int mouseButton, int side);
    void refresh();
    void onUndo();
    void onSubmitPressed();

    Sideboard* sideboard_ = nullptr;
    CardImages* cardImages_ = nullptr;
    godot::Label* titleLabel_ = nullptr; // these are owned by the scene tree
    godot::Label* timeLabel_ = nullptr;
    godot::Label* noteLabel_ = nullptr;
    std::array<godot::Label*, 2> countLabels_{}; // by Side
    std::array<godot::ItemList*, 2> lists_{}; // by Side
    godot::Button* undoButton_ = nullptr;
    godot::Button* submitButton_ = nullptr;
};

} // namespace haste
