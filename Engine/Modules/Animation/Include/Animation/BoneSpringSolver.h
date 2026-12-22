#pragma once

#include "Animation/AnimationPose.h"
#include "Animation/PoseUtilities.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Animation
{

/// Per-bone spring-damper configuration controlling secondary lag, external forces,
/// angular cone limits, and collider skin thickness.
struct BoneSpringConfig
{
    uint32_t BoneIndex = 0u;
    Mathematics::Vector3 TipOffset{0.0f, -0.25f, 0.0f};
    float Stiffness = 36.0f;
    float Damping = 8.0f;
    float Mass = 1.0f;
    float GravityScale = 1.0f;
    float WindScale = 1.0f;
    float MaxAngleRadians = 1.0472f;
    float CollisionRadius = 0.03f;
    float StretchLimit = 0.0f;
};

/// Sphere or capsule collision proxy evaluated against bone spring tips.
/// When AttachBoneIndex >= 0, PointA and PointB are interpreted in that bone's local space.
struct BoneSpringCollider
{
    enum class Shape : uint8_t
    {
        Sphere,
        Capsule,
    };

    Shape Type = Shape::Capsule;
    int32_t AttachBoneIndex = -1;
    Mathematics::Vector3 PointA{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 PointB{0.0f, 0.25f, 0.0f};
    float Radius = 0.1f;
};

/// Environment forces and integration safety parameters for BoneSpringSolver.
struct BoneSpringEnvironment
{
    Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
    Mathematics::Vector3 WindVelocity{0.0f, 0.0f, 0.0f};
    float MaxStepDeltaTime = 1.0f / 60.0f;
    uint32_t MaxSubsteps = 8u;
    float TeleportDistanceThreshold = 5.0f;
};

/// Persistent simulation state tracked per configured spring bone.
struct BoneSpringState
{
    Mathematics::Vector3 TipPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 TipVelocity{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 LastRootPosition{0.0f, 0.0f, 0.0f};
    bool Initialized = false;
};

/// Substepped mass-spring-damper solver for procedural secondary motion (hair, tails, cloth,
/// foliage attachments) operating directly on an AnimationPose with zero steady-state allocations.
class BoneSpringSolver
{
public:
    void Configure(std::span<const BoneSpringConfig> configs, std::span<const BoneSpringCollider> colliders = {});
    void SetColliders(std::span<const BoneSpringCollider> colliders);
    void Reset();

    void Solve(
        AnimationPose& pose,
        const std::vector<int32_t>& parentIndices,
        float deltaTime,
        const BoneSpringEnvironment& env,
        float blendWeight = 1.0f);

    const std::vector<BoneSpringState>& GetStates() const;
    const std::vector<BoneSpringConfig>& GetConfigs() const { return m_Configs; }
    const std::vector<BoneSpringCollider>& GetColliders() const { return m_Colliders; }
    uint32_t GetSpringCount() const;

private:
    struct ResolvedCollider
    {
        BoneSpringCollider::Shape Type = BoneSpringCollider::Shape::Sphere;
        Mathematics::Vector3 WorldA{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 WorldB{0.0f, 0.0f, 0.0f};
        float Radius = 0.0f;
    };

    void RebuildTraversalOrder(const std::vector<int32_t>& parentIndices, uint32_t boneCount);
    void ResolveColliders(const WorldSpacePose& worldPose);
    void SolveSingleSpring(
        uint32_t springIdx,
        const Mathematics::Vector3& bonePos,
        const Mathematics::Quaternion& animWorldRot,
        float dtSub,
        const BoneSpringEnvironment& env,
        Mathematics::Quaternion& outWorldRot);

    std::vector<BoneSpringConfig> m_Configs;
    std::vector<BoneSpringCollider> m_Colliders;
    std::vector<BoneSpringState> m_States;

    // Persistent scratch buffers sized once to avoid heap allocations during steady-state Solve calls.
    WorldSpacePose m_ScratchAnimWorld;
    WorldSpacePose m_ScratchSolvedWorld;
    std::vector<Mathematics::Vector3> m_ScratchWorldScales;
    std::vector<uint32_t> m_BoneOrder;
    std::vector<int32_t> m_BoneToSpring;
    std::vector<uint32_t> m_ScratchDepths;
    std::vector<Mathematics::Quaternion> m_FinalWorldRotations;
    std::vector<ResolvedCollider> m_ScratchResolvedColliders;
    uint32_t m_CachedBoneCount = 0u;
    bool m_TraversalDirty = true;
};

} // namespace GameEngine::Animation
