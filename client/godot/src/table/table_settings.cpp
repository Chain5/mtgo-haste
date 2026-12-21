#include "table/table_settings.h"

#include <godot_cpp/classes/config_file.hpp>

namespace haste {

namespace {

constexpr const char* SettingsPath = "user://haste.cfg";

} // namespace

void TableSettings::load() {
    godot::Ref<godot::ConfigFile> file;
    file.instantiate();
    if (file->load(SettingsPath) != godot::OK) {
        return;
    }
    areStepsLocked = file->get_value("table", "steps_locked", false);
    isRedZoneAlwaysOpen = file->get_value("table", "red_zone_open", false);
    isStepBarShown = file->get_value("table", "phase_ladder", true);
    areAnimationsOn = file->get_value("table", "animations", true);
    isChatShown = file->get_value("chat", "chat_shown", true);
    isLogShown = file->get_value("chat", "log_shown", true);
    isIgnoringChat = file->get_value("chat", "ignoring", false);
    isShortcutBarExpanded = file->get_value("table", "shortcut_bar", true);
    leftShare = file->get_value("table", "left_column", leftShare);
    rightShare = file->get_value("table", "chat_column", rightShare);
    const godot::Variant stack = file->get_value("table", "stack_window", godot::Variant());
    if (stack.get_type() == godot::Variant::RECT2) {
        stackShare = stack;
    }
}

void TableSettings::save() const {
    godot::Ref<godot::ConfigFile> file;
    file.instantiate();
    file->set_value("table", "steps_locked", areStepsLocked);
    file->set_value("table", "red_zone_open", isRedZoneAlwaysOpen);
    file->set_value("table", "phase_ladder", isStepBarShown);
    file->set_value("table", "animations", areAnimationsOn);
    file->set_value("chat", "chat_shown", isChatShown);
    file->set_value("chat", "log_shown", isLogShown);
    file->set_value("chat", "ignoring", isIgnoringChat);
    file->set_value("table", "shortcut_bar", isShortcutBarExpanded);
    if (stackShare) {
        file->set_value("table", "stack_window", *stackShare);
    }
    file->set_value("table", "left_column", leftShare);
    file->set_value("table", "chat_column", rightShare);
    file->save(SettingsPath);
}

void TableSettings::restoreDisplayDefaults() {
    const TableSettings defaults;
    isRedZoneAlwaysOpen = defaults.isRedZoneAlwaysOpen;
    isStepBarShown = defaults.isStepBarShown;
    areAnimationsOn = defaults.areAnimationsOn;
    stackShare = defaults.stackShare;
    leftShare = defaults.leftShare;
    rightShare = defaults.rightShare;
}

} // namespace haste
