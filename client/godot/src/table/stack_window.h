#pragma once

#include <optional>

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/vector2.hpp>

#include "core/layout/table_layout.h"

namespace haste {

// The z index of the stack window: above the chat, the shortcut bar and the cards. Its own cards are one layer higher.
constexpr int StackLayer = 2;

// The movable, resizable window that holds the cards on the stack. The table draws the cards; this owns the panel behind
// them and the dragging of its title bar and corner.
class StackWindow {
public:
    enum class Grip { None, Title, Corner };

    // Creates the panel as the last child of parent, hidden.
    void build(godot::Control& parent, const godot::Ref<godot::Font>& titleFont);

    // The window's area on a table of this size, from its position and size stored as fractions of the table.
    static std::optional<Rect> areaOf(const std::optional<godot::Rect2>& share, godot::Vector2 tableSize);
    static Grip gripAt(const Rect& area, godot::Vector2 position);

    // Shows the panel at area, or hides it when area is empty. Keeps it the last child, so it gets the mouse first.
    void place(const Rect& area);
    void setCursor(godot::Control::CursorShape shape);

    // Starts moving or resizing area if position is on its title bar or corner.
    bool startDrag(const Rect& area, godot::Vector2 position);
    // The new position and size, as fractions of the table. Empty when no drag is in progress.
    std::optional<godot::Rect2> dragTo(godot::Vector2 position, godot::Vector2 tableSize) const;
    // True if a drag was in progress.
    bool endDrag();
    bool isDragging() const { return drag_.has_value(); }
    bool isResizing() const { return drag_ && drag_->isResize; }

private:
    struct Drag {
        bool isResize = false;
        godot::Vector2 start;
        Rect startArea;
    };

    godot::Panel* panel_ = nullptr; // owned by the scene tree
    std::optional<Drag> drag_;
};

} // namespace haste
