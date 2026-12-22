#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include "common/icons.h"
#include "core/interaction/interaction.h"
#include "core/layout/table_layout.h"

namespace haste {

// Draws "< 3 >", the control the player uses to assign combat damage. The area comes from layoutDamage.
void drawDamage(godot::CanvasItem& canvas, const godot::Ref<godot::Font>& font, const godot::Rect2& area,
                const Interaction::Damage& damage);

// One card on the table. It glides smoothly to each new position.
class CardView : public godot::Control {
    GDCLASS(CardView, godot::Control)

public:
    void setCard(const Haste::Protocol::CardT& card);
    // Null until the picture is loaded; until then the card is drawn as text.
    void setPicture(const godot::Ref<godot::Texture2D>& picture);
    void setPlayable(bool isPlayable);
    // The card was clicked and MTGO has not answered yet.
    void setWaiting(bool isWaiting);
    // While the player chooses targets: whether this card is a legal target, whether it is already chosen, and the
    // label to draw on it.
    void setTarget(bool isLegal, bool isChosen, const std::string& label);
    void setDamage(const std::optional<Interaction::Damage>& damage);
    // The card is the source or a target of something on the stack: MTGO draws its blue crosshair on it.
    void setMarked(Mark mark);
    // While hovered: drawn slightly larger and above the other cards.
    void setHovered(bool isHovered);
    // Z index when not hovered: higher in the stack window.
    void setLayer(int layer);
    // Glides to the placement, or jumps there if isInstant is set.
    void moveTo(const CardPlacement& placement, bool isInstant = false);
    // While dragged by the mouse the card follows it without gliding.
    void dragTo(const CardPlacement& placement);
    // For a card that has just changed zone: it starts from where its previous view was.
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
    // The visible part of the card: in a pile only its top shows, the rest is cut off.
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
    float shownShare_ = 1; // fraction of its height that is visible
    bool isHovered_ = false;
    float hoverScale_ = 1;
    Pose pose_;
    Pose targetPose_;
    bool hasPose_ = false;
    std::uint64_t lastWaveFrame_ = 0;
};

} // namespace haste
