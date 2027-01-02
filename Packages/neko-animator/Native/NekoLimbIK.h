#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <array>
#include <cstdint>

namespace GameEngine::NekoAnimator
{

/// Supported 2-bone limb chains for analytical IK and world-space pinning.
enum class NekoLimbId : std::uint8_t
{
    LeftArm = 0,
    RightArm = 1,
    LeftLeg = 2,
    RightLeg = 3,
    Count = 4,
};

const char* NekoLimbIdToString(NekoLimbId limb);

/// Input geometry for an analytical 2-bone limb IK solve (world or character space, meters).
struct NekoTwoBoneIKInput
{
    Mathematics::Vector3 RootPos{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 MidPos{0.0f, -0.45f, 0.0f};
    Mathematics::Vector3 EndPos{0.0f, -0.90f, 0.0f};
    Mathematics::Vector3 TargetPos{0.0f, -0.80f, 0.25f};
    Mathematics::Vector3 PoleWorldPos{0.0f, -0.45f, 0.60f};
    float UpperLength = 0.45f;
    float LowerLength = 0.45f;
    float BlendWeight = 1.0f;
};

/// Output delta rotations and solved joint positions from SolveTwoBoneIK.
struct NekoTwoBoneIKResult
{
    Mathematics::Quaternion UpperDeltaWorld{};
    Mathematics::Quaternion LowerDeltaWorld{};
    Mathematics::Vector3 MidSolvedPos{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 EndSolvedPos{0.0f, 0.0f, 0.0f};
    float ReachErrorMeters = 0.0f;
    bool ClampedToMaxReach = false;
};

/// Analytical law-of-cosines 2-bone IK solver with pole-vector plane alignment.
NekoTwoBoneIKResult SolveTwoBoneIK(const NekoTwoBoneIKInput& input);

/// Per-limb IK and world-space spatial pin tracking state preventing foot or hand sliding.
struct NekoLimbPinState
{
    bool IkEnabled = true;
    bool Pinned = false;
    bool AnchorInitialized = false;
    bool LockRotation = false;
    bool RotationAnchorInitialized = false;
    bool Missed = false;
    std::int32_t EaseFrames = 6;
    Mathematics::Vector3 WorldAnchor{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion WorldRotationAnchor{};
    float BlendWeight = 0.0f;
    float LastReachErrorMeters = 0.0f;
};

/// Manages per-limb IK enablement, pin/unpin latching, rotation lock, ease frames, and missed status.
class NekoLimbPinController
{
  public:
    void Reset();
    void SetIkEnabled(NekoLimbId limb, bool enabled);
    void SetPinRequested(NekoLimbId limb, bool pinned);
    void SetLockRotation(NekoLimbId limb, bool lockRotation);
    void SetEaseFrames(NekoLimbId limb, int easeFrames);
    void SetPinAnchor(NekoLimbId limb, const Mathematics::Vector3& worldAnchor);
    void SetPinRotationAnchor(NekoLimbId limb, const Mathematics::Quaternion& worldRotAnchor);
    void ClearPinAnchor(NekoLimbId limb);
    void RemovePin(NekoLimbId limb);
    void SetLimbMissed(NekoLimbId limb, bool missed, float reachErrorMeters);

    /// Updates blend weights and latches world anchors on newly pinned limbs.
    void Update(float deltaSeconds,
                float blendRateHz,
                const std::array<Mathematics::Vector3, 4>& currentEndEffectorsWorld);

    /// Updates blend weights using EaseFrames/FPS and latches both position and rotation anchors.
    void UpdateWithRotations(float deltaSeconds,
                             float fps,
                             float fallbackBlendRateHz,
                             const std::array<Mathematics::Vector3, 4>& currentEndEffectorsWorld,
                             const std::array<Mathematics::Quaternion, 4>& currentEndRotationsWorld);

    const NekoLimbPinState& GetState(NekoLimbId limb) const;

    /// Returns the blended world target for `limb` when IK is enabled and active.
    bool ResolveTarget(NekoLimbId limb,
                       const Mathematics::Vector3& animatedEndWorld,
                       const Mathematics::Vector3& offsetWorld,
                       Mathematics::Vector3& outTargetWorld,
                       float& outWeight) const;

    /// Returns the locked world orientation target when LockRotation is enabled on an active pin.
    bool ResolveRotationTarget(NekoLimbId limb,
                               Mathematics::Quaternion& outTargetWorldRot,
                               float& outWeight) const;

  private:
    std::array<NekoLimbPinState, 4> m_Limbs{};
};

} // namespace GameEngine::NekoAnimator
