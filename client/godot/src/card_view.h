#pragma once

#include <godot_cpp/classes/control.hpp>

#include "core/table_layout.h"

namespace haste {

// One card on the table. It glides to wherever it is sent.
class CardView : public godot::Control {
    GDCLASS(CardView, godot::Control)

public:
    void setCard(const Haste::Protocol::CardT& card);
    // While the player chooses targets: whether this one can be, and how many times it is already.
    void setTarget(bool isLegal, int timesChosen);
    void moveTo(const CardPlacement& placement);
    // For a card that has just changed zone: it starts where the old one was.
    void startFrom(const CardView& previousView);

    void _process(double delta) override;
    void _draw() override;

protected:
    static void _bind_methods() {}

private:
    void applyPose();

    struct Pose {
        godot::Vector2 center;
        godot::Vector2 size;
        float angle = 0;
    };

    Haste::Protocol::CardT card_;
    bool isLegalTarget_ = false;
    int timesChosen_ = 0;
    Pose pose_;
    Pose targetPose_;
    bool hasPose_ = false;
};

} // namespace haste
