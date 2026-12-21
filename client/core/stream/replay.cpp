#include "core/stream/replay.h"

#include <algorithm>
#include <utility>

namespace haste {

const Haste::Protocol::Envelope* Replay::next() {
    if (waiting_ == nullptr) {
        waiting_ = frameReader_.next();
    }
    if (waiting_ == nullptr) {
        return nullptr;
    }

    if (const Haste::Protocol::Update* update = waiting_->message_as_Update()) {
        const double pauseMs = std::clamp(static_cast<double>(update->elapsed_ms()) - lastElapsedMs_, 0.0, MaxPauseMs);
        if (waitedMs_ < pauseMs) {
            return nullptr;
        }
        waitedMs_ -= pauseMs;
        lastElapsedMs_ = update->elapsed_ms();
    }
    return std::exchange(waiting_, nullptr);
}

} // namespace haste
