#pragma once

#include <cstdint>
#include <deque>
#include <future>
#include <unordered_map>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/texture2d.hpp>

namespace haste {

// Card pictures that the agent writes to a folder, one <catalog id>.png per card. They are loaded on a worker thread,
// one at a time, so no frame ever waits for the disk.
class CardImages {
public:
    static constexpr std::int32_t CardBackId = 0;

    void setFolder(const godot::String& folder) { folder_ = folder; }
    const godot::String& folder() const { return folder_; }

    // Null until the picture is loaded. The first request queues it for loading.
    godot::Ref<godot::Texture2D> find(std::int32_t catalogId);

    // Returns true when a new picture is ready to show. Loads at most one per frame.
    bool advance(double seconds);

    // Called at the start of a game: drops the cached pictures of earlier games once there are too many.
    void trim();

private:
    static constexpr double RetrySeconds = 0.05; // wait before retrying a picture the agent has not written yet
    static constexpr std::size_t ManyTextures = 200; // about 500 MB of video memory

    godot::String folder_;
    std::unordered_map<std::int32_t, godot::Ref<godot::Texture2D>> textures_; // null: requested but not loaded yet
    std::deque<std::int32_t> missing_;
    std::future<godot::Ref<godot::Image>> loading_; // loads missing_.front()
    double waitSeconds_ = 0;
};

} // namespace haste
