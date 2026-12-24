#pragma once

#include "Mathematics/Vector2.h"
#include "Sprite2D/Skeleton2D.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine::Sprite2D
{

struct TwoBoneIK2DResult
{
    bool Solved = false;
    bool ReachedTarget = false;
    float32 RootLocalRotation = 0.0f;
    float32 MidLocalRotation = 0.0f;
    float32 ResidualDistance = 0.0f;
};

struct Fabrik2DConstraint
{
    float32 MinLocalRotation = -3.14159265f;
    float32 MaxLocalRotation = 3.14159265f;
    bool Enabled = false;
};

struct Fabrik2DResult
{
    bool Solved = false;
    bool ReachedTarget = false;
    uint32 Iterations = 0;
    float32 ResidualDistance = 0.0f;
};

/**
 * @brief Exact analytic law-of-cosines 2-bone 2D IK solver.
 * Writes updated local rotations into `rootBone` and `midBone`.
 */
TwoBoneIK2DResult SolveTwoBoneIK2D(Skeleton2D& skeleton,
                                   int32 rootBone,
                                   int32 midBone,
                                   int32 tipBone,
                                   const Mathematics::Vector2& targetWorld,
                                   float32 bendSign = 1.0f,
                                   float32 weight = 1.0f);

/**
 * @brief Iterative FABRIK 2D IK solver over an ordered parent-to-child chain.
 * Optional per-bone local rotation limits are enforced after solving each pass.
 */
Fabrik2DResult SolveFabrik2D(Skeleton2D& skeleton,
                             std::span<const int32> chainBones,
                             const Mathematics::Vector2& targetWorld,
                             std::span<const Fabrik2DConstraint> constraints = {},
                             uint32 maxIterations = 16,
                             float32 tolerance = 1e-3f);

} // namespace GameEngine::Sprite2D
