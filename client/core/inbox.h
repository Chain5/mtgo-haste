#pragma once

#include <cstdint>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace haste {

// Hands the bytes of the pipe thread to the drawing thread, which never waits for the pipe: the lock is held only to
// append or to swap.
class Inbox {
public:
    struct Content {
        bool isNewConnection = false; // the bytes start a new stream: what came before is void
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
