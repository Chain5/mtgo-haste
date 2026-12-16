#pragma once

#include <string>
#include <string_view>

namespace haste {

// MTGO marks the italics of a prompt with "@i": "Scry 2. @i(Click a card.)@i" becomes "Scry 2. (Click a card.)".
std::string toPlainText(std::string_view promptText);

} // namespace haste
