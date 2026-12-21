#pragma once

#include <functional>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/panel_container.hpp>

namespace haste {

// MTGO's "Results" window at the end of a game: who won and what comes next.
class ResultsPanel : public godot::PanelContainer {
    GDCLASS(ResultsPanel, godot::PanelContainer)

public:
    enum class Next { Nothing, Sideboarding, Lobby };

    std::function<void(Next)> onNext;

    void show(const godot::String& text, Next next);

    void _ready() override;

protected:
    static void _bind_methods() {}

private:
    void onNextPressed();

    godot::Label* text_ = nullptr; // these are owned by the scene tree
    godot::Button* nextButton_ = nullptr;
    Next next_ = Next::Nothing;
};

} // namespace haste
