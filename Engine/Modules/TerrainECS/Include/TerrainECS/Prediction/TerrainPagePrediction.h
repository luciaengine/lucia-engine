#pragma once

#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace GameEngine::TerrainECS
{

/// Tracks a single view's previous frame. A missing view or teleport starts a new trajectory.
class TerrainPagePrediction
{
public:
    void Reset() { m_PreviousEye.reset(); }

    /// Predict a point on the horizontal path, bounded in world meters.
    std::optional<Mathematics::WorldPosition> Advance(
        const std::optional<Mathematics::WorldPosition>& current, float32 deltaSeconds, bool teleport)
    {
        constexpr float32 kHorizonSeconds = 0.5f;
        constexpr float32 kMaxReachMeters = 256.0f;
        constexpr float32 kMaxTravelPerFrameMeters = 64.0f;
        const auto previous = m_PreviousEye;
        m_PreviousEye = current;
        if (teleport || !previous || !current || !(deltaSeconds > 0) || !std::isfinite(deltaSeconds))
            return {};

        auto movement = *current - *previous;
        movement.y = 0;
        const float32 distance = movement.Length();
        if (!(distance > 0 && distance <= kMaxTravelPerFrameMeters))
            return {};

        const float32 reach = std::min(kMaxReachMeters, distance * (kHorizonSeconds / deltaSeconds));
        return *current + movement.Normalize() * reach;
    }

private:
    std::optional<Mathematics::WorldPosition> m_PreviousEye;
};

} // namespace GameEngine::TerrainECS
