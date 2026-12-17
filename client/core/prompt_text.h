#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace haste {

// MTGO marks the italics of a prompt with "@i": "Scry 2. @i(Click a card.)@i" becomes "Scry 2. (Click a card.)".
std::string toPlainText(std::string_view promptText);

// In small letters and without accents, to search in it: "Lim-Dûl" becomes "lim-dul".
std::string toSearchText(std::string_view text);

// A word with the spaces after it, a line break, or a mana symbol.
struct TextPiece {
    std::string text;
    std::int32_t symbolId = 0; // the number its characters make, as the agent names its picture; 0 when it is not a symbol

    bool operator==(const TextPiece&) const = default;
};

// "{2G}: Draw" becomes the symbols 2 and G, then ": " and "Draw".
std::vector<TextPiece> splitText(std::string_view text);

// A piece of a line of the game's log.
struct LogPiece {
    enum class Kind { Plain, Player, Card };

    std::string text;
    Kind kind = Kind::Plain;

    bool operator==(const LogPiece&) const = default;
};

// "@PAlice casts @[Shock@:1234,56:@]." becomes the player "Alice", " casts ", the card "Shock" and ".".
std::vector<LogPiece> splitLog(std::string_view text);

} // namespace haste
