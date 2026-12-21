#pragma once

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <optional>
#include <string>

#include "core/interaction.h"
#include "icons.h"
#include "core/table_layout.h"

namespace haste {

// "< 3 >", for the player to divide the combat damage. The area is the one of layoutDamage.
void drawDamage(godot::CanvasItem& canvas, const godot::Ref<godot::Font>& font, const godot::Rect2& area,
                const Interaction::Damage& damage);

// One card on the table. It glides to wherever it is sent.
class CardView : public godot::Control {
    GDCLASS(CardView, godot::Control)

public:
    void setCard(const Haste::Protocol::CardT& card);
    // Null as long as there is none: the card is then drawn as text.
    void setPicture(const godot::Ref<godot::Texture2D>& picture);
    void setPlayable(bool isPlayable);
    // Clicked, and MTGO has not answered yet.
    void setWaiting(bool isWaiting);
    // While the player chooses targets: whether this one can be, whether it is already, and what to write on it.
    void setTarget(bool isLegal, bool isChosen, const std::string& label);
    void setDamage(const std::optional<Interaction::Damage>& damage);
    // The source or a target of what is on the stack: MTGO's blue sight on it.
    void setMarked(Mark mark);
    // Under the mouse: a little bigger, and above the others.
    void setHovered(bool isHovered);
    // Its z index when the mouse is not on it: higher in the stack window.
    void setLayer(int layer);
    // It glides there, or jumps.
    void moveTo(const CardPlacement& placement, bool isInstant = false);
    // Held by the mouse: it does not glide.
    void dragTo(const CardPlacement& placement);
    // For a card that has just changed zone: it starts where the old one was.
    void startFrom(const CardView& previousView);

    void _process(double delta) override;
    void _draw() override;

protected:
    static void _bind_methods() {}

private:
    void applyPose();
    void drawPicture();
    void drawAsText();
    void drawState();
    void drawSummoningSickness();
    void drawBox(const godot::Rect2& area, const godot::Color& color, float cornerRadius);
    void drawOutline(const godot::Color& color, float thickness);
    void drawGlow(const godot::Color& color);
    // What shows of the card: the top of it, in a pile cut at the bottom.
    godot::Vector2 shownSize() const;
    void write(const std::string& text, float baseline, float height, godot::HorizontalAlignment alignment,
               const godot::Color& color);

    struct Pose {
        godot::Vector2 center;
        godot::Vector2 size;
        float angle = 0;
    };

    Haste::Protocol::CardT card_;
    godot::Ref<godot::Texture2D> picture_;
    bool isPlayable_ = false;
    bool isWaiting_ = false;
    bool isLegalTarget_ = false;
    bool isChosenTarget_ = false;
    std::string targetLabel_;
    std::optional<Interaction::Damage> damage_;
    Mark mark_ = Mark::None;
    int layer_ = 0;
    float shownShare_ = 1; // of its height
    bool isHovered_ = false;
    float hoverScale_ = 1;
    Pose pose_;
    Pose targetPose_;
    bool hasPose_ = false;
};

} // namespace haste
