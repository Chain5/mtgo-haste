#pragma once

#include <array>
#include <cstdint>
#include <functional>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/panel_container.hpp>

#include "cards/card_images.h"
#include "core/game/sideboard.h"

namespace haste {

// Shown between games: the main deck on the left, the sideboard on the right. Clicking a card moves one copy to the
// other side.
class SideboardPanel : public godot::PanelContainer {
    GDCLASS(SideboardPanel, godot::PanelContainer)

public:
    std::function<void()> onSubmit;

    // Hides the panel when sideboarding is not open.
    void show(Sideboard& sideboard, CardImages& cardImages, const godot::String& title);
    // Updates the countdown, the only part that changes on its own.
    void showTime();
    // Catalog id of the card under the mouse, or 0.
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
    std::array<godot::Label*, 2> countLabels_{}; // indexed by Side
    std::array<godot::ItemList*, 2> lists_{}; // indexed by Side
    godot::Button* undoButton_ = nullptr;
    godot::Button* submitButton_ = nullptr;
};

} // namespace haste
