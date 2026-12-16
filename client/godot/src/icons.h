#pragma once

#include <array>
#include <godot_cpp/classes/texture2d.hpp>

namespace haste {

enum class Icon { Graveyard, Exile, Revealed, Command, Library, Hand }; // the first four in the order of PileKind

// White, to be colored when drawn.
std::array<godot::Ref<godot::Texture2D>, 6> loadIcons();

} // namespace haste
