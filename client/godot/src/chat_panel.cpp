#include "chat_panel.h"

#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/tab_bar.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include "core/prompt_text.h"

namespace haste {

namespace {

constexpr int FontSize = 13;
constexpr int ChatTab = 1;
const godot::Color PlainText(0.68F, 0.71F, 0.75F);
const godot::Color CardText(0.92F, 0.93F, 0.95F);
const godot::Color LocalPlayer(0.45F, 0.85F, 0.95F);
const godot::Color OtherPlayer(0.95F, 0.66F, 0.45F);

godot::String toGodot(const std::string& text) {
    return godot::String::utf8(text.c_str());
}

godot::RichTextLabel* makeText() {
    godot::RichTextLabel* text = memnew(godot::RichTextLabel);
    text->set_scroll_follow(true);
    text->set_selection_enabled(true);
    text->set_v_size_flags(godot::Control::SIZE_EXPAND_FILL);
    text->add_theme_font_size_override("normal_font_size", FontSize);
    text->add_theme_color_override("default_color", PlainText);
    return text;
}

void addText(godot::RichTextLabel& label, const std::string& text, const godot::Color& color) {
    label.push_color(color);
    label.add_text(toGodot(text));
    label.pop();
}

} // namespace

void ChatPanel::_ready() {
    godot::Ref<godot::StyleBoxFlat> background;
    background.instantiate();
    background->set_bg_color({0.11F, 0.125F, 0.15F, 0.8F});
    background->set_content_margin_all(8);
    add_theme_stylebox_override("panel", background);
    add_theme_font_size_override("font_size", FontSize);
    get_tab_bar()->set_focus_mode(FOCUS_NONE);

    log_ = makeText();
    add_child(log_);
    godot::VBoxContainer* chatBox = memnew(godot::VBoxContainer);
    add_child(chatBox);
    chat_ = makeText();
    chatBox->add_child(chat_);
    input_ = memnew(godot::LineEdit);
    input_->set_placeholder("Enter: write to the table");
    input_->set_max_length(500);
    input_->add_theme_font_size_override("font_size", FontSize);
    input_->connect("text_submitted", callable_mp(this, &ChatPanel::onSubmitted));
    chatBox->add_child(input_);
    set_tab_title(0, "Log");
    set_tab_title(ChatTab, "Chat");
    set_current_tab(0);
    connect("tab_changed", callable_mp(this, &ChatPanel::onTabChanged));
}

void ChatPanel::showLines(const std::vector<Haste::Protocol::ChatLineT>& chatLines, const std::string& localName,
                          CardImages& symbolImages) {
    if (chatLines.size() < shownCount_) { // another game, or a new connection
        clearLines();
    }
    for (; shownCount_ < chatLines.size(); ++shownCount_) {
        const Haste::Protocol::ChatLineT& chatLine = chatLines[shownCount_];
        if (!chatLine.is_chat) {
            addLogLine(chatLine.text, localName, symbolImages);
            continue;
        }
        const bool isMine = chatLine.sender == localName;
        addText(*chat_, chatLine.sender + ": ", isMine ? LocalPlayer : OtherPlayer);
        addText(*chat_, chatLine.text + "\n", CardText);
        if (!isMine && get_current_tab() != ChatTab) {
            set_tab_title(ChatTab, godot::String::utf8("Chat ●"));
        }
    }
}

void ChatPanel::addLogLine(const std::string& text, const std::string& localName, CardImages& symbolImages) {
    for (const LogPiece& piece : splitLog(text)) {
        if (piece.kind == LogPiece::Kind::Card || piece.text == "Turn") { // MTGO marks it as a player
            addText(*log_, piece.text, CardText);
        } else if (piece.kind == LogPiece::Kind::Player) {
            addText(*log_, piece.text, piece.text.starts_with(localName) ? LocalPlayer : OtherPlayer);
        } else {
            for (const TextPiece& word : splitText(piece.text)) {
                const godot::Ref<godot::Texture2D> picture = word.symbolId != 0 ? symbolImages.find(word.symbolId) : nullptr;
                if (picture.is_valid()) {
                    log_->add_image(picture, FontSize + 1, FontSize + 1);
                } else {
                    isSymbolMissing_ |= word.symbolId != 0;
                    log_->add_text(toGodot(word.symbolId != 0 ? "{" + word.text + "}" : word.text));
                }
            }
        }
    }
    log_->add_text("\n");
}

void ChatPanel::clearLines() {
    log_->clear();
    chat_->clear();
    shownCount_ = 0;
    isSymbolMissing_ = false;
}

void ChatPanel::onNewSymbol() {
    if (isSymbolMissing_) {
        clearLines();
    }
}

void ChatPanel::startWriting() {
    set_current_tab(ChatTab);
    input_->grab_focus();
    input_->edit();
}

void ChatPanel::stopWriting() {
    input_->release_focus();
}

bool ChatPanel::isWriting() const {
    return input_->has_focus();
}

void ChatPanel::onSubmitted(const godot::String& text) {
    if (!text.strip_edges().is_empty() && onSend) {
        onSend(text.utf8().get_data());
    }
    input_->clear();
    stopWriting();
}

void ChatPanel::onTabChanged(int tab) {
    if (tab == ChatTab) {
        set_tab_title(ChatTab, "Chat");
    } else {
        stopWriting();
    }
}

} // namespace haste
