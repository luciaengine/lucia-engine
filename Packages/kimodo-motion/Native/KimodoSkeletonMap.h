#pragma once

#include "Animation/AnimationPose.h"
#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::KimodoMotion
{

/// Supported clean-room skeleton schemas (SMPL-X is explicitly excluded).
enum class KimodoSkeletonKind : uint8
{
    Soma = 0,
    G1
};

/// Joint count constants for the two clean-room skeleton schemas.
inline constexpr size_t kSomaFullJointCount = 77u;
inline constexpr size_t kSomaCoreJointCount = 30u;
inline constexpr size_t kG1JointCount = 34u;

/// Metadata for a single joint in the SOMA (77/30-joint) or G1 (34-joint) rest hierarchy.
struct KimodoJointDescriptor
{
    int32 Index = -1;
    int32 ParentIndex = -1;
    const char* Name = "";
    Animation::HumanBone MappedBone = Animation::HumanBone::None;
    Mathematics::Vector3 RestOffset{};
    bool IsCore30 = false;
};

/// Single joint sample emitted by a Kimodo-compatible motion source.
struct KimodoJointSample
{
    std::string JointName;
    Mathematics::Quaternion LocalRotation;
    Mathematics::Vector3 LocalPosition;
    bool HasPosition = false;
};

/// One frame of root + joint samples from a SOMA or G1 skeleton.
struct KimodoJointFrame
{
    KimodoSkeletonKind Kind = KimodoSkeletonKind::Soma;
    Mathematics::Vector3 RootTranslation;
    bool HasRootTranslation = false;
    std::vector<KimodoJointSample> Joints;
};

/// Optional coordinate basis conversion into Lucia's left-handed +Y-up/+Z-forward frame.
struct KimodoBasisOptions
{
    bool FlipZAxis = false;
};

/// Provider seam for pluggable out-of-process or native motion backends.
class IKimodoMotionProvider
{
  public:
    virtual ~IKimodoMotionProvider() = default;
    virtual KimodoSkeletonKind GetSkeletonKind() const = 0;
    virtual bool EvaluateFrame(float timeSeconds, KimodoJointFrame& outFrame) const = 0;
};

/// Returns the complete 77-joint SOMA descriptor table (30 joints flagged IsCore30).
std::span<const KimodoJointDescriptor> GetSomaJointTable();

/// Returns the complete 34-joint G1 humanoid robot descriptor table.
std::span<const KimodoJointDescriptor> GetG1JointTable();

/// Returns the descriptor table for the selected skeleton schema.
std::span<const KimodoJointDescriptor> GetKimodoJointTable(KimodoSkeletonKind kind);

/// Returns the number of core joints for `kind` (30 for SOMA core, 34 for G1).
size_t GetKimodoJointCount(KimodoSkeletonKind kind, bool core30Only);

/// Maps a SOMA or G1 joint name to canonical HumanBone, or HumanBone::None if unrecognized.
Animation::HumanBone MapKimodoJointToHumanBone(KimodoSkeletonKind kind, std::string_view jointName);

/// Returns the primary joint name in `kind` corresponding to `bone`, or empty view if unmapped.
std::string_view MapHumanBoneToKimodoJoint(KimodoSkeletonKind kind, Animation::HumanBone bone);

/// Converts a KimodoJointFrame into a sanitized CanonicalHumanoidPose.
/// Returns the number of recognized canonical joints written.
size_t MapKimodoFrameToCanonicalPose(const KimodoJointFrame& frame,
                                     const KimodoBasisOptions& options,
                                     Animation::CanonicalHumanoidPose& outPose);

/// Converts a CanonicalHumanoidPose into a SOMA (77 or 30 joint) or G1 (34 joint) frame.
/// Returns the number of joint samples emitted.
size_t MapCanonicalPoseToKimodoFrame(const Animation::CanonicalHumanoidPose& pose,
                                     KimodoSkeletonKind kind,
                                     const KimodoBasisOptions& options,
                                     bool core30Only,
                                     KimodoJointFrame& outFrame);

/// Populates a clean-room SkeletonData hierarchy for `kind` suitable for SkeletonStore.
void BuildKimodoSkeletonData(KimodoSkeletonKind kind,
                             bool core30Only,
                             Animation::SkeletonData& outSkeleton);

/// Writes a CanonicalHumanoidPose onto an AnimationPose laid out for `skeleton`.
/// Bones are matched by name via MapKimodoJointToHumanBone and canonical fallback names.
size_t ApplyCanonicalPoseToSkeletonPose(const Animation::CanonicalHumanoidPose& pose,
                                        const Animation::SkeletonData& skeleton,
                                        KimodoSkeletonKind kind,
                                        Animation::AnimationPose& outAnimPose);

} // namespace GameEngine::KimodoMotion
