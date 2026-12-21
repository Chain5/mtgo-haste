#pragma once

#include <godot_cpp/variant/color.hpp>

// The colors of MTGO's game window, shared by every panel.
namespace haste::theme {

inline const godot::Color White(0.95F, 0.95F, 0.95F);
inline const godot::Color Grey(0.65F, 0.68F, 0.72F);
inline const godot::Color Accent(0.45F, 0.72F, 1.0F); // MTGO's light blue
inline const godot::Color LegalTarget(1, 0.75F, 0.25F);
inline const godot::Color ChosenTarget(0.4F, 0.95F, 0.45F);
inline const godot::Color RedZone(0.8F, 0.13F, 0.11F);

inline const godot::Color Black(0.043F, 0.043F, 0.043F); // behind everything: the columns, the hand
inline const godot::Color Overlay(0.04F, 0.04F, 0.045F, 0.97F);
inline const godot::Color FieldOfActive(0.541F, 0.584F, 0.647F); // the player of the turn: light slate
inline const godot::Color FieldOfOther(0.231F, 0.263F, 0.314F);
inline const godot::Color FieldBorder(0.604F, 0.643F, 0.698F);
inline const godot::Color StepBar(0.078F, 0.078F, 0.078F);
inline const godot::Color StepText(0.6F, 0.6F, 0.6F);
inline const godot::Color CurrentStep(0.878F, 0.565F, 0.165F); // the gold ring
inline const godot::Color BadgeTop(0.24F, 0.5F, 0.85F);
inline const godot::Color BadgeBottom(0.11F, 0.31F, 0.63F);
inline const godot::Color Prompt(0.933F, 0.941F, 0.953F);
inline const godot::Color PromptText(0.1F, 0.1F, 0.12F);
inline const godot::Color Automation(0.7F, 0.36F, 0);
inline const godot::Color Button(0.22F, 0.22F, 0.24F);
inline const godot::Color ChatBackground(1, 1, 1);
inline const godot::Color ChatText(0.08F, 0.08F, 0.08F);
inline const godot::Color ChatPlayer(0.165F, 0.435F, 0.859F);
inline const godot::Color ChatCard(0.1F, 0.1F, 0.82F);

} // namespace haste::theme
