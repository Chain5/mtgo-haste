#pragma once

#include <functional>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/rich_text_label.hpp>
#include <string>
#include <vector>

#include "card_images.h"
#include "haste_generated.h"

namespace haste {

// MTGO's "Chat & Game Log": what has happened in the game above, the chat with the other player under it.
class ChatPanel : public godot::PanelContainer {
    GDCLASS(ChatPanel, godot::PanelContainer)

public:
    // What the player wrote, to be sent.
    std::function<void(const std::string&)> onSend;

    // All the lines of the game: only the new ones are added to what is shown.
    void showLines(const std::vector<Haste::Protocol::ChatLineT>& chatLines, CardImages& symbolImages);
    // A symbol was written as text because its picture was not there yet: now it is.
    void onNewSymbol();
    void startWriting();
    // Until this, the keys are letters and not commands.
    void stopWriting();
    bool isWriting() const;
    // MTGO's chat menu: Hide Chat, Hide Game Log, Ignore Chat. Who ignores still sees what localName writes.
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
    godot::Control* line_ = nullptr; // between the log and the chat
    godot::Control* inputRow_ = nullptr;
    bool isIgnoring_ = false;
    std::string localName_;
    godot::Ref<godot::Font> italic_; // for the names of the cards
    godot::Ref<godot::Texture2D> upArrow_; // of the scroll bars
    godot::Ref<godot::Texture2D> downArrow_;
    std::size_t shownCount_ = 0;
    bool isSymbolMissing_ = false;
};

} // namespace haste
