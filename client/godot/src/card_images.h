#pragma once

#include <cstdint>
#include <deque>
#include <future>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <unordered_map>

namespace haste {

// The pictures the agent leaves in a folder, one <catalog id>.png for each card. They are read on another thread, one at a
// time, so no frame ever waits for the disk.
class CardImages {
public:
    static constexpr std::int32_t CardBackId = 0;

    void setFolder(const godot::String& folder) { folder_ = folder; }
    const godot::String& folder() const { return folder_; }

    // Null until it is loaded; asking is what makes it load.
    godot::Ref<godot::Texture2D> find(std::int32_t catalogId);

    // True when a new picture can be shown. At most one for each frame.
    bool advance(double seconds);

    // For the start of a game: forgets the cards of the old ones, when they have become many.
    void trim();

private:
    static constexpr double RetrySeconds = 0.05; // after a picture the agent has not made yet
    static constexpr std::size_t ManyTextures = 200; // about 500 MB of video memory

    godot::String folder_;
    std::unordered_map<std::int32_t, godot::Ref<godot::Texture2D>> textures_; // null: asked for, not loaded yet
    std::deque<std::int32_t> missing_;
    std::future<godot::Ref<godot::Image>> loading_; // of missing_.front()
    double waitSeconds_ = 0;
};

} // namespace haste
