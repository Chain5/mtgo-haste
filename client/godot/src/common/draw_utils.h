#pragma once

#include <string>

#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/string.hpp>

#include "cards/card_images.h"
#include "core/layout/table_layout.h"

// Drawing helpers shared by the table and its panels.
namespace haste {

godot::String toGodot(const std::string& text);
godot::Rect2 toGodot(const Rect& rect);
// A negative margin grows the rectangle.
Rect withMargin(const Rect& rect, float margin);
godot::Color withAlpha(const godot::Color& color, float alpha);

// A vertical gradient from top to bottom.
void drawGradient(godot::CanvasItem& canvas, const Rect& area, const godot::Color& top, const godot::Color& bottom);
void drawBox(godot::CanvasItem& canvas, const Rect& area, const godot::Color& color, int cornerRadius, int borderWidth = 0,
             const godot::Color& borderColor = {});

// The outlines of MTGO's blue badges.
godot::PackedVector2Array shieldOf(const Rect& area);
godot::PackedVector2Array diamondOf(const Rect& area);
godot::PackedVector2Array eyeOf(const Rect& area);
void drawBadgeShape(godot::CanvasItem& canvas, const godot::PackedVector2Array& shape, const godot::Color& border);

// Draws text wrapped to area.width, with mana symbols such as "{G}" drawn as pictures from symbols.
// Draws at most maxLines lines, starting at line firstLine. Returns the number of lines of the whole text.
int drawText(godot::CanvasItem& canvas, const godot::Ref<godot::Font>& font, CardImages& symbols, const std::string& text,
             const Rect& area, int fontSize, int maxLines, const godot::Color& color, int firstLine = 0);

} // namespace haste
