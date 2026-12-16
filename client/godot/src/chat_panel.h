#pragma once

#include <functional>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/rich_text_label.hpp>
#include <godot_cpp/classes/tab_container.hpp>
#include <string>
#include <vector>

#include "card_images.h"
#include "haste_generated.h"

namespace haste {

// What has happened in the game, and the chat with the other player: one tab for each.
class ChatPanel : public godot::TabContainer {
    GDCLASS(ChatPanel, godot::TabContainer)

public:
    // What the player wrote, to be sent.
    std::function<void(const std::string&)> onSend;

    // All the lines of the game: only the new ones are added to what is shown.
    void showLines(const std::vector<Haste::Protocol::ChatLineT>& chatLines, const std::string& localName, CardImages& symbolImages);
    // A symbol was written as text because its picture was not there yet: now it is.
    void onNewSymbol();
    void startWriting();
    // Until this, the keys are letters and not commands.
    void stopWriting();
    bool isWriting() const;

    void _ready() override;

protected:
    static void _bind_methods() {}

private:
    void addLogLine(const std::string& text, const std::string& localName, CardImages& symbolImages);
    void clearLines();
    void onSubmitted(const godot::String& text);
    void onTabChanged(int tab);

    godot::RichTextLabel* log_ = nullptr; // these are owned by the scene tree
    godot::RichTextLabel* chat_ = nullptr;
    godot::LineEdit* input_ = nullptr;
    std::size_t shownCount_ = 0;
    bool isSymbolMissing_ = false;
};

} // namespace haste
