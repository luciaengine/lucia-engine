#pragma once

// Ground-grid body shade capsule packing and analytical occlusion evaluation.
// Adapted from RaySynapse (MIT, georgevibing/raysynapse commit d1572622bc64f60a27dc20725aca8b873c279552).

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

inline constexpr uint32 kBodyShadeMaxBodies = 64u;
inline constexpr uint32 kBodyShadeMaxCapsulesPerBody = 16u;

struct BodyShadeCapsule
{
    Mathematics::Vector3 EndA;
    Mathematics::Vector3 EndB;
    float32 Radius = 0.1f;
    uint32 BodyId = 0;
};

struct BodyShadeGridConfig
{
    float32 MaxReachMeters = 2.5f;
    float32 CellSizeMeters = 1.0f;
    float32 Strength = 0.75f;
    uint32 MaxGridAxisCells = 64u;
};

// Packed GPU buffer layout (matches Shaders/Includes/body_shade.glsl):
//   Header (16 uint words):
//     [0] bodyCount, [1] strideWords, [2] gridWidth, [3] gridHeight,
//     [4] originX (f32), [5] gridOffsetWords, [6] strength (f32), [7] invReach (f32),
//     [8] originZ (f32), [9] invCellSize (f32), [10] capsulesOffsetWords, [11] capsuleCount,
//     [12..15] reserved (0)
//   Bodies (bodyCount * 16 words):
//     [0..2] endA, [3] tightRadius, [4..6] endB, [7] thickRadius,
//     [8] firstCapsuleWord, [9] endCapsuleWord, [10] farStart, [11] farInvSpan,
//     [12] bodyId, [13..15] reserved (0)
//   Capsules (capsuleCount * 8 words):
//     [0..2] endA, [3] radius, [4..6] endB, [7] bodyId
//   Grid (gridWidth * gridHeight * strideWords words): bitmask of bodies covering each XZ cell.
struct BodyShadeGridData
{
    std::vector<uint32> Words;
    uint32 BodyCount = 0;
    uint32 CapsuleCount = 0;
    uint32 GridWidth = 0;
    uint32 GridHeight = 0;
    uint32 BitmaskStrideWords = 0;
    float32 OriginX = 0.0f;
    float32 OriginZ = 0.0f;
    float32 InvCellSize = 1.0f;
    float32 ReachMeters = 2.5f;
    float32 Strength = 0.75f;
};

// Pack world-space capsules (grouped by contiguous BodyId runs) into a compact XZ lookup grid.
// Bodies beyond kBodyShadeMaxBodies and capsules past kBodyShadeMaxCapsulesPerBody are omitted.
BodyShadeGridData BuildBodyShadeGrid(
    std::span<const BodyShadeCapsule> capsules,
    const BodyShadeGridConfig& config = {});

// Evaluate analytical soft sky/ground occlusion at worldPos (1 = unoccluded, 0 = fully occluded).
// Mirrors Shaders/Includes/body_shade.glsl.
float32 EvaluateBodyShadeCpu(
    const BodyShadeGridData& grid,
    const Mathematics::Vector3& worldPos,
    const Mathematics::Vector3& worldNormal,
    uint32 excludeBodyId = UINT32_MAX);

} // namespace Rendering
} // namespace GameEngine
