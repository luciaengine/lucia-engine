#include "NekoLimbIK.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::NekoAnimator
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kPi = std::numbers::pi_v<float>;

bool IsFiniteVec(const Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool IsFiniteQuat(const Quaternion& q)
{
    const glm::quat& g = q.GetGLM();
    return std::isfinite(g.w) && std::isfinite(g.x) && std::isfinite(g.y) && std::isfinite(g.z);
}

Quaternion FromTo(const Vector3& fromRaw, const Vector3& toRaw)
{
    const Vector3 from = fromRaw.NormalizeOrZero();
    const Vector3 to = toRaw.NormalizeOrZero();
    if (from.LengthSquared() < 1e-8f || to.LengthSquared() < 1e-8f)
        return Quaternion::Identity();
    const float dot = std::clamp(Vector3::Dot(from, to), -1.0f, 1.0f);
    if (dot > 0.99999f)
        return Quaternion::Identity();
    if (dot < -0.99999f)
    {
        Vector3 axis = Vector3::Cross(Vector3(1.0f, 0.0f, 0.0f), from);
        if (axis.LengthSquared() < 1e-6f)
            axis = Vector3::Cross(Vector3(0.0f, 0.0f, 1.0f), from);
        return Quaternion::FromAxisAngle(axis.NormalizeOrZero(), kPi);
    }
    return Quaternion::FromAxisAngle(Vector3::Cross(from, to).NormalizeOrZero(), std::acos(dot)).Normalized();
}

} // namespace

const char* NekoLimbIdToString(NekoLimbId limb)
{
    switch (limb)
    {
    case NekoLimbId::LeftArm: return "LeftArm";
    case NekoLimbId::RightArm: return "RightArm";
    case NekoLimbId::LeftLeg: return "LeftLeg";
    case NekoLimbId::RightLeg: return "RightLeg";
    case NekoLimbId::Count: break;
    }
    return "Unknown";
}

NekoTwoBoneIKResult SolveTwoBoneIK(const NekoTwoBoneIKInput& input)
{
    NekoTwoBoneIKResult out;
    out.MidSolvedPos = input.MidPos;
    out.EndSolvedPos = input.EndPos;

    const float weight = std::isfinite(input.BlendWeight) ? Math::Clamp01(input.BlendWeight) : 0.0f;
    if (weight <= 1e-6f || !IsFiniteVec(input.RootPos) || !IsFiniteVec(input.TargetPos))
        return out;

    const float len1 = std::max(1e-4f, (std::isfinite(input.UpperLength) && input.UpperLength > 0.0f)
                                           ? input.UpperLength
                                           : (input.MidPos - input.RootPos).Length());
    const float len2 = std::max(1e-4f, (std::isfinite(input.LowerLength) && input.LowerLength > 0.0f)
                                           ? input.LowerLength
                                           : (input.EndPos - input.MidPos).Length());

    const Vector3 desiredTarget{
        Math::Lerp(input.EndPos.x, input.TargetPos.x, weight),
        Math::Lerp(input.EndPos.y, input.TargetPos.y, weight),
        Math::Lerp(input.EndPos.z, input.TargetPos.z, weight),
    };

    const Vector3 toTarget = desiredTarget - input.RootPos;
    const float rawDist = toTarget.Length();
    const float minReach = std::abs(len1 - len2) + 1e-4f;
    const float maxReach = (len1 + len2) - 1e-4f;
    out.ClampedToMaxReach = rawDist > maxReach;
    const float dist = std::clamp(rawDist, minReach, maxReach);

    Vector3 dir = (rawDist > 1e-6f) ? (toTarget / rawDist) : (input.EndPos - input.RootPos).NormalizeOrZero();
    if (dir.LengthSquared() < 1e-8f)
        dir = Vector3(0.0f, -1.0f, 0.0f);

    // Pole plane perpendicular to root->target axis.
    Vector3 poleVec = (IsFiniteVec(input.PoleWorldPos) ? input.PoleWorldPos : input.MidPos) - input.RootPos;
    Vector3 bendDir = poleVec - dir * Vector3::Dot(poleVec, dir);
    if (bendDir.LengthSquared() < 1e-6f)
    {
        Vector3 midVec = input.MidPos - input.RootPos;
        bendDir = midVec - dir * Vector3::Dot(midVec, dir);
    }
    if (bendDir.LengthSquared() < 1e-6f)
        bendDir = Vector3::Cross(dir, Vector3(1.0f, 0.0f, 0.0f));
    if (bendDir.LengthSquared() < 1e-6f)
        bendDir = Vector3::Cross(dir, Vector3(0.0f, 0.0f, 1.0f));
    bendDir = bendDir.NormalizeOrZero();

    // Exact law of cosines for shoulder/hip angle in the pole plane.
    const float cosAlpha = std::clamp((len1 * len1 + dist * dist - len2 * len2) / (2.0f * len1 * dist), -1.0f, 1.0f);
    const float sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));
    const Vector3 upperDir = (dir * cosAlpha + bendDir * sinAlpha).NormalizeOrZero();

    out.MidSolvedPos = input.RootPos + upperDir * len1;
    const Vector3 lowerDir = (input.RootPos + dir * dist - out.MidSolvedPos).NormalizeOrZero();
    out.EndSolvedPos = out.MidSolvedPos + lowerDir * len2;
    out.ReachErrorMeters = (out.EndSolvedPos - desiredTarget).Length();

    const Vector3 curUpper = (input.MidPos - input.RootPos).NormalizeOrZero();
    const Vector3 curLower = (input.EndPos - input.MidPos).NormalizeOrZero();
    out.UpperDeltaWorld = FromTo(curUpper, upperDir);
    const Vector3 rotatedLower = out.UpperDeltaWorld.Rotate(curLower);
    out.LowerDeltaWorld = FromTo(rotatedLower, lowerDir);
    return out;
}

