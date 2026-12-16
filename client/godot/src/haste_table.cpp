#include "haste_table.h"

#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include "haste_generated.h"

namespace haste {

void HasteTable::_ready() {
    const godot::String text =
        godot::vformat("mtgo-haste, protocol v%d", static_cast<int>(Haste::Protocol::ProtocolVersion::Current));
    godot::UtilityFunctions::print(text);

    auto* label = memnew(godot::Label);
    label->set_text(text);
    label->set_anchors_and_offsets_preset(PRESET_CENTER);
    add_child(label);
}

} // namespace haste
