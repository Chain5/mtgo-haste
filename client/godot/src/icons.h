#pragma once

#include <array>
#include <cstddef>
#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/texture2d.hpp>

namespace haste {

// The first four in the order of PileKind. FullScreen and Windowed are on the button that switches between the two.
// The others are on the toolbar, on the step bar and on the arrows of the scroll bars.
enum class Icon { Graveyard, Exile, Revealed, Command, Library, Hand, FullScreen, Windowed, Settings, Chat, Keyboard, Locked, Unlocked,
                  ArrowUp, ArrowDown };
constexpr std::size_t IconCount = 15;

inline constexpr const char* KeyboardShape =
    R"(<rect x="2.500" y="6" width="19" height="12" rx="2"/><path d="M6 10h1M10 10h1M14 10h1M18 10h0M7 14h10"/>)";
inline constexpr const char* GearShape = R"(<path fill-rule="evenodd" fill="#fff" stroke="none" d="M9.53 4.39L9.75 1.74L14.25 1.74L14.47 4.39L15.63 4.87L17.66 3.16L20.84 6.34L19.13 8.37L19.61 9.53L22.26 9.75L22.26 14.25L19.61 14.47L19.13 15.63L20.84 17.66L17.66 20.84L15.63 19.13L14.47 19.61L14.25 22.26L9.75 22.26L9.53 19.61L8.37 19.13L6.34 20.84L3.16 17.66L4.87 15.63L4.39 14.47L1.74 14.25L1.74 9.75L4.39 9.53L4.87 8.37L3.16 6.34L6.34 3.16L8.37 4.87ZM15.5 12a3.5 3.5 0 1 0-7 0a3.5 3.5 0 1 0 7 0Z"/>)";
inline constexpr const char* ArrowUpShape = R"(<path d="M5 15l7-7l7 7z" fill="#fff"/>)";
inline constexpr const char* ArrowDownShape = R"(<path d="M5 9l7 7l7-7z" fill="#fff"/>)";

// White, to be colored when drawn.
std::array<godot::Ref<godot::Texture2D>, IconCount> loadIcons();

// An SVG shape on a 24 x 24 grid, drawn with this color, scale times as big.
godot::Ref<godot::Texture2D> makeIcon(const char* shape, const char* color, float scale = 3);

// MTGO's marks on what is on the stack: the blue arrow, up, on it and on its source; the orange one, down, on its targets.
enum class Mark { None, Source, Target };

// The mark, width wide, its top in the middle of top.
void drawMark(godot::CanvasItem& canvas, Mark mark, godot::Vector2 top, float width);

// Grey grain, light and dark spots that repeat without a seam: tinted, it is the stone of MTGO's table.
godot::Ref<godot::Texture2D> makeGrain();

} // namespace haste
