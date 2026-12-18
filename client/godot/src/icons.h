#pragma once

#include <array>
#include <cstddef>
#include <godot_cpp/classes/texture2d.hpp>

namespace haste {

// The first four in the order of PileKind. FullScreen and Windowed are on the button that switches between the two.
enum class Icon { Graveyard, Exile, Revealed, Command, Library, Hand, FullScreen, Windowed };
constexpr std::size_t IconCount = 8;

// White, to be colored when drawn.
std::array<godot::Ref<godot::Texture2D>, IconCount> loadIcons();

} // namespace haste