void NekoLimbPinController::Reset()
{
    m_Limbs = {};
}

void NekoLimbPinController::SetIkEnabled(NekoLimbId limb, bool enabled)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    m_Limbs[idx].IkEnabled = enabled;
    if (!enabled)
    {
        m_Limbs[idx].Missed = false;
        m_Limbs[idx].LastReachErrorMeters = 0.0f;
    }
}

void NekoLimbPinController::SetPinRequested(NekoLimbId limb, bool pinned)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    if (m_Limbs[idx].Pinned && !pinned)
    {
        // Keep anchors initialized while BlendWeight decays smoothly to 0.
        m_Limbs[idx].Pinned = false;
    }
    else if (!m_Limbs[idx].Pinned && pinned)
    {
        m_Limbs[idx].Pinned = true;
        m_Limbs[idx].AnchorInitialized = false;
        m_Limbs[idx].RotationAnchorInitialized = false;
    }
}

void NekoLimbPinController::SetLockRotation(NekoLimbId limb, bool lockRotation)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    if (m_Limbs[idx].LockRotation != lockRotation)
    {
        m_Limbs[idx].LockRotation = lockRotation;
        if (lockRotation)
            m_Limbs[idx].RotationAnchorInitialized = false;
    }
}

void NekoLimbPinController::SetEaseFrames(NekoLimbId limb, int easeFrames)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    m_Limbs[idx].EaseFrames = std::clamp(easeFrames, 0, 60);
}

void NekoLimbPinController::SetPinAnchor(NekoLimbId limb, const Vector3& worldAnchor)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size() || !IsFiniteVec(worldAnchor))
        return;
    m_Limbs[idx].WorldAnchor = worldAnchor;
    m_Limbs[idx].AnchorInitialized = true;
}

void NekoLimbPinController::SetPinRotationAnchor(NekoLimbId limb, const Quaternion& worldRotAnchor)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size() || !IsFiniteQuat(worldRotAnchor))
        return;
    m_Limbs[idx].WorldRotationAnchor = worldRotAnchor.Normalized();
    m_Limbs[idx].RotationAnchorInitialized = true;
}

void NekoLimbPinController::ClearPinAnchor(NekoLimbId limb)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    m_Limbs[idx].AnchorInitialized = false;
    m_Limbs[idx].RotationAnchorInitialized = false;
}

void NekoLimbPinController::RemovePin(NekoLimbId limb)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    m_Limbs[idx].Pinned = false;
    m_Limbs[idx].AnchorInitialized = false;
    m_Limbs[idx].RotationAnchorInitialized = false;
    m_Limbs[idx].BlendWeight = 0.0f;
    m_Limbs[idx].Missed = false;
    m_Limbs[idx].LastReachErrorMeters = 0.0f;
}

void NekoLimbPinController::SetLimbMissed(NekoLimbId limb, bool missed, float reachErrorMeters)
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return;
    m_Limbs[idx].Missed = missed;
    m_Limbs[idx].LastReachErrorMeters = std::isfinite(reachErrorMeters) ? std::max(0.0f, reachErrorMeters) : 0.0f;
}

