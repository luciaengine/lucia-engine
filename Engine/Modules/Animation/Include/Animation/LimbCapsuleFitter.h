#pragma once

// Automatic bone-attached capsule fitting for skinned meshes.
// Adapted from RaySynapse (MIT, georgevibing/raysynapse commit d1572622bc64f60a27dc20725aca8b873c279552).

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine
{
namespace Animation
{

struct SkeletonData;

inline constexpr uint32 kMaxLimbCapsules = 16u;

// A capsule attached to one bone in that bone's local space.
struct FittedLimbCapsule
{
    uint32 BoneIndex = 0;
    Mathematics::Vector3 EndA;
    Mathematics::Vector3 EndB;
    float32 Radius = 0.0f;
};

// Vertex-attribute skinning influence boundary (four joint indices and weights per vertex).
struct SkinnedVertexInfluence
{
    uint32 BoneIndices[4]{0, 0, 0, 0};
    Mathematics::Vector4 Weights;
};

// A posed capsule in world space, tagged with the body id it belongs to.
struct WorldLimbCapsule
{
    Mathematics::Vector3 EndA;
    Mathematics::Vector3 EndB;
    float32 Radius = 0.0f;
    uint32 BodyId = 0;
};

// Fit up to maxCapsules (1..kMaxLimbCapsules) bone-attached capsules around a skinned mesh.
// Samples triangle surfaces uniformly onto a voxel grid, fits each bone's capsule via principal
// axis covariance, and merges adjacent bone groups with minimal shape loss.
bool FitLimbCapsules(
    const SkeletonData& skeleton,
    std::span<const Mathematics::Vector3> restPositions,
    std::span<const SkinnedVertexInfluence> influences,
    std::span<const uint32> triangleIndices,
    uint32 maxCapsules,
    std::vector<FittedLimbCapsule>& outLimbs,
    std::string* outError = nullptr);

// Transform fitted bone-local capsules into world space for one posed character.
bool AppendPosedLimbCapsules(
    std::span<const FittedLimbCapsule> limbs,
    std::span<const Mathematics::Matrix4x4> boneWorldMatrices,
    const Mathematics::Matrix4x4& modelMatrix,
    uint32 bodyId,
    std::vector<WorldLimbCapsule>& outCapsules);

} // namespace Animation
} // namespace GameEngine
