#pragma once

#include "Animation/Skeleton/SkeletonData.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Animation
{

enum class ProceduralBoneRole : uint8
{
    None = 0,
    Spine,
    Neck,
    Head,
    Eye,
    Tail,
    Ear,
    Wing,
    SkirtOrCape,
    Weapon,
};

struct ProceduralTrailingChain
{
    ProceduralBoneRole Role = ProceduralBoneRole::None;
    std::vector<uint32> Bones;
};

/// Zero-authoring procedural animation profile inferred directly from skeleton
/// hierarchy topology and bone naming tokens.
struct ProceduralRigProfile
{
    std::vector<uint32> SpineChain;
    uint32 NeckBone = UINT32_MAX;
    uint32 HeadBone = UINT32_MAX;
    std::vector<uint32> EyeBones;
    std::vector<ProceduralTrailingChain> TrailingChains;
};

/// Infer spine, neck, head, eyes, and trailing secondary-motion chains without
/// per-creature authored metadata.
ProceduralRigProfile InferProceduralRigProfile(const SkeletonData& skeleton);

struct ProceduralLifeInput
{
    float DeltaTime = 0.0f;
    Mathematics::Vector3 WorldVelocity{};
    float YawAngularVelocityRad = 0.0f;
    bool Airborne = false;
    Mathematics::Vector3 GazeTargetLocal{};
    bool HasGazeTarget = false;
    uint32 EntitySeed = 0u;
};

struct ProceduralBoneOffset
{
    uint32 BoneIndex = UINT32_MAX;
    /// Additive local Euler offset in radians (pitch=X, yaw=Y, roll=Z).
    Mathematics::Vector3 EulerOffsetRad{};
};

/// Evaluates lightweight breathing, turn banking, acceleration pitch, gaze/blink,
/// directional hit recoil, and damped trailing-chain swing on top of clip poses.
class ProceduralSecondaryMotionSolver
{
public:
    void ApplyStrikeImpulse(const Mathematics::Vector3& localHitDirection, float strength);
    void Reset();

    std::vector<ProceduralBoneOffset> Update(
        const ProceduralRigProfile& profile,
        const ProceduralLifeInput& input);

    float BlinkWeight() const noexcept { return m_BlinkWeight; }

private:
    struct TrailingChainState
    {
        float SwingYaw = 0.0f;
        float SwingYawVel = 0.0f;
        float SwingPitch = 0.0f;
        float SwingPitchVel = 0.0f;
    };

    float m_BreathPhase = 0.0f;
    float m_BlinkTimer = 2.5f;
    float m_BlinkWeight = 0.0f;
    float m_TurnLean = 0.0f;
    float m_AccelPitch = 0.0f;
    float m_PrevSpeed = 0.0f;
    Mathematics::Vector3 m_RecoilEuler{};
    Mathematics::Vector3 m_RecoilVel{};
    std::vector<TrailingChainState> m_ChainStates;
    bool m_HasPrevSpeed = false;
};

} // namespace GameEngine::Animation
