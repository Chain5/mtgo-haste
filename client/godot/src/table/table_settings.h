#pragma once

#include <optional>

#include <godot_cpp/variant/rect2.hpp>

#include "core/layout/table_layout.h"

namespace haste {

// The player's display choices, kept in user://haste.cfg from one session to the next.
struct TableSettings {
    // The "Display Settings" section of the menu, as in MTGO.
    bool isRedZoneAlwaysOpen = false;
    bool isStepBarShown = true;
    bool areAnimationsOn = true;
    // The chat button's menu.
    bool isChatShown = true;
    bool isLogShown = true;
    bool isIgnoringChat = false;

    bool areStepsLocked = false;
    bool isShortcutBarExpanded = true;
    float leftShare = TableOptions{}.leftShare;
    float rightShare = TableOptions{}.rightShare;
    // The stack window's position and size as fractions of the table. Empty: the default position.
    std::optional<godot::Rect2> stackShare;

    // Keeps the defaults when there is no file yet.
    void load();
    void save() const;
    // "Restore Defaults" in the menu: the display settings and the window layout only.
    void restoreDisplayDefaults();

    TableOptions tableOptions() const { return {isRedZoneAlwaysOpen, isStepBarShown, leftShare, rightShare}; }
};

} // namespace haste
