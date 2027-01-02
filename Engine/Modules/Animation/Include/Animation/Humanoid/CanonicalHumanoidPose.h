#pragma once

#include "Animation/AnimationPose.h"
#include "Animation/HumanBone.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>

namespace GameEngine::Animation
{

class HumanoidRig;
struct SkeletonData;

/// Number of enum slots in HumanBone, including HumanBone::None at index 0.
inline constexpr size_t kCanonicalHumanBoneCount = static_cast<size_t>(HumanBone::Count);

/// Number of anatomical humanoid bones (slots 1..HumanBone::Count-1).
inline constexpr size_t kAnatomicalHumanBoneCount = kCanonicalHumanBoneCount - 1u;

/// Sentinel for an unmapped canonical bone slot.
inline constexpr uint32 kInvalidHumanBoneIndex = ~0u;

/// Pre-resolved mapping from canonical HumanBone slots to source skeleton indices.
/// Slot 0 (HumanBone::None) is always unmapped.
struct HumanoidSkeletonBinding
{
    std::array<uint32, kCanonicalHumanBoneCount> BoneIndices = []() constexpr
    {
        std::array<uint32, kCanonicalHumanBoneCount> values{};
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = kInvalidHumanBoneIndex;
        return values;
    }();
    std::array<Mathematics::Quaternion, kCanonicalHumanBoneCount> RetargetRotations{};
    uint32 SourceBoneCount = 0;
    uint32 MappedBoneCount = 0;

    /// Resolve every mapping entry in `rig` against `skeleton`.
    static HumanoidSkeletonBinding Resolve(const HumanoidRig& rig, const SkeletonData& skeleton);

    bool IsMapped(HumanBone bone) const;
    uint32 GetBoneIndex(HumanBone bone) const;
    bool IsValidFor(uint32 skeletonBoneCount) const;
};

/// Canonical local-space pose indexed by HumanBone slot (Y-up, +Z forward, meters).
/// Motion generators, procedural animators, and retarget bridges share this contract.
struct CanonicalHumanoidPose
{
    std::array<Mathematics::Quaternion, kCanonicalHumanBoneCount> LocalRotations{};
    std::array<Mathematics::Vector3, kCanonicalHumanBoneCount> LocalPositions{};
    std::array<uint8, kCanonicalHumanBoneCount> HasRotation = {};
    std::array<uint8, kCanonicalHumanBoneCount> HasPosition = {};
    Mathematics::Vector3 RootTranslation;
    bool HasRootTranslation = false;

    void Reset();
    void Sanitize();

    void SetRotation(HumanBone bone, const Mathematics::Quaternion& rotation);
    void SetPosition(HumanBone bone, const Mathematics::Vector3& position);
    void SetRootTranslation(const Mathematics::Vector3& translation);

    Mathematics::Quaternion GetRotation(HumanBone bone) const;
    Mathematics::Vector3 GetPosition(HumanBone bone) const;

    /// Extract every mapped bone from `pose` into `outCanonical`, applying RetargetRotations.
    static void ExtractFromAnimationPose(const AnimationPose& pose,
                                         const HumanoidSkeletonBinding& binding,
                                         CanonicalHumanoidPose& outCanonical);

    /// Write authored canonical bone channels back into `inOutPose`.
    /// Unmapped bones and channels without presence flags stay untouched.
    static void ApplyToAnimationPose(const CanonicalHumanoidPose& canonical,
                                     const HumanoidSkeletonBinding& binding,
                                     AnimationPose& inOutPose);

    /// Blend two canonical poses by `weight`, clamped to [0, 1].
    static void Blend(const CanonicalHumanoidPose& a,
                      const CanonicalHumanoidPose& b,
                      float weight,
                      CanonicalHumanoidPose& outResult);
};

} // namespace GameEngine::Animation
