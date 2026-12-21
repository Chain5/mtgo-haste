#include "common/draw_utils.h"

#include <cmath>
#include <initializer_list>
#include <utility>

#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>

#include "common/theme.h"
#include "core/interaction/prompt_text.h"

namespace haste {

godot::String toGodot(const std::string& text) {
    return godot::String::utf8(text.c_str());
}

godot::Rect2 toGodot(const Rect& rect) {
    return {rect.x, rect.y, rect.width, rect.height};
}

Rect withMargin(const Rect& rect, float margin) {
    return {rect.x + margin, rect.y + margin, rect.width - 2 * margin, rect.height - 2 * margin};
}

godot::Color withAlpha(const godot::Color& color, float alpha) {
    return {color.r, color.g, color.b, alpha};
}

void drawGradient(godot::CanvasItem& canvas, const Rect& area, const godot::Color& top, const godot::Color& bottom) {
    godot::PackedVector2Array corners;
    corners.push_back({area.x, area.y});
    corners.push_back({area.x + area.width, area.y});
    corners.push_back({area.x + area.width, area.y + area.height});
    corners.push_back({area.x, area.y + area.height});
    godot::PackedColorArray colors;
    colors.push_back(top);
    colors.push_back(top);
    colors.push_back(bottom);
    colors.push_back(bottom);
    canvas.draw_polygon(corners, colors);
}

void drawBox(godot::CanvasItem& canvas, const Rect& area, const godot::Color& color, int cornerRadius, int borderWidth,
             const godot::Color& borderColor) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_corner_radius_all(cornerRadius);
    box->set_border_width_all(borderWidth);
    box->set_border_color(borderColor);
    canvas.draw_style_box(box, toGodot(area));
}

godot::PackedVector2Array shieldOf(const Rect& area) {
    godot::PackedVector2Array shape;
    for (const auto& [px, py] : std::initializer_list<std::pair<float, float>>{
             {0.08F, 0.12F}, {0.5F, 0}, {0.92F, 0.12F}, {0.92F, 0.55F}, {0.78F, 0.8F}, {0.5F, 1}, {0.22F, 0.8F}, {0.08F, 0.55F}}) {
        shape.push_back({area.x + px * area.width, area.y + py * area.height});
    }
    return shape;
}

godot::PackedVector2Array diamondOf(const Rect& area) {
    godot::PackedVector2Array shape;
    shape.push_back({area.x + area.width / 2, area.y});
    shape.push_back({area.x + area.width, area.y + area.height / 2});
    shape.push_back({area.x + area.width / 2, area.y + area.height});
    shape.push_back({area.x, area.y + area.height / 2});
    return shape;
}

godot::PackedVector2Array eyeOf(const Rect& area) {
    godot::PackedVector2Array shape;
    constexpr int Points = 24;
    for (int index = 0; index < Points; ++index) {
        const float angle = static_cast<float>(index) * 6.2831853F / Points;
        shape.push_back({area.x + area.width / 2 + std::cos(angle) * area.width / 2,
                         area.y + area.height / 2 + std::sin(angle) * area.height * 0.36F});
    }
    return shape;
}

void drawBadgeShape(godot::CanvasItem& canvas, const godot::PackedVector2Array& shape, const godot::Color& border) {
    canvas.draw_colored_polygon(shape, theme::BadgeBottom);
    godot::PackedVector2Array outline = shape;
    outline.push_back(shape[0]);
    canvas.draw_polyline(outline, border, 1.5F, true);
}

int drawText(godot::CanvasItem& canvas, const godot::Ref<godot::Font>& font, CardImages& symbols, const std::string& text,
             const Rect& area, int fontSize, int maxLines, const godot::Color& color, int firstLine) {
    const float lineHeight = font->get_height(fontSize);
    const float symbolSize = static_cast<float>(fontSize) * 1.1F;
    const float ascent = font->get_ascent(fontSize);
    float x = 0;
    int line = 0;
    for (const TextPiece& piece : splitText(text)) {
        const godot::String word = toGodot(piece.text);
        const godot::Ref<godot::Texture2D> picture = piece.symbolId != 0 ? symbols.find(piece.symbolId) : nullptr;
        const float width = picture.is_valid() ? symbolSize + 2 : font->get_string_size(word, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x;
        // Trailing spaces may stick out past the right edge.
        const float inkWidth = picture.is_valid()
            ? width : font->get_string_size(word.strip_edges(false, true), godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize).x;
        if (piece.text == "\n" || (x > 0 && x + inkWidth > area.width)) {
            x = 0;
            ++line;
        }
        if (piece.text == "\n" || line < firstLine || line >= firstLine + maxLines) {
            x += piece.text == "\n" ? 0 : width;
            continue; // counted but not drawn
        }
        const float top = area.y + static_cast<float>(line - firstLine) * lineHeight;
        if (picture.is_valid()) {
            canvas.draw_texture_rect(picture, {area.x + x, top + (lineHeight - symbolSize) / 2, symbolSize, symbolSize}, false);
        } else {
            canvas.draw_string(font, {area.x + x, top + ascent}, word, godot::HORIZONTAL_ALIGNMENT_LEFT, -1, fontSize, color);
        }
        x += width;
    }
    return x > 0 ? line + 1 : line;
}

} // namespace haste
