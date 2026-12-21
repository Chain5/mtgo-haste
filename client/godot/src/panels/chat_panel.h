#pragma once

#include <functional>
#include <string>
#include <vector>

#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/rich_text_label.hpp>

#include "cards/card_images.h"
#include "haste_generated.h"

namespace haste {

// MTGO's "Chat & Game Log" panel: the game log on top, the chat with the opponent below it.
class ChatPanel : public godot::PanelContainer {
    GDCLASS(ChatPanel, godot::PanelContainer)

public:
    // Called with the text the player typed, to be sent.
    std::function<void(const std::string&)> onSend;

    // Takes all the lines of the game; only the ones not shown yet are added.
    void showLines(const std::vector<Haste::Protocol::ChatLineT>& chatLines, CardImages& symbolImages);
    // A symbol picture has finished loading; lines that showed a symbol as text are redrawn with it.
    void onNewSymbol();
    void startWriting();
    // Ends typing. Until then, keys type letters instead of triggering commands.
    void stopWriting();
    bool isWriting() const;
    // MTGO's chat menu: Hide Chat, Hide Game Log, Ignore Chat. While ignoring chat, the player still sees
    // their own messages (from localName).
    void setOptions(bool isChatShown, bool isLogShown, bool isIgnoring, const std::string& localName);

    void _ready() override;

protected:
    static void _bind_methods() {}

private:
    void addLogLine(const std::string& text, CardImages& symbolImages);
    void clearLines();
    void onSubmitted(const godot::String& text);
    void onSendPressed();
    void addText(godot::RichTextLabel& label, const std::string& text, const godot::Color& color, bool isItalic = false);
    void addTime(godot::RichTextLabel& label, const std::string& time);
    godot::RichTextLabel* makeText();

    godot::RichTextLabel* log_ = nullptr; // these are owned by the scene tree
    godot::RichTextLabel* chat_ = nullptr;
    godot::LineEdit* input_ = nullptr;
    godot::Control* line_ = nullptr; // separator between the log and the chat
    godot::Control* inputRow_ = nullptr;
    bool isIgnoring_ = false;
    std::string localName_;
    godot::Ref<godot::Font> italic_; // for card names
    godot::Ref<godot::Texture2D> upArrow_; // for the scroll bars
    godot::Ref<godot::Texture2D> downArrow_;
    std::size_t shownCount_ = 0;
    bool isSymbolMissing_ = false;
};

} // namespace haste
