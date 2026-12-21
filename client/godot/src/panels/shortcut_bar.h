#pragma once

#include <functional>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/h_box_container.hpp>

namespace haste {

// MTGO's row of shortcut keys above the hand, each labeled with its action. Clicking a key does the same as pressing
// it; the arrow button collapses the row.
class ShortcutBar : public godot::HBoxContainer {
    GDCLASS(ShortcutBar, godot::HBoxContainer)

public:
    std::function<void(godot::Key)> onKey;
    std::function<void(bool)> onExpandedChanged;

    void setExpanded(bool isExpanded);
    bool isExpanded() const { return isExpanded_; }

    void _ready() override;

protected:
    static void _bind_methods() {}

private:
    void onArrowPressed();
    void onKeyPressed(int keycode); // a godot::Key, passed as int so a signal can carry it

    godot::HBoxContainer* keys_ = nullptr; // owned by the scene tree
    godot::Button* arrow_ = nullptr;
    godot::Ref<godot::Texture2D> keyboard_;
    bool isExpanded_ = true;
};

} // namespace haste
