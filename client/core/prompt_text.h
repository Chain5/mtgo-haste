#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace haste {

// MTGO marks italics in a prompt with "@i": "Scry 2. @i(Click a card.)@i" becomes "Scry 2. (Click a card.)".
std::string toPlainText(std::string_view promptText);

// Lowercase and without accents, for searching: "Lim-Dûl" becomes "lim-dul".
std::string toSearchText(std::string_view text);

// A word with its trailing spaces, a line break, or a mana symbol.
struct TextPiece {
    std::string text;
    // The symbol's characters packed into a number, which the agent uses to name its image. 0 if not a symbol.
    std::int32_t symbolId = 0;

    bool operator==(const TextPiece&) const = default;
};

// "{2G}: Draw" becomes the symbols 2 and G, then ": " and "Draw".
std::vector<TextPiece> splitText(std::string_view text);

// A piece of a game log line.
struct LogPiece {
    enum class Kind { Plain, Player, Card };

    std::string text;
    Kind kind = Kind::Plain;

    bool operator==(const LogPiece&) const = default;
};

// "@PAlice casts @[Shock@:1234,56:@]." becomes the player "Alice", " casts ", the card "Shock" and ".".
std::vector<LogPiece> splitLog(std::string_view text);

} // namespace haste
