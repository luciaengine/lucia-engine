#pragma once

#include "Mathematics/Vector2.h"

#include <cstdint>

namespace GameEngine::Platform
{
enum class TouchPhase
{
    Began,
    Moved,
    Ended,
    Canceled,
};

struct TouchId
{
    std::uint64_t Device = 0;
    std::uint64_t Finger = 0;

    bool operator==(const TouchId&) const = default;
};

struct TouchEvent
{
    TouchId Id;
    TouchPhase Phase = TouchPhase::Began;
    /// Window-relative coordinates. The top left is (0, 0), the bottom right is (1, 1).
    Mathematics::Vector2 Position;
};
}
