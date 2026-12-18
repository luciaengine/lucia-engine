#pragma once

#include <cstddef>

namespace GameEngine::TerrainECS
{

// One world-space interaction capsule for terrain grass: the std430 mirror of GrassInteractionVolume
// in grass_interaction_volumes.glsl. Coordinates are relative to the blade frame origin.
//   SegmentStartRadius: xyz segment start, w outer influence radius (metres)
//   SegmentEndStrength: xyz segment end, w bend strength
//   DirectionWeight:    xyz motion direction (horizontal components used), w directional share [0, 1]
struct alignas(16) GrassInteractionVolumeGPU
{
    float SegmentStartX = 0.0f;
    float SegmentStartY = 0.0f;
    float SegmentStartZ = 0.0f;
    float Radius = 0.0f;
    float SegmentEndX = 0.0f;
    float SegmentEndY = 0.0f;
    float SegmentEndZ = 0.0f;
    float Strength = 0.0f;
    float DirectionX = 0.0f;
    float DirectionY = 0.0f;
    float DirectionZ = 0.0f;
    float DirectionalWeight = 0.0f;
};
static_assert(sizeof(GrassInteractionVolumeGPU) == 48u);
static_assert(offsetof(GrassInteractionVolumeGPU, Radius) == 12u);
static_assert(offsetof(GrassInteractionVolumeGPU, Strength) == 28u);
static_assert(offsetof(GrassInteractionVolumeGPU, DirectionalWeight) == 44u);

} // namespace GameEngine::TerrainECS
