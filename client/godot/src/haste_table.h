#pragma once

#include <godot_cpp/classes/control.hpp>

namespace haste {

// The game table.
class HasteTable : public godot::Control {
    GDCLASS(HasteTable, godot::Control)

public:
    void _ready() override;

protected:
    static void _bind_methods() {}
};

} // namespace haste
