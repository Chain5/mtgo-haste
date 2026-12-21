#pragma once

#include <cstdint>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace haste {

// Passes bytes from the pipe thread to the rendering thread. The rendering thread never waits for the pipe: the lock is
// held only to append or to swap.
class Inbox {
public:
    struct Content {
        bool isNewConnection = false; // the bytes start a new stream: discard everything received before
        std::vector<std::uint8_t> bytes;
    };

    void startConnection() {
        const std::lock_guard lock(mutex_);
        content_ = {true, {}};
    }

    void append(std::span<const std::uint8_t> bytes) {
        const std::lock_guard lock(mutex_);
        content_.bytes.insert(content_.bytes.end(), bytes.begin(), bytes.end());
    }

    Content take() {
        const std::lock_guard lock(mutex_);
        return std::exchange(content_, {});
    }

private:
    std::mutex mutex_;
    Content content_;
};

} // namespace haste
