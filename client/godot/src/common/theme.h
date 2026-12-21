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

// The window chrome.
inline const godot::Color TitleBarTop(0.24F, 0.25F, 0.27F);
inline const godot::Color TitleBarBottom(0.13F, 0.13F, 0.14F);
inline const godot::Color FrameFill(0.1F, 0.1F, 0.11F); // the dark frames around the left column's sections
inline const godot::Color FrameBorder(0.25F, 0.26F, 0.28F);
inline const godot::Color HandFill(0.12F, 0.12F, 0.13F);
inline const godot::Color ToolbarButton(0.14F, 0.14F, 0.15F);
inline const godot::Color ToolbarButtonHover(0.22F, 0.22F, 0.24F);
inline const godot::Color ToolbarButtonPressed(0.08F, 0.08F, 0.09F);
inline const godot::Color ToolbarButtonBorder(0.36F, 0.37F, 0.4F);
inline const godot::Color StackBackground(0.2F, 0.21F, 0.23F, 0.97F);
inline const godot::Color StackBorder(0.05F, 0.05F, 0.05F);

// The battlefields and the step bar.
inline const godot::Color RedZoneStone(0.32F, 0.03F, 0.04F);
inline const godot::Color RedZoneEdge(0.13F, 0.01F, 0.01F);
inline const godot::Color StepBarTop(0.15F, 0.15F, 0.16F);
inline const godot::Color StepBarLine(0.32F, 0.32F, 0.34F);
inline const godot::Color CurrentStepFill(0.2F, 0.2F, 0.21F);
inline const godot::Color PlayableInPile(0.55F, 1, 1); // the border of a pile badge when one of its cards can be played
inline const godot::Color PileCardEdge(0.55F, 0.57F, 0.6F);

// The player panels.
inline const godot::Color ClockRunning(0.13F, 0.48F, 1);
inline const godot::Color ClockRunningBorder(0.75F, 0.87F, 1);
inline const godot::Color ClockIdle(0.07F, 0.07F, 0.08F);
inline const godot::Color ClockIdleBorder(0.5F, 0.2F, 0.16F);
inline const godot::Color ClockIdleText(0.82F, 0.82F, 0.84F);
inline const godot::Color AvatarBorder(0.3F, 0.32F, 0.36F);
inline const godot::Color AvatarPlaceholderTop(0.2F, 0.23F, 0.28F);
inline const godot::Color AvatarPlaceholderBottom(0.12F, 0.14F, 0.17F);
inline const godot::Color LowLife(1, 0.42F, 0.36F);

// The prompt.
inline const godot::Color PromptWaiting(0.66F, 0.67F, 0.69F); // while the opponent has to act
inline const godot::Color PromptBorder(0.42F, 0.44F, 0.48F);
inline const godot::Color PromptButtonTop(0.5F, 0.51F, 0.53F);
inline const godot::Color PromptButtonBottom(0.27F, 0.28F, 0.3F);
inline const godot::Color PromptButtonBorder(0.12F, 0.12F, 0.13F);

} // namespace haste::theme
