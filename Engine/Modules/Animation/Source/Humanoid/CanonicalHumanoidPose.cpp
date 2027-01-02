#include "Animation/Humanoid/CanonicalHumanoidPose.h"

#include "Animation/Humanoid/HumanoidRig.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Mathematics/Interpolation.h"

#include <cmath>

namespace GameEngine::Animation
{
namespace
{

constexpr float kMinQuaternionLengthSquared = 1e-12f;

bool IsValidAnatomicalBone(HumanBone bone)
{
    const size_t idx = static_cast<size_t>(bone);
    return idx >= 1u && idx < kCanonicalHumanBoneCount;
}

bool IsValidPosition(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

Mathematics::Quaternion SanitizeQuaternion(const Mathematics::Quaternion& q)
{
    const glm::quat& g = q.GetGLM();
    if (!std::isfinite(g.w) || !std::isfinite(g.x) || !std::isfinite(g.y) || !std::isfinite(g.z))
        return Mathematics::Quaternion::Identity();
    const float lenSq = g.w * g.w + g.x * g.x + g.y * g.y + g.z * g.z;
    if (!std::isfinite(lenSq) || lenSq < kMinQuaternionLengthSquared)
        return Mathematics::Quaternion::Identity();
    return q.Normalized();
}

Mathematics::Vector3 SanitizeVector3(const Mathematics::Vector3& v)
{
    return IsValidPosition(v) ? v : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
}

float ClampUnitWeight(float weight)
{
    return std::isfinite(weight) ? Math::Clamp01(weight) : 0.0f;
}

} // namespace

HumanoidSkeletonBinding HumanoidSkeletonBinding::Resolve(const HumanoidRig& rig, const SkeletonData& skeleton)
{
    HumanoidSkeletonBinding binding;
    binding.SourceBoneCount = skeleton.BoneCount;
    binding.BoneIndices.fill(kInvalidHumanBoneIndex);
    binding.RetargetRotations.fill(Mathematics::Quaternion::Identity());

    for (const HumanoidBoneMapping& mapping : rig.BoneMap())
    {
        if (!IsValidAnatomicalBone(mapping.Canonical))
            continue;
        const uint32 sourceIndex = rig.ResolveSourceBone(mapping, skeleton);
        if (sourceIndex == kInvalidHumanBoneIndex || sourceIndex >= skeleton.BoneCount)
            continue;

        const size_t slot = static_cast<size_t>(mapping.Canonical);
        if (binding.BoneIndices[slot] == kInvalidHumanBoneIndex)
            ++binding.MappedBoneCount;
        binding.BoneIndices[slot] = sourceIndex;
        binding.RetargetRotations[slot] = SanitizeQuaternion(mapping.RetargetPoseRotation);
    }

    return binding;
}

bool HumanoidSkeletonBinding::IsMapped(HumanBone bone) const
{
    return GetBoneIndex(bone) != kInvalidHumanBoneIndex;
}

uint32 HumanoidSkeletonBinding::GetBoneIndex(HumanBone bone) const
{
    if (!IsValidAnatomicalBone(bone))
        return kInvalidHumanBoneIndex;
    return BoneIndices[static_cast<size_t>(bone)];
}

bool HumanoidSkeletonBinding::IsValidFor(uint32 skeletonBoneCount) const
{
    for (size_t i = 1u; i < kCanonicalHumanBoneCount; ++i)
    {
        if (BoneIndices[i] != kInvalidHumanBoneIndex && BoneIndices[i] >= skeletonBoneCount)
            return false;
    }
    return true;
}

void CanonicalHumanoidPose::Reset()
{
    LocalRotations.fill(Mathematics::Quaternion::Identity());
    LocalPositions.fill(Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    HasRotation.fill(0u);
    HasPosition.fill(0u);
    RootTranslation = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    HasRootTranslation = false;
}

void CanonicalHumanoidPose::Sanitize()
{
    for (size_t i = 0u; i < kCanonicalHumanBoneCount; ++i)
    {
        LocalRotations[i] = SanitizeQuaternion(LocalRotations[i]);
        LocalPositions[i] = SanitizeVector3(LocalPositions[i]);
    }
    LocalRotations[0] = Mathematics::Quaternion::Identity();
    LocalPositions[0] = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    HasRotation[0] = 0u;
    HasPosition[0] = 0u;
    RootTranslation = SanitizeVector3(RootTranslation);
}

void CanonicalHumanoidPose::SetRotation(HumanBone bone, const Mathematics::Quaternion& rotation)
{
    if (!IsValidAnatomicalBone(bone))
        return;
    const size_t slot = static_cast<size_t>(bone);
    LocalRotations[slot] = SanitizeQuaternion(rotation);
    HasRotation[slot] = 1u;
}

void CanonicalHumanoidPose::SetPosition(HumanBone bone, const Mathematics::Vector3& position)
{
    if (!IsValidAnatomicalBone(bone))
        return;
    if (!IsValidPosition(position))
        return;
    const size_t slot = static_cast<size_t>(bone);
    LocalPositions[slot] = position;
    HasPosition[slot] = 1u;
}

void CanonicalHumanoidPose::SetRootTranslation(const Mathematics::Vector3& translation)
{
    if (!IsValidPosition(translation))
        return;
    RootTranslation = translation;
    HasRootTranslation = true;
}

Mathematics::Quaternion CanonicalHumanoidPose::GetRotation(HumanBone bone) const
{
    if (!IsValidAnatomicalBone(bone))
        return Mathematics::Quaternion::Identity();
    return LocalRotations[static_cast<size_t>(bone)];
}

Mathematics::Vector3 CanonicalHumanoidPose::GetPosition(HumanBone bone) const
{
    if (!IsValidAnatomicalBone(bone))
        return Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    return LocalPositions[static_cast<size_t>(bone)];
}

void CanonicalHumanoidPose::ExtractFromAnimationPose(const AnimationPose& pose,
                                                     const HumanoidSkeletonBinding& binding,
                                                     CanonicalHumanoidPose& outCanonical)
{
    outCanonical.Reset();
    for (size_t i = 1u; i < kCanonicalHumanBoneCount; ++i)
    {
        const uint32 sourceIndex = binding.BoneIndices[i];
        if (sourceIndex == kInvalidHumanBoneIndex || sourceIndex >= pose.BoneCount)
            continue;

        if (sourceIndex < pose.Rotations.size())
        {
            const Mathematics::Quaternion retarget = SanitizeQuaternion(binding.RetargetRotations[i]);
            const Mathematics::Quaternion local = SanitizeQuaternion(pose.Rotations[sourceIndex]);
            outCanonical.LocalRotations[i] = SanitizeQuaternion(retarget * local);
            outCanonical.HasRotation[i] = 1u;
        }
        if (sourceIndex < pose.Positions.size() && IsValidPosition(pose.Positions[sourceIndex]))
        {
            outCanonical.LocalPositions[i] = pose.Positions[sourceIndex];
            outCanonical.HasPosition[i] = 1u;
            if (i == static_cast<size_t>(HumanBone::Hips))
            {
                outCanonical.RootTranslation = pose.Positions[sourceIndex];
                outCanonical.HasRootTranslation = true;
            }
        }
    }
}

void CanonicalHumanoidPose::ApplyToAnimationPose(const CanonicalHumanoidPose& canonical,
                                                 const HumanoidSkeletonBinding& binding,
                                                 AnimationPose& inOutPose)
{
    for (size_t i = 1u; i < kCanonicalHumanBoneCount; ++i)
    {
        const uint32 sourceIndex = binding.BoneIndices[i];
        if (sourceIndex == kInvalidHumanBoneIndex || sourceIndex >= inOutPose.BoneCount)
            continue;

        if (canonical.HasRotation[i] != 0u && sourceIndex < inOutPose.Rotations.size())
        {
            const Mathematics::Quaternion retargetInv = SanitizeQuaternion(binding.RetargetRotations[i]).Conjugated();
            const Mathematics::Quaternion canonicalRot = SanitizeQuaternion(canonical.LocalRotations[i]);
            inOutPose.Rotations[sourceIndex] = SanitizeQuaternion(retargetInv * canonicalRot);
        }

        if (sourceIndex < inOutPose.Positions.size())
        {
            if (canonical.HasPosition[i] != 0u && IsValidPosition(canonical.LocalPositions[i]))
            {
                inOutPose.Positions[sourceIndex] = canonical.LocalPositions[i];
            }
            else if (i == static_cast<size_t>(HumanBone::Hips) &&
                     canonical.HasRootTranslation &&
                     IsValidPosition(canonical.RootTranslation))
            {
                inOutPose.Positions[sourceIndex] = canonical.RootTranslation;
            }
        }
    }
}

void CanonicalHumanoidPose::Blend(const CanonicalHumanoidPose& a,
                                  const CanonicalHumanoidPose& b,
                                  float weight,
                                  CanonicalHumanoidPose& outResult)
{
    const float t = ClampUnitWeight(weight);
    const float invT = 1.0f - t;

    outResult.Reset();
    for (size_t i = 1u; i < kCanonicalHumanBoneCount; ++i)
    {
        const bool hasRotA = a.HasRotation[i] != 0u;
        const bool hasRotB = b.HasRotation[i] != 0u;
        if (hasRotA || hasRotB)
        {
            const Mathematics::Quaternion qa = hasRotA ? SanitizeQuaternion(a.LocalRotations[i]) : Mathematics::Quaternion::Identity();
            const Mathematics::Quaternion qb = hasRotB ? SanitizeQuaternion(b.LocalRotations[i]) : Mathematics::Quaternion::Identity();
            outResult.LocalRotations[i] = SanitizeQuaternion(Mathematics::Quaternion::Slerp(qa, qb, t));
            outResult.HasRotation[i] = 1u;
        }

        const bool hasPosA = a.HasPosition[i] != 0u;
        const bool hasPosB = b.HasPosition[i] != 0u;
        if (hasPosA || hasPosB)
        {
            const Mathematics::Vector3 pa = hasPosA ? SanitizeVector3(a.LocalPositions[i]) : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
            const Mathematics::Vector3 pb = hasPosB ? SanitizeVector3(b.LocalPositions[i]) : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
            outResult.LocalPositions[i] = pa * invT + pb * t;
            outResult.HasPosition[i] = 1u;
        }
    }

    if (a.HasRootTranslation || b.HasRootTranslation)
    {
        const Mathematics::Vector3 ra = a.HasRootTranslation ? SanitizeVector3(a.RootTranslation) : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        const Mathematics::Vector3 rb = b.HasRootTranslation ? SanitizeVector3(b.RootTranslation) : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        outResult.RootTranslation = ra * invT + rb * t;
        outResult.HasRootTranslation = true;
    }
}

} // namespace GameEngine::Animation
