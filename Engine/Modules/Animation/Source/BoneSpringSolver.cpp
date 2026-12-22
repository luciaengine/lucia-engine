#include "Animation/BoneSpringSolver.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Animation
{

namespace
{
constexpr float kMinEpsilon = 1e-6f;
constexpr float kMaxTotalDeltaTime = 0.25f;

Mathematics::Vector3 NormalizeSafe(const Mathematics::Vector3& v, const Mathematics::Vector3& fallback)
{
    const float lenSq = v.LengthSquared();
    if (lenSq <= kMinEpsilon * kMinEpsilon)
        return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return Mathematics::Vector3(v.x * invLen, v.y * invLen, v.z * invLen);
}

Mathematics::Vector3 ComponentMultiply(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    return Mathematics::Vector3(a.x * b.x, a.y * b.y, a.z * b.z);
}

Mathematics::Vector3 ClosestPointOnSegment(
    const Mathematics::Vector3& p,
    const Mathematics::Vector3& a,
    const Mathematics::Vector3& b)
{
    const Mathematics::Vector3 ab = b - a;
    const float lenSq = ab.LengthSquared();
    if (lenSq <= kMinEpsilon * kMinEpsilon)
        return a;
    const float t = Math::Clamp01(Mathematics::Vector3::Dot(p - a, ab) / lenSq);
    return a + ab * t;
}

Mathematics::Quaternion RotationBetweenUnitVectors(
    const Mathematics::Vector3& fromDir,
    const Mathematics::Vector3& toDir)
{
    const float dot = std::clamp(Mathematics::Vector3::Dot(fromDir, toDir), -1.0f, 1.0f);
    if (dot >= 1.0f - kMinEpsilon)
        return Mathematics::Quaternion::Identity();

    if (dot <= -1.0f + kMinEpsilon)
    {
        Mathematics::Vector3 orthoAxis(0.0f, 1.0f, 0.0f);
        if (std::abs(Mathematics::Vector3::Dot(fromDir, orthoAxis)) > 0.99f)
            orthoAxis = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        const Mathematics::Vector3 perp = NormalizeSafe(Mathematics::Vector3::Cross(fromDir, orthoAxis), Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        return Mathematics::Quaternion::FromAxisAngle(perp, 3.14159265359f);
    }

    const Mathematics::Vector3 axis = NormalizeSafe(Mathematics::Vector3::Cross(fromDir, toDir), Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const float angle = std::acos(dot);
    return Mathematics::Quaternion::FromAxisAngle(axis, angle);
}
} // namespace

void BoneSpringSolver::Configure(
    const std::span<const BoneSpringConfig> configs,
    const std::span<const BoneSpringCollider> colliders)
{
    m_Configs.assign(configs.begin(), configs.end());
    m_States.resize(m_Configs.size());
    m_FinalWorldRotations.resize(m_Configs.size(), Mathematics::Quaternion::Identity());
    Reset();
    SetColliders(colliders);
    m_TraversalDirty = true;
}

void BoneSpringSolver::SetColliders(const std::span<const BoneSpringCollider> colliders)
{
    m_Colliders.assign(colliders.begin(), colliders.end());
    m_ScratchResolvedColliders.reserve(m_Colliders.size());
}

void BoneSpringSolver::Reset()
{
    for (BoneSpringState& state : m_States)
    {
        state = BoneSpringState{};
    }
}

const std::vector<BoneSpringState>& BoneSpringSolver::GetStates() const
{
    return m_States;
}

uint32_t BoneSpringSolver::GetSpringCount() const
{
    return static_cast<uint32_t>(m_Configs.size());
}

void BoneSpringSolver::RebuildTraversalOrder(const std::vector<int32_t>& parentIndices, const uint32_t boneCount)
{
    m_BoneOrder.resize(boneCount);
    m_BoneToSpring.assign(boneCount, -1);
    m_ScratchDepths.assign(boneCount, 0u);
    m_ScratchSolvedWorld.Positions.resize(boneCount);
    m_ScratchSolvedWorld.Rotations.resize(boneCount, Mathematics::Quaternion::Identity());

    for (uint32_t i = 0u; i < boneCount; ++i)
    {
        m_BoneOrder[i] = i;
        uint32_t depth = 0u;
        int32_t cursor = (i < parentIndices.size()) ? parentIndices[i] : -1;
        uint32_t guard = 0u;
        while (cursor >= 0 && static_cast<uint32_t>(cursor) < boneCount && guard < boneCount)
        {
            ++depth;
            ++guard;
            const uint32_t parentIdx = static_cast<uint32_t>(cursor);
            cursor = (parentIdx < parentIndices.size()) ? parentIndices[parentIdx] : -1;
        }
        m_ScratchDepths[i] = depth;
    }

    std::sort(
        m_BoneOrder.begin(),
        m_BoneOrder.end(),
        [this](const uint32_t lhs, const uint32_t rhs)
        {
            if (m_ScratchDepths[lhs] != m_ScratchDepths[rhs])
                return m_ScratchDepths[lhs] < m_ScratchDepths[rhs];
            return lhs < rhs;
        });

    for (uint32_t si = 0u; si < static_cast<uint32_t>(m_Configs.size()); ++si)
    {
        const uint32_t boneIdx = m_Configs[si].BoneIndex;
        if (boneIdx < boneCount && m_BoneToSpring[boneIdx] < 0)
            m_BoneToSpring[boneIdx] = static_cast<int32_t>(si);
    }

    m_CachedBoneCount = boneCount;
    m_TraversalDirty = false;
}

void BoneSpringSolver::ResolveColliders(const WorldSpacePose& worldPose)
{
    m_ScratchResolvedColliders.clear();
    const uint32_t boneCount = static_cast<uint32_t>(worldPose.Positions.size());

    for (const BoneSpringCollider& col : m_Colliders)
    {
        ResolvedCollider resolved{};
        resolved.Type = col.Type;
        resolved.Radius = std::max(0.0f, col.Radius);

        if (col.AttachBoneIndex >= 0 && static_cast<uint32_t>(col.AttachBoneIndex) < boneCount)
        {
            const uint32_t attachIdx = static_cast<uint32_t>(col.AttachBoneIndex);
            const Mathematics::Vector3& attachPos = worldPose.Positions[attachIdx];
            const Mathematics::Quaternion& attachRot = worldPose.Rotations[attachIdx];
            resolved.WorldA = attachPos + attachRot.Rotate(col.PointA);
            resolved.WorldB = attachPos + attachRot.Rotate(col.PointB);
        }
        else
        {
            resolved.WorldA = col.PointA;
            resolved.WorldB = col.PointB;
        }

        m_ScratchResolvedColliders.push_back(resolved);
    }
}

void BoneSpringSolver::SolveSingleSpring(
    const uint32_t springIdx,
    const Mathematics::Vector3& bonePos,
    const Mathematics::Quaternion& animWorldRot,
    const float dtSub,
    const BoneSpringEnvironment& env,
    Mathematics::Quaternion& outWorldRot)
{
    const BoneSpringConfig& cfg = m_Configs[springIdx];
    BoneSpringState& state = m_States[springIdx];

    const Mathematics::Vector3 restOffset = animWorldRot.Rotate(cfg.TipOffset);
    const float restLen = restOffset.Length();
    if (restLen <= kMinEpsilon)
    {
        state.TipPosition = bonePos;
        state.TipVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        state.LastRootPosition = bonePos;
        state.Initialized = true;
        outWorldRot = animWorldRot;
        return;
    }

    const Mathematics::Vector3 restDir = restOffset / restLen;
    const Mathematics::Vector3 targetTip = bonePos + restOffset;

    if (!state.Initialized)
    {
        state.TipPosition = targetTip;
        state.TipVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        state.LastRootPosition = bonePos;
        state.Initialized = true;
        outWorldRot = animWorldRot;
        return;
    }

    const float rootMoveSq = (bonePos - state.LastRootPosition).LengthSquared();
    const float teleportThresh = std::max(0.0f, env.TeleportDistanceThreshold);
    if (teleportThresh > 0.0f && rootMoveSq > teleportThresh * teleportThresh)
    {
        state.TipPosition = targetTip;
        state.TipVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        state.LastRootPosition = bonePos;
        outWorldRot = animWorldRot;
        return;
    }

    const float invMass = 1.0f / std::max(cfg.Mass, 0.01f);
    const Mathematics::Vector3 springForce = (targetTip - state.TipPosition) * std::max(0.0f, cfg.Stiffness);
    const Mathematics::Vector3 extForce =
        (env.Gravity * cfg.GravityScale + env.WindVelocity * cfg.WindScale) * std::max(cfg.Mass, 0.01f);
    const Mathematics::Vector3 accel = (springForce + extForce) * invMass;

    state.TipVelocity = state.TipVelocity + accel * dtSub;
    state.TipVelocity = state.TipVelocity * std::exp(-std::max(0.0f, cfg.Damping) * dtSub);
    state.TipPosition = state.TipPosition + state.TipVelocity * dtSub;

    auto enforceLengthAndAngularCone = [&]()
    {
        Mathematics::Vector3 rel = state.TipPosition - bonePos;
        float relLen = rel.Length();
        if (relLen <= kMinEpsilon)
        {
            rel = restDir * restLen;
            relLen = restLen;
        }

        Mathematics::Vector3 dir = rel / relLen;
        const float maxAllowedAngle = std::clamp(cfg.MaxAngleRadians, 0.0f, 3.14159265359f);
        if (maxAllowedAngle < 3.1415926f)
        {
            const float cosTheta = std::clamp(Mathematics::Vector3::Dot(restDir, dir), -1.0f, 1.0f);
            const float theta = std::acos(cosTheta);
            if (theta > maxAllowedAngle && theta > kMinEpsilon)
            {
                const Mathematics::Quaternion toTip = RotationBetweenUnitVectors(restDir, dir);
                const float ratio = maxAllowedAngle / theta;
                const Mathematics::Quaternion clampedSwing =
                    Mathematics::Quaternion::Slerp(Mathematics::Quaternion::Identity(), toTip, ratio);
                dir = NormalizeSafe(clampedSwing.Rotate(restDir), restDir);
            }
        }

        const float stretchAllow = std::max(0.0f, cfg.StretchLimit);
        const float minLen = std::max(restLen * (1.0f - stretchAllow), restLen * 0.1f);
        const float maxLen = restLen * (1.0f + stretchAllow);
        const float constrainedLen = std::clamp(relLen, minLen, maxLen);

        if (std::abs(constrainedLen - relLen) > kMinEpsilon)
        {
            const float radialVel = Mathematics::Vector3::Dot(state.TipVelocity, dir);
            state.TipVelocity = state.TipVelocity - dir * radialVel;
        }

        state.TipPosition = bonePos + dir * constrainedLen;
    };

    enforceLengthAndAngularCone();

    const float skinRadius = std::max(0.0f, cfg.CollisionRadius);
    for (uint32_t iter = 0u; iter < 3u; ++iter)
    {
        bool collided = false;
        for (const ResolvedCollider& col : m_ScratchResolvedColliders)
        {
            const Mathematics::Vector3 closest = (col.Type == BoneSpringCollider::Shape::Capsule)
                ? ClosestPointOnSegment(state.TipPosition, col.WorldA, col.WorldB)
                : col.WorldA;

            const Mathematics::Vector3 delta = state.TipPosition - closest;
            const float dist = delta.Length();
            const float minDist = col.Radius + skinRadius;
            if (dist < minDist)
            {
                Mathematics::Vector3 perpFallback(1.0f, 0.0f, 0.0f);
                if (std::abs(Mathematics::Vector3::Dot(restDir, perpFallback)) > 0.9f)
                    perpFallback = Mathematics::Vector3(0.0f, 0.0f, 1.0f);
                perpFallback = NormalizeSafe(Mathematics::Vector3::Cross(restDir, perpFallback), Mathematics::Vector3(1.0f, 0.0f, 0.0f));

                Mathematics::Vector3 pushNormal = NormalizeSafe(delta, perpFallback);
                const float radialAlign = std::abs(Mathematics::Vector3::Dot(pushNormal, restDir));
                if (radialAlign > 0.99f)
                    pushNormal = NormalizeSafe(pushNormal + perpFallback * 0.25f, perpFallback);
                state.TipPosition = closest + pushNormal * minDist;

                const float inwardVel = Mathematics::Vector3::Dot(state.TipVelocity, pushNormal);
                if (inwardVel < 0.0f)
                    state.TipVelocity = state.TipVelocity - pushNormal * inwardVel;
                collided = true;
            }
        }

        if (!collided)
            break;
        enforceLengthAndAngularCone();
    }

    state.LastRootPosition = bonePos;

    const Mathematics::Vector3 finalDir = NormalizeSafe(state.TipPosition - bonePos, restDir);
    const Mathematics::Quaternion deltaRot = RotationBetweenUnitVectors(restDir, finalDir);
    outWorldRot = (deltaRot * animWorldRot).Normalized();
}

void BoneSpringSolver::Solve(
    AnimationPose& pose,
    const std::vector<int32_t>& parentIndices,
    const float deltaTime,
    const BoneSpringEnvironment& env,
    const float blendWeight)
{
    const uint32_t boneCount = pose.BoneCount;
    if (boneCount == 0u || m_Configs.empty() || parentIndices.size() < boneCount)
        return;

    const float clampedBlend = Math::Clamp01(blendWeight);
    if (m_TraversalDirty || m_CachedBoneCount != boneCount)
        RebuildTraversalOrder(parentIndices, boneCount);

    PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchAnimWorld);
    ResolveColliders(m_ScratchAnimWorld);

    if (m_ScratchWorldScales.size() < boneCount)
        m_ScratchWorldScales.resize(boneCount, Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    if (!std::isfinite(deltaTime) || deltaTime <= kMinEpsilon)
    {
        for (uint32_t si = 0u; si < static_cast<uint32_t>(m_Configs.size()); ++si)
        {
            const uint32_t boneIdx = m_Configs[si].BoneIndex;
            if (boneIdx >= boneCount)
                continue;
            BoneSpringState& state = m_States[si];
            if (!state.Initialized)
            {
                const Mathematics::Vector3& bonePos = m_ScratchAnimWorld.Positions[boneIdx];
                const Mathematics::Quaternion& boneRot = m_ScratchAnimWorld.Rotations[boneIdx];
                state.TipPosition = bonePos + boneRot.Rotate(m_Configs[si].TipOffset);
                state.TipVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
                state.LastRootPosition = bonePos;
                state.Initialized = true;
            }
        }
        return;
    }

    const float maxStep = std::max(env.MaxStepDeltaTime, 1e-4f);
    const uint32_t maxSubsteps = std::max(env.MaxSubsteps, 1u);
    const float clampedDt = std::min(deltaTime, maxStep * static_cast<float>(maxSubsteps));
    const uint32_t substeps = std::clamp(
        static_cast<uint32_t>(std::ceil(clampedDt / maxStep)),
        1u,
        maxSubsteps);
    const float dtSub = clampedDt / static_cast<float>(substeps);
    const float effectiveDt = (dtSub > 0.0f) ? dtSub : std::min(deltaTime, kMaxTotalDeltaTime);

    for (uint32_t step = 0u; step < substeps; ++step)
    {
        for (const uint32_t boneIdx : m_BoneOrder)
        {
            const int32_t parentIdx = parentIndices[boneIdx];
            Mathematics::Vector3 bonePos = (boneIdx < pose.Positions.size()) ? pose.Positions[boneIdx] : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
            const Mathematics::Quaternion localRot = (boneIdx < pose.Rotations.size()) ? pose.Rotations[boneIdx] : Mathematics::Quaternion::Identity();
            const Mathematics::Vector3 localScale = (boneIdx < pose.Scales.size()) ? pose.Scales[boneIdx] : Mathematics::Vector3(1.0f, 1.0f, 1.0f);
            Mathematics::Quaternion animWorldRot = localRot;
            Mathematics::Vector3 worldScale = localScale;

            if (parentIdx >= 0 && static_cast<uint32_t>(parentIdx) < boneCount)
            {
                const uint32_t p = static_cast<uint32_t>(parentIdx);
                const Mathematics::Vector3 localPos = (boneIdx < pose.Positions.size()) ? pose.Positions[boneIdx] : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
                const Mathematics::Vector3& parentScale = m_ScratchWorldScales[p];
                bonePos = m_ScratchSolvedWorld.Positions[p] + m_ScratchSolvedWorld.Rotations[p].Rotate(ComponentMultiply(localPos, parentScale));
                animWorldRot = (m_ScratchSolvedWorld.Rotations[p] * localRot).Normalized();
                worldScale = ComponentMultiply(parentScale, localScale);
            }

            m_ScratchWorldScales[boneIdx] = worldScale;
            m_ScratchSolvedWorld.Positions[boneIdx] = bonePos;
            const int32_t springIdx = m_BoneToSpring[boneIdx];
            if (springIdx >= 0)
            {
                Mathematics::Quaternion solvedWorldRot = animWorldRot;
                SolveSingleSpring(static_cast<uint32_t>(springIdx), bonePos, animWorldRot, effectiveDt, env, solvedWorldRot);
                m_ScratchSolvedWorld.Rotations[boneIdx] = solvedWorldRot;
                m_FinalWorldRotations[static_cast<uint32_t>(springIdx)] = solvedWorldRot;
            }
            else
            {
                m_ScratchSolvedWorld.Rotations[boneIdx] = animWorldRot;
            }
        }
    }

    if (clampedBlend <= kMinEpsilon)
        return;

    for (uint32_t si = 0u; si < static_cast<uint32_t>(m_Configs.size()); ++si)
    {
        const uint32_t boneIdx = m_Configs[si].BoneIndex;
        if (boneIdx >= boneCount || m_BoneToSpring[boneIdx] != static_cast<int32_t>(si))
            continue;

        const int32_t parentIdx = parentIndices[boneIdx];
        const Mathematics::Quaternion parentWorldRot =
            (parentIdx >= 0 && static_cast<uint32_t>(parentIdx) < boneCount)
                ? m_ScratchSolvedWorld.Rotations[static_cast<uint32_t>(parentIdx)]
                : Mathematics::Quaternion::Identity();

        const Mathematics::Quaternion targetLocalRot =
            PoseUtilities::WorldToLocalRotation(m_FinalWorldRotations[si], parentWorldRot);
        pose.Rotations[boneIdx] =
            Mathematics::Quaternion::Slerp(pose.Rotations[boneIdx], targetLocalRot, clampedBlend);
    }
}

} // namespace GameEngine::Animation
