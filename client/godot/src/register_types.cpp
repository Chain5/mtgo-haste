#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "card_view.h"
#include "chat_panel.h"
#include "choice_panel.h"
#include "haste_table.h"
#include "results_panel.h"
#include "shortcut_bar.h"
#include "sideboard_panel.h"

namespace {

void initialize(godot::ModuleInitializationLevel level) {
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        GDREGISTER_INTERNAL_CLASS(haste::CardView);
        GDREGISTER_INTERNAL_CLASS(haste::ChatPanel);
        GDREGISTER_INTERNAL_CLASS(haste::ChoicePanel);
        GDREGISTER_INTERNAL_CLASS(haste::SideboardPanel);
        GDREGISTER_INTERNAL_CLASS(haste::ResultsPanel);
        GDREGISTER_INTERNAL_CLASS(haste::ShortcutBar);
        GDREGISTER_CLASS(haste::HasteTable);
    }
}

void uninitialize(godot::ModuleInitializationLevel) {}

} // namespace

extern "C" GDExtensionBool GDE_EXPORT haste_library_init(
    GDExtensionInterfaceGetProcAddress getProcAddress,
    GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization) {
    const godot::GDExtensionBinding::InitObject initObject(getProcAddress, library, initialization);
    initObject.register_initializer(initialize);
    initObject.register_terminator(uninitialize);
    initObject.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return initObject.init();
}
