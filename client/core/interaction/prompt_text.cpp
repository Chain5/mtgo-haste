#include "core/interaction/prompt_text.h"

#include <algorithm>

namespace haste {

std::string toPlainText(std::string_view promptText) {
    constexpr std::string_view ItalicMark = "@i";
    std::string plainText;
    plainText.reserve(promptText.size());
    while (!promptText.empty()) {
        if (promptText.starts_with(ItalicMark)) {
            promptText.remove_prefix(ItalicMark.size());
        } else {
            plainText += promptText.front();
            promptText.remove_prefix(1);
        }
    }
    return plainText;
}

std::string toSearchText(std::string_view text) {
    // Plain letters for U+00C0 to U+00FF, the only accented characters in MTGO's names.
    constexpr std::string_view Plain = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    static_assert(Plain.size() == 64);
    std::string searchText;
    searchText.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char letter = text[index];
        if (letter == '\xC3' && index + 1 < text.size()) {
            searchText += Plain[static_cast<unsigned char>(text[++index]) & 0x3F];
        } else {
            searchText += letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
        }
    }
    return searchText;
}

std::vector<TextPiece> splitText(std::string_view text) {
    std::vector<TextPiece> pieces;
    while (!text.empty()) {
        const std::size_t end = text.front() == '{' ? text.find('}') : std::string_view::npos;
        if (end != std::string_view::npos) {
            std::string_view symbols = text.substr(1, end - 1);
            text.remove_prefix(end + 1);
            while (!symbols.empty()) {
                // A hybrid symbol has four characters: "#rg-" is red or green.
                const std::string_view symbol = symbols.substr(0, symbols.front() == '#' ? 4 : 1);
                symbols.remove_prefix(symbol.size());
                std::int32_t symbolId = 0;
                for (const char letter : symbol) {
                    symbolId = symbolId * 256 + static_cast<unsigned char>(letter);
                }
                pieces.push_back({std::string(symbol), symbolId});
            }
            continue;
        }
        std::size_t length = 1;
        if (text.front() != '\n') {
            length = std::min(text.find_first_of(" \n{", 1), text.size());
            while (length < text.size() && text[length] == ' ') {
                ++length;
            }
        }
        pieces.push_back({std::string(text.substr(0, length))});
        text.remove_prefix(length);
    }
    return pieces;
}

std::vector<LogPiece> splitLog(std::string_view text) {
    std::vector<LogPiece> pieces;
    const auto add = [&](std::string_view words, LogPiece::Kind kind) {
        if (words.empty()) {
            return;
        }
        if (kind == LogPiece::Kind::Plain && !pieces.empty() && pieces.back().kind == kind) {
            pieces.back().text += words;
        } else {
            pieces.push_back({std::string(words), kind});
        }
    };
    while (!text.empty()) {
        if (text.starts_with("@i")) {
            text.remove_prefix(2);
        } else if (text.starts_with("@P")) {
            text.remove_prefix(2);
            const std::size_t end = std::min(text.find_first_of(" @"), text.size());
            add(text.substr(0, end), LogPiece::Kind::Player);
            text.remove_prefix(end);
        } else if (const std::size_t nameEnd = text.find("@:"), cardEnd = text.find(":@]");
                   text.starts_with("@[") && nameEnd < cardEnd && cardEnd != std::string_view::npos) {
            add(text.substr(2, nameEnd - 2), LogPiece::Kind::Card);
            text.remove_prefix(cardEnd + 3);
        } else {
            const std::size_t end = std::min(text.find('@', 1), text.size());
            add(text.substr(0, end), LogPiece::Kind::Plain);
            text.remove_prefix(end);
        }
    }
    return pieces;
}

} // namespace haste
