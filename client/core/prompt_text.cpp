#include "core/prompt_text.h"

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

} // namespace haste
