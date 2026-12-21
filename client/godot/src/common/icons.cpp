#include "common/icons.h"

#include <algorithm>
#include <initializer_list>

#include <godot_cpp/classes/fast_noise_lite.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>

namespace haste {

godot::Ref<godot::Texture2D> makeIcon(const char* shape, const char* color, float scale) {
    godot::Ref<godot::Image> image;
    image.instantiate();
    image->load_svg_from_string(
        godot::vformat(R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" fill="none" stroke="%s" stroke-width="1.700" stroke-linecap="round" stroke-linejoin="round">)", color)
            + godot::String(shape).replace("#fff", color) + "</svg>",
        scale);
    image->generate_mipmaps();
    return godot::ImageTexture::create_from_image(image);
}

std::array<godot::Ref<godot::Texture2D>, IconCount> loadIcons() {
    const std::array<const char*, IconCount> shapes{
        R"(<path d="M6 20V10a6 6 0 0 1 12 0v10M3.5 20h17M12 8.5v7M9.3 11h5.4"/>)",
        R"(<circle cx="12" cy="12" r="8"/><path d="M6.5 17.5l11-11"/>)",
        R"(<path d="M2.5 12q9.5-12 19 0q-9.5 12-19 0z"/><circle cx="12" cy="12" r="2.8"/>)",
        R"(<path d="M12 3l8 3v5.5c0 5-3.5 8-8 9.500c-4.500-1.500-8-4.500-8-9.500V6z"/>)",
        R"(<rect x="7.500" y="3.500" width="11" height="14.500" rx="1.500"/><path d="M5 7v12a1.500 1.500 0 0 0 1.500 1.500H15"/>)",
        R"(<rect x="8" y="4" width="8.500" height="13" rx="1.200"/><path d="M8 6.500l-4 1.500l4.200 11.500l3-1M16.500 6.500l3.500 1.500l-4 11.500l-3-1"/>)",
        R"(<path d="M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5"/>)", // corners point outward
        R"(<path d="M9 4v5H4M15 4v5h5M20 15h-5v5M4 15h5v5"/>)", // corners point inward
        GearShape,
        R"(<path d="M4 5h16v11H10l-4 4v-4H4z"/>)",
        KeyboardShape,
        R"(<rect x="5" y="11" width="14" height="10" rx="1.500"/><path d="M8 11V7.500a4 4 0 0 1 8 0V11"/>)",
        R"(<rect x="5" y="11" width="14" height="10" rx="1.500"/><path d="M8 11V7.500a4 4 0 0 1 7.800-1.300"/>)",
        ArrowUpShape,
        ArrowDownShape,
    };
    std::array<godot::Ref<godot::Texture2D>, IconCount> icons;
    for (std::size_t index = 0; index < icons.size(); ++index) {
        icons[index] = makeIcon(shapes[index], "#fff"); // rendered at 3x so they stay sharp on a 4K screen
    }
    return icons;
}

void drawMark(godot::CanvasItem& canvas, Mark mark, godot::Vector2 top, float width) {
    if (mark == Mark::None) {
        return;
    }
    const godot::Color White(1, 1, 1);
    const float outline = std::max(1.5F, width * 0.05F);
    const auto at = [&](float x, float y) { return top + godot::Vector2(x, y) * width; };
    const auto polygon = [&](std::initializer_list<godot::Vector2> points) {
        godot::PackedVector2Array array;
        for (const godot::Vector2& point : points) {
            array.push_back(point);
        }
        return array;
    };
    if (mark == Mark::Source) {
        godot::PackedVector2Array arrow = polygon({at(0, 0), at(0.5F, 1.12F), at(0, 0.92F), at(-0.5F, 1.12F)});
        canvas.draw_colored_polygon(arrow, {0.33F, 0.66F, 0.86F});
        canvas.draw_colored_polygon(polygon({at(0, 0.16F), at(0.2F, 0.62F), at(-0.2F, 0.62F)}), {0.2F, 0.5F, 0.72F});
        arrow.push_back(arrow[0]);
        canvas.draw_polyline(arrow, White, outline, true);
        const godot::Vector2 center = at(0, 0.74F);
        const godot::Color dark(0.08F, 0.16F, 0.24F);
        canvas.draw_circle(center, width * 0.22F, White);
        canvas.draw_arc(center, width * 0.1F, 0, 6.2831853F, 24, dark, outline * 0.7F, true);
        for (const godot::Vector2 direction : {godot::Vector2(1, 0), godot::Vector2(0, 1)}) {
            canvas.draw_line(center - direction * width * 0.17F, center - direction * width * 0.05F, dark, outline * 0.7F, true);
            canvas.draw_line(center + direction * width * 0.05F, center + direction * width * 0.17F, dark, outline * 0.7F, true);
        }
        return;
    }
    godot::PackedVector2Array arrow = polygon({at(-0.5F, 0), at(0, 0.14F), at(0.5F, 0), at(0, 1.08F)});
    canvas.draw_colored_polygon(arrow, {0.86F, 0.42F, 0.14F});
    canvas.draw_colored_polygon(polygon({at(-0.17F, 0.68F), at(0.17F, 0.68F), at(0, 1.0F)}), {0.66F, 0.29F, 0.08F});
    arrow.push_back(arrow[0]);
    canvas.draw_polyline(arrow, White, outline, true);
    const godot::Vector2 center = at(0, 0.4F);
    int ring = 0;
    for (const float radius : {0.24F, 0.18F, 0.12F, 0.06F}) { // alternating white and orange rings, like a target
        canvas.draw_circle(center, width * radius, ring++ % 2 == 0 ? White : godot::Color(0.8F, 0.36F, 0.1F));
    }
}

godot::Ref<godot::Texture2D> makeGrain() {
    constexpr int Size = 256;
    godot::Ref<godot::FastNoiseLite> noise;
    noise.instantiate();
    noise->set_noise_type(godot::FastNoiseLite::TYPE_SIMPLEX_SMOOTH);
    noise->set_frequency(0.06F);
    noise->set_fractal_octaves(5); // adds fine grain on top of the large cloudy shapes
    noise->set_fractal_gain(0.6F);
    godot::Ref<godot::Image> image = noise->get_seamless_image(Size, Size);
    image->convert(godot::Image::FORMAT_RGBA8);
    return godot::ImageTexture::create_from_image(image);
}

} // namespace haste
