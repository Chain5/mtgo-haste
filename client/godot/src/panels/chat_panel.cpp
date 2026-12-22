#include "panels/chat_panel.h"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/font_variation.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/v_scroll_bar.hpp>

#include "common/icons.h"
#include "common/theme.h"
#include "core/interaction/prompt_text.h"
#include "core/texts.h"

namespace haste {

namespace {

constexpr int FontSize = 14;

godot::String toGodot(const std::string& text) {
    return godot::String::utf8(text.c_str());
}

godot::Ref<godot::StyleBoxFlat> boxOf(const godot::Color& color, int margin) {
    godot::Ref<godot::StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_content_margin_all(static_cast<float>(margin));
    return box;
}

} // namespace

godot::RichTextLabel* ChatPanel::makeText() {
    godot::RichTextLabel* text = memnew(godot::RichTextLabel);
    text->set_scroll_follow(true);
    text->set_selection_enabled(true);
    text->set_v_size_flags(SIZE_EXPAND_FILL);
    text->add_theme_font_size_override("normal_font_size", FontSize);
    text->add_theme_color_override("default_color", theme::ChatText);
    text->add_theme_color_override("selection_color", {0.7F, 0.82F, 1});
    text->add_theme_constant_override("line_separation", 3);
    text->add_theme_stylebox_override("normal", boxOf(theme::ChatBackground, 8));
    // MTGO's scroll bar: gray, with an arrow at each end.
    godot::VScrollBar* bar = text->get_v_scroll_bar();
    bar->add_theme_icon_override("decrement", upArrow_);
    bar->add_theme_icon_override("decrement_highlight", upArrow_);
    bar->add_theme_icon_override("decrement_pressed", upArrow_);
    bar->add_theme_icon_override("increment", downArrow_);
    bar->add_theme_icon_override("increment_highlight", downArrow_);
    bar->add_theme_icon_override("increment_pressed", downArrow_);
    bar->add_theme_stylebox_override("scroll", boxOf({0.86F, 0.86F, 0.87F}, 0));
    godot::Ref<godot::StyleBoxFlat> grabber = boxOf({0.6F, 0.6F, 0.62F}, 0);
    grabber->set_corner_radius_all(5);
    grabber->set_content_margin_all(5);
    bar->add_theme_stylebox_override("grabber", grabber);
    bar->add_theme_stylebox_override("grabber_highlight", grabber);
    bar->add_theme_stylebox_override("grabber_pressed", grabber);
    return text;
}

void ChatPanel::_ready() {
    add_theme_stylebox_override("panel", boxOf(theme::ChatBackground, 0));
    upArrow_ = makeIcon(ArrowUpShape, "#3a3a3a", 0.6F); // scaled to the width of the scroll bar
    downArrow_ = makeIcon(ArrowDownShape, "#3a3a3a", 0.6F);
    godot::VBoxContainer* rows = memnew(godot::VBoxContainer);
    rows->add_theme_constant_override("separation", 0);
    add_child(rows);

    // MTGO's tab: a white tab on a black strip.
    godot::PanelContainer* strip = memnew(godot::PanelContainer);
    godot::Ref<godot::StyleBoxFlat> stripBox = boxOf(theme::Black, 0);
    stripBox->set_content_margin(godot::SIDE_TOP, 6);
    stripBox->set_content_margin(godot::SIDE_LEFT, 4);
    strip->add_theme_stylebox_override("panel", stripBox);
    rows->add_child(strip);
    godot::HBoxContainer* tabs = memnew(godot::HBoxContainer);
    strip->add_child(tabs);
    godot::Label* title = memnew(godot::Label);
    title->set_text(texts::ChatTitle);
    title->add_theme_font_size_override("font_size", FontSize + 1);
    title->add_theme_color_override("font_color", theme::ChatText);
    godot::Ref<godot::StyleBoxFlat> tab = boxOf(theme::ChatBackground, 0);
    tab->set_content_margin(godot::SIDE_LEFT, 10);
    tab->set_content_margin(godot::SIDE_RIGHT, 14);
    tab->set_content_margin(godot::SIDE_TOP, 6);
    tab->set_content_margin(godot::SIDE_BOTTOM, 6);
    tab->set_corner_radius(godot::CORNER_TOP_LEFT, 3);
    tab->set_corner_radius(godot::CORNER_TOP_RIGHT, 3);
    title->add_theme_stylebox_override("normal", tab);
    tabs->add_child(title);

    godot::Ref<godot::FontVariation> italic;
    italic.instantiate();
    italic->set_base_font(get_theme_default_font());
    italic->set_variation_transform({1, 0, 0.2F, 1, 0, 0}); // slanted to fake italics
    italic_ = italic;

    log_ = makeText();
    log_->set_stretch_ratio(1.3F);
    rows->add_child(log_);
    godot::ColorRect* line = memnew(godot::ColorRect);
    line->set_color({0.55F, 0.56F, 0.6F});
    line->set_custom_minimum_size({0, 2});
    rows->add_child(line);
    line_ = line;
    chat_ = makeText();
    rows->add_child(chat_);

    godot::HBoxContainer* inputRow = memnew(godot::HBoxContainer);
    rows->add_child(inputRow);
    inputRow_ = inputRow;
    input_ = memnew(godot::LineEdit);
    input_->set_placeholder(texts::ChatPlaceholder);
    input_->set_max_length(500);
    input_->set_h_size_flags(SIZE_EXPAND_FILL);
    input_->add_theme_font_size_override("font_size", FontSize);
    input_->add_theme_color_override("font_color", theme::ChatText);
    input_->add_theme_color_override("font_placeholder_color", {0.55F, 0.55F, 0.58F});
    input_->add_theme_color_override("caret_color", theme::ChatText);
    godot::Ref<godot::StyleBoxFlat> field = boxOf({0.97F, 0.97F, 0.98F}, 8);
    field->set_border_width(godot::SIDE_TOP, 1);
    field->set_border_color({0.8F, 0.8F, 0.82F});
    input_->add_theme_stylebox_override("normal", field);
    input_->add_theme_stylebox_override("focus", field);
    input_->connect("text_submitted", callable_mp(this, &ChatPanel::onSubmitted));
    inputRow->add_child(input_);
    godot::Button* send = memnew(godot::Button);
    send->set_text(texts::ChatSend);
    send->set_focus_mode(FOCUS_NONE);
    send->add_theme_font_size_override("font_size", FontSize - 1);
    send->add_theme_color_override("font_color", {0.75F, 0.75F, 0.77F});
    send->add_theme_stylebox_override("normal", boxOf({0.42F, 0.43F, 0.45F}, 8));
    send->add_theme_stylebox_override("hover", boxOf({0.5F, 0.51F, 0.53F}, 8));
    send->add_theme_stylebox_override("pressed", boxOf({0.35F, 0.36F, 0.38F}, 8));
    send->connect("pressed", callable_mp(this, &ChatPanel::onSendPressed));
    inputRow->add_child(send);
}

void ChatPanel::addText(godot::RichTextLabel& label, const std::string& text, const godot::Color& color, bool isItalic) {
    if (isItalic) {
        label.push_font(italic_, FontSize);
    }
    label.push_color(color);
    label.add_text(toGodot(text));
    label.pop();
    if (isItalic) {
        label.pop();
    }
}

void ChatPanel::addTime(godot::RichTextLabel& label, const std::string& time) {
    if (!time.empty()) {
        addText(label, time + ": ", {0.55F, 0.55F, 0.58F});
    }
}

void ChatPanel::showLines(const std::vector<Haste::Protocol::ChatLineT>& chatLines, CardImages& symbolImages) {
    if (chatLines.size() < shownCount_) { // a new game or a new connection
        clearLines();
    }
    for (; shownCount_ < chatLines.size(); ++shownCount_) {
        const Haste::Protocol::ChatLineT& chatLine = chatLines[shownCount_];
        if (!chatLine.is_chat) {
            addTime(*log_, chatLine.time);
            addLogLine(chatLine.text, symbolImages);
            continue;
        }
        if (isIgnoring_ && chatLine.sender != localName_) {
            continue;
        }
        addTime(*chat_, chatLine.time);
        addText(*chat_, chatLine.sender, theme::ChatPlayer);
        addText(*chat_, ": " + chatLine.text + "\n", theme::ChatText);
    }
}

void ChatPanel::addLogLine(const std::string& text, CardImages& symbolImages) {
    for (const LogPiece& piece : splitLog(text)) {
        if (piece.kind == LogPiece::Kind::Card) {
            addText(*log_, piece.text, theme::ChatCard, true);
        } else if (piece.kind == LogPiece::Kind::Player) { // also "Turn", which MTGO highlights the same way
            addText(*log_, piece.text, theme::ChatPlayer);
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

void ChatPanel::setOptions(bool isChatShown, bool isLogShown, bool isIgnoring, const std::string& localName) {
    chat_->set_visible(isChatShown);
    inputRow_->set_visible(isChatShown);
    log_->set_visible(isLogShown);
    line_->set_visible(isChatShown && isLogShown);
    if (isIgnoring != isIgnoring_ || localName != localName_) {
        isIgnoring_ = isIgnoring;
        localName_ = localName;
        clearLines(); // the next showLines rewrites everything with the new filter
    }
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

void ChatPanel::onSendPressed() {
    onSubmitted(input_->get_text());
}

} // namespace haste