void NekoLimbPinController::Update(float deltaSeconds,
                                   float blendRateHz,
                                   const std::array<Vector3, 4>& currentEndEffectorsWorld)
{
    const float dt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    const float rate = (std::isfinite(blendRateHz) && blendRateHz > 0.1f) ? blendRateHz : 12.0f;

    for (std::size_t i = 0; i < m_Limbs.size(); ++i)
    {
        NekoLimbPinState& s = m_Limbs[i];
        if (s.Pinned && !s.AnchorInitialized && IsFiniteVec(currentEndEffectorsWorld[i]))
        {
            s.WorldAnchor = currentEndEffectorsWorld[i];
            s.AnchorInitialized = true;
        }
        const float targetWeight = s.Pinned ? 1.0f : 0.0f;
        s.BlendWeight = Math::MoveTowards(s.BlendWeight, targetWeight, rate * dt);
        if (!s.Pinned && s.BlendWeight <= 1e-4f)
        {
            s.BlendWeight = 0.0f;
            s.AnchorInitialized = false;
            s.RotationAnchorInitialized = false;
            s.Missed = false;
            s.LastReachErrorMeters = 0.0f;
        }
    }
}

void NekoLimbPinController::UpdateWithRotations(float deltaSeconds,
                                                float fps,
                                                float fallbackBlendRateHz,
                                                const std::array<Vector3, 4>& currentEndEffectorsWorld,
                                                const std::array<Quaternion, 4>& currentEndRotationsWorld)
{
    const float dt = (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f) ? deltaSeconds : 0.0f;
    const float safeFps = (std::isfinite(fps) && fps >= 1.0f) ? fps : 30.0f;
    const float fallbackRate = (std::isfinite(fallbackBlendRateHz) && fallbackBlendRateHz > 0.1f)
                                   ? fallbackBlendRateHz
                                   : 12.0f;

    for (std::size_t i = 0; i < m_Limbs.size(); ++i)
    {
        NekoLimbPinState& s = m_Limbs[i];
        if (s.Pinned && !s.AnchorInitialized && IsFiniteVec(currentEndEffectorsWorld[i]))
        {
            s.WorldAnchor = currentEndEffectorsWorld[i];
            s.AnchorInitialized = true;
        }
        if (s.Pinned && s.LockRotation && !s.RotationAnchorInitialized && IsFiniteQuat(currentEndRotationsWorld[i]))
        {
            s.WorldRotationAnchor = currentEndRotationsWorld[i].Normalized();
            s.RotationAnchorInitialized = true;
        }

        const float targetWeight = s.Pinned ? 1.0f : 0.0f;
        if (s.EaseFrames <= 0)
        {
            s.BlendWeight = targetWeight;
        }
        else
        {
            const float easeRate = std::max(0.25f, safeFps / static_cast<float>(s.EaseFrames));
            const float effectiveRate = std::max(easeRate, fallbackRate * 0.25f);
            s.BlendWeight = Math::MoveTowards(s.BlendWeight, targetWeight, effectiveRate * dt);
        }

        if (!s.Pinned && s.BlendWeight <= 1e-4f)
        {
            s.BlendWeight = 0.0f;
            s.AnchorInitialized = false;
            s.RotationAnchorInitialized = false;
            s.Missed = false;
            s.LastReachErrorMeters = 0.0f;
        }
    }
}

const NekoLimbPinState& NekoLimbPinController::GetState(NekoLimbId limb) const
{
    const std::size_t idx = std::min(static_cast<std::size_t>(limb), m_Limbs.size() - 1u);
    return m_Limbs[idx];
}

bool NekoLimbPinController::ResolveTarget(NekoLimbId limb,
                                          const Vector3& animatedEndWorld,
                                          const Vector3& offsetWorld,
                                          Vector3& outTargetWorld,
                                          float& outWeight) const
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return false;
    const NekoLimbPinState& s = m_Limbs[idx];
    if (!s.IkEnabled)
        return false;

    const bool hasOffset = IsFiniteVec(offsetWorld) && offsetWorld.LengthSquared() > 1e-6f;
    if (s.BlendWeight > 1e-4f && s.AnchorInitialized)
    {
        outTargetWorld = s.WorldAnchor + (hasOffset ? offsetWorld : Vector3(0.0f, 0.0f, 0.0f));
        outWeight = s.BlendWeight;
        return true;
    }
    if (hasOffset)
    {
        outTargetWorld = animatedEndWorld + offsetWorld;
        outWeight = 1.0f;
        return true;
    }
    return false;
}

bool NekoLimbPinController::ResolveRotationTarget(NekoLimbId limb,
                                                  Quaternion& outTargetWorldRot,
                                                  float& outWeight) const
{
    const std::size_t idx = static_cast<std::size_t>(limb);
    if (idx >= m_Limbs.size())
        return false;
    const NekoLimbPinState& s = m_Limbs[idx];
    if (!s.IkEnabled || !s.LockRotation || !s.RotationAnchorInitialized || s.BlendWeight <= 1e-4f)
        return false;
    outTargetWorldRot = s.WorldRotationAnchor;
    outWeight = s.BlendWeight;
    return true;
}

} // namespace GameEngine::NekoAnimator
