#pragma once

#include <cstdint>
#include <span>

#include "core/frame_reader.h"

namespace haste {

// Plays a .frames file recorded by the agent, at the pace of the game. Long pauses are cut short.
class Replay {
public:
    static constexpr double MaxPauseMs = 1500;

    explicit Replay(std::span<const std::uint8_t> frames) { frameReader_.append(frames); }

    void advance(double milliseconds) { waitedMs_ += milliseconds; }

    // The next message whose time has come, or nullptr. Valid until the next call.
    const Haste::Protocol::Envelope* next();

private:
    FrameReader frameReader_;
    const Haste::Protocol::Envelope* waiting_ = nullptr;
    double waitedMs_ = 0;
    std::uint32_t lastElapsedMs_ = 0;
};

} // namespace haste
