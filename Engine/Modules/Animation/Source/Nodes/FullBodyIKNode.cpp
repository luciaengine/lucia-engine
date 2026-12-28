#include "Animation/Nodes/FullBodyIKNode.h"

#include "Animation/EvaluationContext.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Animation
{
namespace
{
constexpr float kMinVectorLenSq = 1e-10f;
constexpr float kBalanceIterationDamping = 0.5f;

Mathematics::Quaternion RotationBetweenVectors(const Mathematics::Vector3& from,
                                               const Mathematics::Vector3& to)
{
    const float dot = std::clamp(Mathematics::Vector3::Dot(from, to), -1.0f, 1.0f);
    if (dot < -0.9999f)
    {
        Mathematics::Vector3 perp = Mathematics::Vector3::Cross(Mathematics::Vector3(1.0f, 0.0f, 0.0f), from);
        if (perp.LengthSquared() < 1e-6f)
            perp = Mathematics::Vector3::Cross(Mathematics::Vector3(0.0f, 1.0f, 0.0f), from);
        return Mathematics::Quaternion::FromAxisAngle(perp.Normalize(), std::numbers::pi_v<float>);
    }
    const Mathematics::Vector3 axis = Mathematics::Vector3::Cross(from, to);
    return Mathematics::Quaternion(1.0f + dot, axis.x, axis.y, axis.z).Normalized();
}

Mathematics::Quaternion ClampDeltaAngle(const Mathematics::Quaternion& q, float maxAngleRadians)
{
    glm::quat g = q.Normalized().GetGLM();
    if (g.w < 0.0f)
        g = glm::quat(-g.w, -g.x, -g.y, -g.z);
    const Mathematics::Vector3 v(g.x, g.y, g.z);
    const float vLen = v.Length();
    if (vLen < 1e-6f)
        return Mathematics::Quaternion::Identity();
    const float angle = 2.0f * std::atan2(vLen, g.w);
    if (angle <= maxAngleRadians)
        return Mathematics::Quaternion(g.w, g.x, g.y, g.z);
    return Mathematics::Quaternion::FromAxisAngle(v * (1.0f / vLen), maxAngleRadians);
}
} // namespace

void FullBodyIKNode::SetSource(std::unique_ptr<AnimGraphNode> node) { m_Source = std::move(node); }

void FullBodyIKNode::SetParentIndices(const std::vector<int32_t>& parentIndices)
{
    m_ParentIndices = parentIndices;
    m_CacheDirty = true;
}

void FullBodyIKNode::SetEffectors(std::span<const FullBodyIKEffector> effectors)
{
    m_Effectors.assign(effectors.begin(), effectors.end());
    m_CacheDirty = true;
}

void FullBodyIKNode::AddEffector(const FullBodyIKEffector& effector)
{
    m_Effectors.push_back(effector);
    m_CacheDirty = true;
}

void FullBodyIKNode::ClearEffectors()
{
    m_Effectors.clear();
    m_CacheDirty = true;
}

void FullBodyIKNode::SetAngularLimits(std::span<const BoneAngularLimit> limits)
{
    m_AngularLimits.assign(limits.begin(), limits.end());
    m_CacheDirty = true;
}

void FullBodyIKNode::SetBalanceSettings(const FullBodyBalanceSettings& settings)
{
    m_Balance = settings;
}

void FullBodyIKNode::SetMaxIterations(uint32_t maxIterations)
{
    m_MaxIterations = std::max(1u, maxIterations);
}

void FullBodyIKNode::SetTolerance(float tolerance)
{
    m_Tolerance = std::max(0.0f, tolerance);
}

void FullBodyIKNode::SetWeight(float weight)
{
    m_Weight = Math::Clamp01(weight);
}

Mathematics::Quaternion FullBodyIKNode::ClampBoneRotation(const Mathematics::Quaternion& localRotation,
                                                          const BoneAngularLimit& limit)
{
    const Mathematics::Vector3 twistAxis = limit.TwistAxis.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Quaternion restNorm = limit.RestLocalRotation.Normalized();
    glm::quat rel = (Inverse(restNorm) * localRotation.Normalized()).GetGLM();
    if (rel.w < 0.0f)
        rel = glm::quat(-rel.w, -rel.x, -rel.y, -rel.z);

    // Swing-twist decomposition: rel = qSwing * qTwist.
    const Mathematics::Vector3 v(rel.x, rel.y, rel.z);
    const Mathematics::Vector3 proj = twistAxis * Mathematics::Vector3::Dot(v, twistAxis);
    Mathematics::Quaternion qTwist(rel.w, proj.x, proj.y, proj.z);
    const glm::quat& tw = qTwist.GetGLM();
    if (tw.x * tw.x + tw.y * tw.y + tw.z * tw.z + tw.w * tw.w < kMinVectorLenSq)
        qTwist = Mathematics::Quaternion::Identity();
    else
        qTwist = qTwist.Normalized();

    Mathematics::Quaternion qSwing = (Mathematics::Quaternion(rel.w, rel.x, rel.y, rel.z) * Inverse(qTwist)).Normalized();

    // Clamp twist angle into [MinTwistRadians, MaxTwistRadians].
    glm::quat twNorm = qTwist.GetGLM();
    const float twProj = Mathematics::Vector3::Dot(Mathematics::Vector3(twNorm.x, twNorm.y, twNorm.z), twistAxis);
    const float twistAngle = 2.0f * std::atan2(twProj, twNorm.w);
    const float minTwist = std::min(limit.MinTwistRadians, limit.MaxTwistRadians);
    const float maxTwist = std::max(limit.MinTwistRadians, limit.MaxTwistRadians);
    const float clampedTwist = std::clamp(twistAngle, minTwist, maxTwist);
    qTwist = Mathematics::Quaternion::FromAxisAngle(twistAxis, clampedTwist);

    // Clamp swing cone angle to [0, MaxSwingRadians].
    const float maxSwing = std::max(0.0f, limit.MaxSwingRadians);
    qSwing = ClampDeltaAngle(qSwing, maxSwing);

    return (restNorm * (qSwing * qTwist)).Normalized();
}

void FullBodyIKNode::RebuildSolverCaches(uint32_t boneCount)
{
    m_SortedEffectorOrder.resize(m_Effectors.size());
    for (size_t i = 0u; i < m_Effectors.size(); ++i)
        m_SortedEffectorOrder[i] = static_cast<uint32_t>(i);
    std::stable_sort(m_SortedEffectorOrder.begin(), m_SortedEffectorOrder.end(),
                     [this](uint32_t a, uint32_t b)
                     { return m_Effectors[a].Priority > m_Effectors[b].Priority; });

    m_BoneToLimit.assign(boneCount, -1);
    for (size_t i = 0u; i < m_AngularLimits.size(); ++i)
    {
        const uint32_t boneIdx = m_AngularLimits[i].BoneIndex;
        if (boneIdx < boneCount)
            m_BoneToLimit[boneIdx] = static_cast<int32_t>(i);
    }

    m_BoneShareCounts.assign(boneCount, 0u);
    for (const FullBodyIKEffector& effector : m_Effectors)
    {
        if (effector.BoneIndex >= boneCount || effector.PositionWeight <= 0.0f)
            continue;
        int32_t cur = (effector.BoneIndex < m_ParentIndices.size()) ? m_ParentIndices[effector.BoneIndex] : -1;
        uint32_t depth = 0u;
        while (cur >= 0 && static_cast<uint32_t>(cur) < boneCount && depth < boneCount)
        {
            ++m_BoneShareCounts[static_cast<uint32_t>(cur)];
            if (effector.MaxChainLength > 0u && depth + 1u >= effector.MaxChainLength)
                break;
            cur = (static_cast<uint32_t>(cur) < m_ParentIndices.size()) ? m_ParentIndices[static_cast<uint32_t>(cur)] : -1;
            ++depth;
        }
    }

    m_CachedBoneCount = boneCount;
    m_CacheDirty = false;
}

Mathematics::Vector3 FullBodyIKNode::ComputeCenterOfMass(const WorldSpacePose& worldPose, uint32_t boneCount) const
{
    Mathematics::Vector3 weightedSum(0.0f, 0.0f, 0.0f);
    float totalMass = 0.0f;
    const bool hasCustomMass = !m_Balance.BoneMassWeights.empty();
    for (uint32_t i = 0u; i < boneCount; ++i)
    {
        const float mass = (hasCustomMass && i < m_Balance.BoneMassWeights.size())
            ? std::max(0.0f, m_Balance.BoneMassWeights[i])
            : 1.0f;
        if (mass <= 0.0f)
            continue;
        weightedSum = weightedSum + worldPose.Positions[i] * mass;
        totalMass += mass;
    }
    return totalMass > 1e-6f ? (weightedSum / totalMass) : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
}

void FullBodyIKNode::ApplyBalanceShift(AnimationPose& pose, uint32_t boneCount)
{
    if (!m_Balance.Enabled || m_Balance.PelvisBoneIndex >= boneCount || m_Balance.Weight <= 0.0f)
        return;

    PoseUtilities::ComputeWorldSpace(pose, m_ParentIndices, m_ScratchWorld);
    const Mathematics::Vector3 com = ComputeCenterOfMass(m_ScratchWorld, boneCount);
    const Mathematics::Vector3 horizError(m_Balance.SupportCenter.x - com.x, 0.0f, m_Balance.SupportCenter.z - com.z);
    const float errorLen = horizError.Length();
    if (errorLen <= 1e-5f)
        return;

    const float maxShift = std::max(0.0f, m_Balance.MaxShiftDistance);
    const float stepLen = std::min(errorLen * Math::Clamp01(m_Balance.Weight) * kBalanceIterationDamping, maxShift);
    const Mathematics::Vector3 worldShift = horizError * (stepLen / errorLen);

    const uint32_t pelvis = m_Balance.PelvisBoneIndex;
    const int32_t parent = (pelvis < m_ParentIndices.size()) ? m_ParentIndices[pelvis] : -1;
    const Mathematics::Quaternion parentRot = (parent >= 0 && static_cast<uint32_t>(parent) < boneCount)
        ? m_ScratchWorld.Rotations[static_cast<uint32_t>(parent)]
        : Mathematics::Quaternion::Identity();
    pose.Positions[pelvis] = pose.Positions[pelvis] + Inverse(parentRot).Rotate(worldShift);

    // Clamp total pelvis horizontal offset from its original pose position.
    if (pelvis < m_ScratchOriginal.BoneCount)
    {
        const Mathematics::Vector3 totalOffset = pose.Positions[pelvis] - m_ScratchOriginal.Positions[pelvis];
        const float offsetLen = totalOffset.Length();
        if (offsetLen > maxShift && maxShift > 0.0f)
            pose.Positions[pelvis] = m_ScratchOriginal.Positions[pelvis] + totalOffset * (maxShift / offsetLen);
    }
}

void FullBodyIKNode::Evaluate(EvaluationContext& ctx, AnimationPose& outPose)
{
    if (m_Source)
        m_Source->Evaluate(ctx, outPose);

    const uint32_t boneCount = outPose.BoneCount;
    m_LastMaxError = 0.0f;
    m_LastIterations = 0u;
    if (m_Weight <= 0.0f || m_Effectors.empty() || boneCount == 0u || m_ParentIndices.empty())
        return;

    if (m_CacheDirty || m_CachedBoneCount != boneCount)
        RebuildSolverCaches(boneCount);

    m_ScratchOriginal.CopyFrom(outPose);

    uint32_t iter = 0u;
    for (; iter < m_MaxIterations; ++iter)
    {
        if (m_Balance.Enabled)
            ApplyBalanceShift(outPose, boneCount);

        PoseUtilities::ComputeWorldSpace(outPose, m_ParentIndices, m_ScratchWorld);

        for (uint32_t effectorIdx : m_SortedEffectorOrder)
        {
            const FullBodyIKEffector& effector = m_Effectors[effectorIdx];
            if (effector.BoneIndex >= boneCount)
                continue;

            const float posWeight = Math::Clamp01(effector.PositionWeight);
            if (posWeight > 0.0f)
            {
                m_ScratchChain.clear();
                int32_t cur = (effector.BoneIndex < m_ParentIndices.size())
                    ? m_ParentIndices[effector.BoneIndex]
                    : -1;
                uint32_t depth = 0u;
                while (cur >= 0 && static_cast<uint32_t>(cur) < boneCount && depth < boneCount)
                {
                    m_ScratchChain.push_back(static_cast<uint32_t>(cur));
                    if (effector.MaxChainLength > 0u && depth + 1u >= effector.MaxChainLength)
                        break;
                    cur = (static_cast<uint32_t>(cur) < m_ParentIndices.size())
                        ? m_ParentIndices[static_cast<uint32_t>(cur)]
                        : -1;
                    ++depth;
                }

                for (uint32_t joint : m_ScratchChain)
                {
                    const Mathematics::Vector3 jointPos = m_ScratchWorld.Positions[joint];
                    const Mathematics::Vector3 effPos = m_ScratchWorld.Positions[effector.BoneIndex];
                    const Mathematics::Vector3 toEff = effPos - jointPos;
                    const Mathematics::Vector3 toTarget = effector.TargetPosition - jointPos;
                    if (toEff.LengthSquared() <= kMinVectorLenSq || toTarget.LengthSquared() <= kMinVectorLenSq)
                        continue;

                    const Mathematics::Quaternion fullDelta =
                        RotationBetweenVectors(toEff.Normalize(), toTarget.Normalize());
                    const int32_t limitIdx = m_BoneToLimit[joint];
                    const float stiffness = limitIdx >= 0
                        ? Math::Clamp01(m_AngularLimits[static_cast<size_t>(limitIdx)].Stiffness)
                        : 0.0f;
                    const float shareFactor = 1.0f / static_cast<float>(std::max(1u, m_BoneShareCounts[joint]));
                    const float stepWeight = posWeight * (1.0f - stiffness) * shareFactor;
                    if (stepWeight <= 1e-4f)
                        continue;

                    const Mathematics::Quaternion dampedDelta =
                        SlerpShort(Mathematics::Quaternion::Identity(), fullDelta, stepWeight);
                    const Mathematics::Quaternion newWorldRot = (dampedDelta * m_ScratchWorld.Rotations[joint]).Normalized();
                    const int32_t parent = (joint < m_ParentIndices.size()) ? m_ParentIndices[joint] : -1;
                    const Mathematics::Quaternion parentWorldRot =
                        (parent >= 0 && static_cast<uint32_t>(parent) < boneCount)
                            ? m_ScratchWorld.Rotations[static_cast<uint32_t>(parent)]
                            : Mathematics::Quaternion::Identity();
                    Mathematics::Quaternion newLocalRot = PoseUtilities::WorldToLocalRotation(newWorldRot, parentWorldRot);
                    if (limitIdx >= 0)
                        newLocalRot = ClampBoneRotation(newLocalRot, m_AngularLimits[static_cast<size_t>(limitIdx)]);

                    outPose.Rotations[joint] = newLocalRot;
                    PoseUtilities::ComputeWorldSpace(outPose, m_ParentIndices, m_ScratchWorld);
                }
            }

            const float rotWeight = Math::Clamp01(effector.RotationWeight);
            if (rotWeight > 0.0f)
            {
                const int32_t parent = (effector.BoneIndex < m_ParentIndices.size())
                    ? m_ParentIndices[effector.BoneIndex]
                    : -1;
                const Mathematics::Quaternion parentWorldRot =
                    (parent >= 0 && static_cast<uint32_t>(parent) < boneCount)
                        ? m_ScratchWorld.Rotations[static_cast<uint32_t>(parent)]
                        : Mathematics::Quaternion::Identity();
                const Mathematics::Quaternion goalLocalRot =
                    PoseUtilities::WorldToLocalRotation(effector.TargetRotation, parentWorldRot);
                Mathematics::Quaternion blendedLocal =
                    SlerpShort(outPose.Rotations[effector.BoneIndex], goalLocalRot, rotWeight);
                const int32_t limitIdx = m_BoneToLimit[effector.BoneIndex];
                if (limitIdx >= 0)
                    blendedLocal = ClampBoneRotation(blendedLocal, m_AngularLimits[static_cast<size_t>(limitIdx)]);
                outPose.Rotations[effector.BoneIndex] = blendedLocal;
            }
        }

        PoseUtilities::ComputeWorldSpace(outPose, m_ParentIndices, m_ScratchWorld);
        float maxError = 0.0f;
        for (const FullBodyIKEffector& effector : m_Effectors)
        {
            if (effector.BoneIndex >= boneCount || effector.PositionWeight <= 0.0f)
                continue;
            const float err = (m_ScratchWorld.Positions[effector.BoneIndex] - effector.TargetPosition).Length();
            maxError = std::max(maxError, err);
        }
        m_LastMaxError = maxError;
        if (maxError <= m_Tolerance)
        {
            ++iter;
            break;
        }
    }

    m_LastIterations = iter;
    m_LastCenterOfMass = ComputeCenterOfMass(m_ScratchWorld, boneCount);

    if (m_Weight < 1.0f)
    {
        for (uint32_t i = 0u; i < boneCount; ++i)
        {
            outPose.Positions[i] = m_ScratchOriginal.Positions[i] * (1.0f - m_Weight) + outPose.Positions[i] * m_Weight;
            outPose.Rotations[i] = SlerpShort(m_ScratchOriginal.Rotations[i], outPose.Rotations[i], m_Weight);
        }
    }
}

} // namespace GameEngine::Animation
