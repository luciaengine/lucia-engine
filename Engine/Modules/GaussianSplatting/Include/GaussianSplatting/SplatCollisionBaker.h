#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::GaussianSplatting
{

struct SplatCollisionBakeConfig
{
    float32 CellSizeMeters = 0.25f;
    float32 MinOpacity = 0.25f;
    float32 MaxStepHeightMeters = 0.45f;
    float32 WallMinHeightAboveGround = 0.35f;
    float32 WallMaxHeightAboveGround = 2.0f;
    float32 PaddingMeters = 1.0f;
    Mathematics::Vector3 SeedPosition{0.0f, 0.0f, 0.0f};
    bool UseExplicitSeed = false;
    bool TreatNonWalkableAsWall = true;
    uint32 MaxResolution = 512u;
    float32 MaxWallDistanceMeters = 8.0f;
};

struct SplatCollisionField
{
    Mathematics::Vector2 OriginXZ{0.0f, 0.0f};
    float32 CellSizeMeters = 0.25f;
    uint32 Width = 0u;
    uint32 Height = 0u;
    /// Flood-filled ground height per cell (nearest walkable height propagated into void cells for smooth queries).
    std::vector<float32> GroundHeight;
    /// 1 where geometry occupies body clearance height above local ground.
    std::vector<uint8> WallMask;
    /// 1 where cell is reachable via ground flood fill from the seed.
    std::vector<uint8> WalkableMask;
    /// Signed 2D Euclidean distance to walls in meters (positive in open space, negative inside walls).
    std::vector<float32> WallDistance;
    uint32 WalkableCellCount = 0u;
    uint32 WallCellCount = 0u;

    bool Valid() const
    {
        const size_t expected = static_cast<size_t>(Width) * static_cast<size_t>(Height);
        return expected > 0u &&
               CellSizeMeters > 0.0f &&
               GroundHeight.size() == expected &&
               WallMask.size() == expected &&
               WalkableMask.size() == expected &&
               WallDistance.size() == expected;
    }

    bool IsWalkable(int32 cx, int32 cz) const;
    bool IsWall(int32 cx, int32 cz) const;

    /// Bilinearly samples the ground heightfield at world XZ; returns false if outside valid bounds or no walkable cells exist.
    bool SampleGroundHeight(const Mathematics::Vector2& worldXZ, float32& outHeight) const;

    /// Evaluates C2-continuous uniform cubic B-spline signed distance to the nearest wall (meters).
    float32 SampleWallDistanceBSpline(const Mathematics::Vector2& worldXZ) const;

    /// Evaluates the analytic gradient of the uniform cubic B-spline wall distance field.
    Mathematics::Vector2 SampleWallGradientBSpline(const Mathematics::Vector2& worldXZ) const;
};

struct SplatCollisionBody
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    float32 Radius = 0.35f;
    float32 StepHeight = 0.45f;
};

struct SplatCollisionMoveResult
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector2 AppliedDisplacementXZ{0.0f, 0.0f};
    Mathematics::Vector2 WallNormalXZ{0.0f, 0.0f};
    float32 WallPenetration = 0.0f;
    bool HitWall = false;
    bool Grounded = false;
};

/// Bakes a SplatCloud into a flood-filled walkable ground heightfield and 2D wall signed distance grid.
SplatCollisionField BakeSplatCollisionField(const SplatCloud& cloud,
                                            const SplatCollisionBakeConfig& config = {});

/// Resolves horizontal movement of a circular walking body against the B-spline wall SDF with sliding response.
SplatCollisionMoveResult ResolveSlidingBodyCollision(const SplatCollisionField& field,
                                                     const SplatCollisionBody& body,
                                                     const Mathematics::Vector2& desiredDeltaXZ,
                                                     uint32 maxIterations = 4u);

} // namespace GameEngine::GaussianSplatting
