#pragma once

#include "TerrainECS/GrassInteractionVolumeGPU.h"
#include "Types/Types.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::TerrainGrass
{

// Bounded interaction list and its response: the CPU mirror of grass_interaction_volumes.glsl.
inline constexpr uint32 kMaxGrassInteractionVolumes = 32u;
inline constexpr float32 kGrassInteractionMaxLean = 1.25f;

// Physics-derived proxy tuning. Reach is the falloff beyond the proxy's own radius; speed blends the
// bend from a stationary part around the proxy to a directional sweep along its motion.
inline constexpr float32 kGrassInteractionReachMeters = 0.9f;
inline constexpr float32 kGrassInteractionStationaryStrength = 0.45f;
inline constexpr float32 kGrassInteractionMovingStrength = 1.2f;
inline constexpr float32 kGrassInteractionFullSpeedMps = 5.5f;
inline constexpr float32 kGrassInteractionMaxDirectionalShare = 0.8f;

struct GrassInteractionLean
{
    float32 X = 0.0f;
    float32 Z = 0.0f;
};

inline GrassInteractionLean GrassAccumulateInteraction(GrassInteractionLean lean,
                                                       const TerrainECS::GrassInteractionVolumeGPU& volume,
                                                       float32 positionX, float32 positionY, float32 positionZ)
{
    const float32 radius = volume.Radius;
    const float32 strength = volume.Strength;
    if (radius <= 0.0f || strength <= 0.0f)
        return lean;

    const float32 axisX = volume.SegmentEndX - volume.SegmentStartX;
    const float32 axisY = volume.SegmentEndY - volume.SegmentStartY;
    const float32 axisZ = volume.SegmentEndZ - volume.SegmentStartZ;
    const float32 axisLengthSq = axisX * axisX + axisY * axisY + axisZ * axisZ;
    const float32 fromStartX = positionX - volume.SegmentStartX;
    const float32 fromStartY = positionY - volume.SegmentStartY;
    const float32 fromStartZ = positionZ - volume.SegmentStartZ;
    const float32 along = axisLengthSq > 0.0f
        ? Math::Clamp01((fromStartX * axisX + fromStartY * axisY + fromStartZ * axisZ) / axisLengthSq)
        : 0.0f;
    const float32 deltaX = fromStartX - axisX * along;
    const float32 deltaY = fromStartY - axisY * along;
    const float32 deltaZ = fromStartZ - axisZ * along;
    const float32 distance = std::sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
    if (distance >= radius)
        return lean;

    const float32 radialLength = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);
    const float32 radialX = radialLength > 0.0001f ? deltaX / radialLength : 0.0f;
    const float32 radialZ = radialLength > 0.0001f ? deltaZ / radialLength : 0.0f;
    const float32 motionLength = std::sqrt(volume.DirectionX * volume.DirectionX + volume.DirectionZ * volume.DirectionZ);
    const float32 motionX = motionLength > 0.0001f ? volume.DirectionX / motionLength : 0.0f;
    const float32 motionZ = motionLength > 0.0001f ? volume.DirectionZ / motionLength : 0.0f;
    const float32 share = Math::Clamp01(volume.DirectionalWeight);
    const float32 directionX = radialX * (1.0f - share) + motionX * share;
    const float32 directionZ = radialZ * (1.0f - share) + motionZ * share;
    const float32 directionLength = std::sqrt(directionX * directionX + directionZ * directionZ);
    if (directionLength <= 0.0001f)
        return lean;

    const float32 weight = 1.0f - Math::SmoothStep(0.0f, radius, distance);
    const float32 scale = strength * weight / directionLength;
    lean.X += directionX * scale;
    lean.Z += directionZ * scale;
    return lean;
}

inline GrassInteractionLean GrassClampInteractionLean(GrassInteractionLean lean)
{
    const float32 length = std::sqrt(lean.X * lean.X + lean.Z * lean.Z);
    if (length <= kGrassInteractionMaxLean)
        return lean;
    const float32 scale = kGrassInteractionMaxLean / length;
    return GrassInteractionLean{lean.X * scale, lean.Z * scale};
}

} // namespace GameEngine::TerrainGrass
