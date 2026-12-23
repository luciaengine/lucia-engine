#pragma once

#include "Types/Types.h"

#include <cstddef>

namespace GameEngine::Rendering
{

// One world-space interaction capsule for grass and mesh foliage: the std140/std430 mirror of
// GrassInteractionVolume in grass_interaction_volumes.glsl and the packed three-vec4 lane in
// LightUBO::uVegetationInteractions. Coordinates are relative to the consumer's frame origin.
//   SegmentStartRadius: xyz segment start, w outer influence radius (meters)
//   SegmentEndStrength: xyz segment end, w signed bend strength (>0 push, <0 spring-back overshoot)
//   DirectionWeight:    xz horizontal motion direction, y vertical crush/impact weight [0, 1],
//                       w directional share [0, 1] vs radial push
struct alignas(16) VegetationInteractionVolumeGPU
{
    float32 SegmentStartX = 0.0f;
    float32 SegmentStartY = 0.0f;
    float32 SegmentStartZ = 0.0f;
    float32 Radius = 0.0f;
    float32 SegmentEndX = 0.0f;
    float32 SegmentEndY = 0.0f;
    float32 SegmentEndZ = 0.0f;
    float32 Strength = 0.0f;
    float32 DirectionX = 0.0f;
    float32 DirectionY = 0.0f;
    float32 DirectionZ = 0.0f;
    float32 DirectionalWeight = 0.0f;
};
static_assert(sizeof(VegetationInteractionVolumeGPU) == 48u);
static_assert(offsetof(VegetationInteractionVolumeGPU, Radius) == 12u);
static_assert(offsetof(VegetationInteractionVolumeGPU, Strength) == 28u);
static_assert(offsetof(VegetationInteractionVolumeGPU, DirectionalWeight) == 44u);

// Cap on interaction capsules packed directly into ForwardLightUBO for mesh foliage and trees.
// TerrainGrass reads a larger SSBO ring (kMaxGrassInteractionVolumes).
inline constexpr uint32 kMaxForwardVegetationInteractions = 24u;

struct alignas(16) VegetationInteractionBlockGPU
{
    float32 Count[4]{}; // x = active count [0..kMaxForwardVegetationInteractions], yzw = reserved
    VegetationInteractionVolumeGPU Volumes[kMaxForwardVegetationInteractions]{};
};
static_assert(sizeof(VegetationInteractionBlockGPU) == 16u + kMaxForwardVegetationInteractions * 48u);
static_assert(offsetof(VegetationInteractionBlockGPU, Volumes) == 16u);

} // namespace GameEngine::Rendering
