#include "cards/card_images.h"

#include <chrono>

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image_texture.hpp>

namespace haste {

namespace {

godot::Ref<godot::Image> load(const godot::String& path) {
    if (!godot::FileAccess::file_exists(path)) {
        return {};
    }
    godot::Ref<godot::Image> image = godot::Image::load_from_file(path);
    if (image.is_valid()) {
        image->generate_mipmaps(); // A card on the table is drawn about four times smaller than its picture.
    }
    return image;
}

} // namespace

godot::Ref<godot::Texture2D> CardImages::find(std::int32_t catalogId) {
    const auto [texture, isNew] = textures_.try_emplace(catalogId);
    if (isNew) {
        missing_.push_back(catalogId);
    }
    return texture->second;
}

bool CardImages::advance(double seconds) {
    waitSeconds_ -= seconds;
    if (!loading_.valid()) {
        if (!missing_.empty() && waitSeconds_ <= 0) {
            loading_ = std::async(std::launch::async, load, folder_.path_join(godot::itos(missing_.front()) + ".png"));
        }
        return false;
    }
    if (loading_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return false;
    }

    const godot::Ref<godot::Image> image = loading_.get();
    const std::int32_t catalogId = missing_.front();
    missing_.pop_front();
    if (image.is_null()) {
        missing_.push_back(catalogId); // Retry it after the others.
        waitSeconds_ = RetrySeconds;
        return false;
    }
    textures_[catalogId] = godot::ImageTexture::create_from_image(image);
    return true;
}

void CardImages::trim() {
    if (textures_.size() > ManyTextures && !loading_.valid()) {
        textures_.clear();
        missing_.clear();
    }
}

} // namespace haste
