#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

#include <string>
#include <vector>

namespace GameEngine::Sprite2D
{

/** One bone in a 2D skeletal hierarchy. Local +X runs along the bone from origin to tip. */
struct Bone2D
{
    std::string Name;
    int32 ParentIndex = -1; // -1 for root bone
    Mathematics::Vector2 LocalPosition{0.0f, 0.0f};
    float32 LocalRotation = 0.0f; // radians
    Mathematics::Vector2 LocalScale{1.0f, 1.0f};
    float32 Length = 1.0f;
};

/** Evaluated 2D affine world pose (2x3 matrix stored as origin + rotated/scaled X/Y axes). */
struct BoneWorldPose2D
{
    Mathematics::Vector2 Position{0.0f, 0.0f};
    float32 Rotation = 0.0f;
    Mathematics::Vector2 Scale{1.0f, 1.0f};
    Mathematics::Vector2 AxisX{1.0f, 0.0f};
    Mathematics::Vector2 AxisY{0.0f, 1.0f};
    Mathematics::Vector2 TipPosition{1.0f, 0.0f};

    Mathematics::Vector2 TransformPoint(const Mathematics::Vector2& localPoint) const;
    Mathematics::Vector2 InverseTransformPoint(const Mathematics::Vector2& worldPoint) const;
};

struct Skeleton2D
{
    std::vector<Bone2D> Bones;

    /** Returns true when parent indices are in bounds and form an acyclic hierarchy. */
    bool Validate(std::string* outError = nullptr) const;

    /** Evaluates world poses for every bone using topological order. */
    bool EvaluateWorldPoses(std::vector<BoneWorldPose2D>& outPoses) const;

    /** Convenience alias for EvaluateWorldPoses on a rest-pose skeleton. */
    std::vector<BoneWorldPose2D> ComputeBindPoses() const;

    int32 FindBoneIndex(const std::string& name) const;
};

} // namespace GameEngine::Sprite2D
