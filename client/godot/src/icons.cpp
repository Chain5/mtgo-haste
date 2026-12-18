#include "icons.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>

namespace haste {

std::array<godot::Ref<godot::Texture2D>, IconCount> loadIcons() {
    constexpr float Scale = 3; // sharp also on a 4K screen
    const std::array<const char*, IconCount> shapes{
        R"(<path d="M6 20V10a6 6 0 0 1 12 0v10M3.5 20h17M12 8.5v7M9.3 11h5.4"/>)",
        R"(<circle cx="12" cy="12" r="8"/><path d="M6.5 17.5l11-11"/>)",
        R"(<path d="M2.5 12q9.5-12 19 0q-9.5 12-19 0z"/><circle cx="12" cy="12" r="2.8"/>)",
        R"(<path d="M12 3l8 3v5.5c0 5-3.5 8-8 9.500c-4.500-1.500-8-4.500-8-9.500V6z"/>)",
        R"(<rect x="7.500" y="3.500" width="11" height="14.500" rx="1.500"/><path d="M5 7v12a1.500 1.500 0 0 0 1.500 1.500H15"/>)",
        R"(<rect x="8" y="4" width="8.500" height="13" rx="1.200"/><path d="M8 6.500l-4 1.500l4.200 11.500l3-1M16.500 6.500l3.500 1.500l-4 11.500l-3-1"/>)",
        R"(<path d="M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5"/>)", // the corners go out
        R"(<path d="M9 4v5H4M15 4v5h5M20 15h-5v5M4 15h5v5"/>)", // the corners come in
    };
    std::array<godot::Ref<godot::Texture2D>, IconCount> icons;
    for (std::size_t index = 0; index < icons.size(); ++index) {
        godot::Ref<godot::Image> image;
        image.instantiate();
        image->load_svg_from_string(
            godot::String(R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" fill="none" stroke="#fff" stroke-width="1.700" stroke-linecap="round" stroke-linejoin="round">)")
                + shapes[index] + "</svg>",
            Scale);
        image->generate_mipmaps();
        icons[index] = godot::ImageTexture::create_from_image(image);
    }
    return icons;
}

} // namespace haste
