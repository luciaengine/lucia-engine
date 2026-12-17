#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::Components
{

// ECS component that provisions a Voronoi-fractured destructible geometry collection
// and spawns dynamic debris bodies on radial blast triggers across Jolt and Box3D backends.
struct DestructibleGeometryCollection
{
    float32 boundsX = 1.0f;
    float32 boundsY = 1.0f;
    float32 boundsZ = 1.0f;
    uint32 seedCount = 8u;
    uint32 randomSeed = 1337u;
    float32 density = 2400.0f;
    float32 baseDamageThreshold = 50.0f;
    float32 bondStrengthPerArea = 200.0f;
    bool anchorBottomPieces = false;
    float32 anchorBandHeight = 0.08f;

    // One-shot blast trigger consumed by PhysicsAdvancedSyncSystem on the next simulation tick.
    bool triggerBlast = false;
    Mathematics::Vector3 blastLocalOffset{0.0f, 0.0f, 0.0f};
    float32 blastRadius = 1.5f;
    float32 blastStrain = 250.0f;
    float32 blastImpulse = 150.0f;

    uint32 totalPieceCount = 0u;
    uint32 intactPieceCount = 0u;
    uint32 detachedPieceCount = 0u;

    bool initialized = false;
    std::uint64_t runtimeId = 0u; // @ge-hidden
    std::uint64_t worldGeneration = 0u; // @ge-hidden
};

} // namespace GameEngine::Components
