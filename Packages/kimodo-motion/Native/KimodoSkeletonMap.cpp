#include "KimodoSkeletonMap.h"

#include "Mathematics/Matrix4x4.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace GameEngine::KimodoMotion
{
namespace
{

using Animation::HumanBone;
using Mathematics::Vector3;

// Complete clean-room 77-joint SOMA layout (30 joints marked core30 = true).
// Parent indices strictly precede their children. Distances are in meters, Y-up.
constexpr std::array<KimodoJointDescriptor, kSomaFullJointCount> kSomaJointTable = {{
    // Core body & head (0..21)
    {0, -1, "Hips", HumanBone::Hips, {0.0f, 0.96f, 0.0f}, true},
    {1, 0, "Spine1", HumanBone::Spine, {0.0f, 0.10f, 0.0f}, true},
    {2, 1, "Spine2", HumanBone::Chest, {0.0f, 0.13f, 0.0f}, true},
    {3, 2, "Chest", HumanBone::UpperChest, {0.0f, 0.14f, 0.0f}, true},
    {4, 3, "Neck1", HumanBone::Neck, {0.0f, 0.15f, 0.0f}, true},
    {5, 4, "Neck2", HumanBone::None, {0.0f, 0.06f, 0.0f}, true},
    {6, 5, "Head", HumanBone::Head, {0.0f, 0.08f, 0.01f}, true},
    {7, 6, "HeadEnd", HumanBone::None, {0.0f, 0.18f, 0.0f}, true},
    {8, 6, "Jaw", HumanBone::Jaw, {0.0f, 0.02f, 0.08f}, true},
    {9, 6, "LeftEye", HumanBone::LeftEye, {-0.032f, 0.075f, 0.085f}, true},
    {10, 6, "RightEye", HumanBone::RightEye, {0.032f, 0.075f, 0.085f}, true},

    // Core shoulders & arms (11..18)
    {11, 3, "LeftShoulder", HumanBone::LeftShoulder, {-0.055f, 0.11f, 0.0f}, true},
    {12, 11, "LeftArm", HumanBone::LeftUpperArm, {-0.135f, -0.01f, 0.0f}, true},
    {13, 12, "LeftForeArm", HumanBone::LeftLowerArm, {-0.28f, 0.0f, 0.0f}, true},
    {14, 13, "LeftHand", HumanBone::LeftHand, {-0.25f, 0.0f, 0.0f}, true},
    {15, 3, "RightShoulder", HumanBone::RightShoulder, {0.055f, 0.11f, 0.0f}, true},
    {16, 15, "RightArm", HumanBone::RightUpperArm, {0.135f, -0.01f, 0.0f}, true},
    {17, 16, "RightForeArm", HumanBone::RightLowerArm, {0.28f, 0.0f, 0.0f}, true},
    {18, 17, "RightHand", HumanBone::RightHand, {0.25f, 0.0f, 0.0f}, true},

    // Core legs & feet (19..28)
    {19, 0, "LeftUpLeg", HumanBone::LeftUpperLeg, {-0.095f, -0.04f, 0.0f}, true},
    {20, 19, "LeftLeg", HumanBone::LeftLowerLeg, {0.0f, -0.44f, 0.0f}, true},
    {21, 20, "LeftFoot", HumanBone::LeftFoot, {0.0f, -0.42f, 0.0f}, true},
    {22, 21, "LeftToeBase", HumanBone::LeftToes, {0.0f, -0.06f, 0.13f}, true},
    {23, 22, "LeftToeEnd", HumanBone::None, {0.0f, 0.0f, 0.07f}, true},
    {24, 0, "RightUpLeg", HumanBone::RightUpperLeg, {0.095f, -0.04f, 0.0f}, true},
    {25, 24, "RightLeg", HumanBone::RightLowerLeg, {0.0f, -0.44f, 0.0f}, true},
    {26, 25, "RightFoot", HumanBone::RightFoot, {0.0f, -0.42f, 0.0f}, true},
    {27, 26, "RightToeBase", HumanBone::RightToes, {0.0f, -0.06f, 0.13f}, true},
    {28, 27, "RightToeEnd", HumanBone::None, {0.0f, 0.0f, 0.07f}, true},
    {29, 0, "PelvisAux", HumanBone::None, {0.0f, 0.0f, 0.0f}, true},

    // Left fingers (30..49)
    {30, 14, "LeftHandThumbMetacarpal", HumanBone::None, {-0.025f, -0.01f, 0.03f}, false},
    {31, 30, "LeftHandThumb1", HumanBone::LeftThumbProximal, {-0.025f, -0.005f, 0.025f}, false},
    {32, 31, "LeftHandThumb2", HumanBone::LeftThumbIntermediate, {-0.025f, 0.0f, 0.02f}, false},
    {33, 32, "LeftHandThumb3", HumanBone::LeftThumbDistal, {-0.020f, 0.0f, 0.015f}, false},
    {34, 14, "LeftHandIndexMetacarpal", HumanBone::None, {-0.045f, 0.0f, 0.03f}, false},
    {35, 34, "LeftHandIndex1", HumanBone::LeftIndexProximal, {-0.035f, 0.0f, 0.005f}, false},
    {36, 35, "LeftHandIndex2", HumanBone::LeftIndexIntermediate, {-0.030f, 0.0f, 0.0f}, false},
    {37, 36, "LeftHandIndex3", HumanBone::LeftIndexDistal, {-0.022f, 0.0f, 0.0f}, false},
    {38, 14, "LeftHandMiddleMetacarpal", HumanBone::None, {-0.045f, 0.0f, 0.01f}, false},
    {39, 38, "LeftHandMiddle1", HumanBone::LeftMiddleProximal, {-0.038f, 0.0f, 0.0f}, false},
    {40, 39, "LeftHandMiddle2", HumanBone::LeftMiddleIntermediate, {-0.033f, 0.0f, 0.0f}, false},
    {41, 40, "LeftHandMiddle3", HumanBone::LeftMiddleDistal, {-0.024f, 0.0f, 0.0f}, false},
    {42, 14, "LeftHandRingMetacarpal", HumanBone::None, {-0.043f, 0.0f, -0.01f}, false},
    {43, 42, "LeftHandRing1", HumanBone::LeftRingProximal, {-0.035f, 0.0f, 0.0f}, false},
    {44, 43, "LeftHandRing2", HumanBone::LeftRingIntermediate, {-0.030f, 0.0f, 0.0f}, false},
    {45, 44, "LeftHandRing3", HumanBone::LeftRingDistal, {-0.022f, 0.0f, 0.0f}, false},
    {46, 14, "LeftHandPinkyMetacarpal", HumanBone::None, {-0.040f, 0.0f, -0.028f}, false},
    {47, 46, "LeftHandPinky1", HumanBone::LeftLittleProximal, {-0.028f, 0.0f, 0.0f}, false},
    {48, 47, "LeftHandPinky2", HumanBone::LeftLittleIntermediate, {-0.024f, 0.0f, 0.0f}, false},
    {49, 48, "LeftHandPinky3", HumanBone::LeftLittleDistal, {-0.018f, 0.0f, 0.0f}, false},

    // Right fingers (50..69)
    {50, 18, "RightHandThumbMetacarpal", HumanBone::None, {0.025f, -0.01f, 0.03f}, false},
    {51, 50, "RightHandThumb1", HumanBone::RightThumbProximal, {0.025f, -0.005f, 0.025f}, false},
    {52, 51, "RightHandThumb2", HumanBone::RightThumbIntermediate, {0.025f, 0.0f, 0.02f}, false},
    {53, 52, "RightHandThumb3", HumanBone::RightThumbDistal, {0.020f, 0.0f, 0.015f}, false},
    {54, 18, "RightHandIndexMetacarpal", HumanBone::None, {0.045f, 0.0f, 0.03f}, false},
    {55, 54, "RightHandIndex1", HumanBone::RightIndexProximal, {0.035f, 0.0f, 0.005f}, false},
    {56, 55, "RightHandIndex2", HumanBone::RightIndexIntermediate, {0.030f, 0.0f, 0.0f}, false},
    {57, 56, "RightHandIndex3", HumanBone::RightIndexDistal, {0.022f, 0.0f, 0.0f}, false},
    {58, 18, "RightHandMiddleMetacarpal", HumanBone::None, {0.045f, 0.0f, 0.01f}, false},
    {59, 58, "RightHandMiddle1", HumanBone::RightMiddleProximal, {0.038f, 0.0f, 0.0f}, false},
    {60, 59, "RightHandMiddle2", HumanBone::RightMiddleIntermediate, {0.033f, 0.0f, 0.0f}, false},
    {61, 60, "RightHandMiddle3", HumanBone::RightMiddleDistal, {0.024f, 0.0f, 0.0f}, false},
    {62, 18, "RightHandRingMetacarpal", HumanBone::None, {0.043f, 0.0f, -0.01f}, false},
    {63, 62, "RightHandRing1", HumanBone::RightRingProximal, {0.035f, 0.0f, 0.0f}, false},
    {64, 63, "RightHandRing2", HumanBone::RightRingIntermediate, {0.030f, 0.0f, 0.0f}, false},
    {65, 64, "RightHandRing3", HumanBone::RightRingDistal, {0.022f, 0.0f, 0.0f}, false},
    {66, 18, "RightHandPinkyMetacarpal", HumanBone::None, {0.040f, 0.0f, -0.028f}, false},
    {67, 66, "RightHandPinky1", HumanBone::RightLittleProximal, {0.028f, 0.0f, 0.0f}, false},
    {68, 67, "RightHandPinky2", HumanBone::RightLittleIntermediate, {0.024f, 0.0f, 0.0f}, false},
    {69, 68, "RightHandPinky3", HumanBone::RightLittleDistal, {0.018f, 0.0f, 0.0f}, false},

    // Auxiliary twist / corrective joints (70..76)
    {70, 12, "LeftArmTwist", HumanBone::None, {-0.14f, 0.0f, 0.0f}, false},
    {71, 13, "LeftForeArmTwist", HumanBone::None, {-0.125f, 0.0f, 0.0f}, false},
    {72, 16, "RightArmTwist", HumanBone::None, {0.14f, 0.0f, 0.0f}, false},
    {73, 17, "RightForeArmTwist", HumanBone::None, {0.125f, 0.0f, 0.0f}, false},
    {74, 19, "LeftUpLegTwist", HumanBone::None, {0.0f, -0.22f, 0.0f}, false},
    {75, 24, "RightUpLegTwist", HumanBone::None, {0.0f, -0.22f, 0.0f}, false},
    {76, 2, "SpineTwist", HumanBone::None, {0.0f, 0.06f, 0.0f}, false},
}};

// Complete clean-room 34-joint G1 humanoid robot link hierarchy.
constexpr std::array<KimodoJointDescriptor, kG1JointCount> kG1JointTable = {{
    {0, -1, "pelvis", HumanBone::Hips, {0.0f, 0.78f, 0.0f}, true},
    {1, 0, "waist_yaw_link", HumanBone::Spine, {0.0f, 0.07f, 0.0f}, true},
    {2, 1, "waist_roll_link", HumanBone::Chest, {0.0f, 0.08f, 0.0f}, true},
    {3, 2, "torso_link", HumanBone::UpperChest, {0.0f, 0.14f, 0.0f}, true},
    {4, 3, "head_link", HumanBone::Head, {0.0f, 0.23f, 0.01f}, true},
    {5, 3, "imu_link", HumanBone::None, {0.0f, 0.05f, 0.0f}, true},

    {6, 0, "left_hip_pitch_link", HumanBone::None, {-0.085f, -0.02f, 0.0f}, true},
    {7, 6, "left_hip_roll_link", HumanBone::None, {-0.03f, -0.03f, 0.0f}, true},
    {8, 7, "left_hip_yaw_link", HumanBone::LeftUpperLeg, {0.0f, -0.04f, 0.0f}, true},
    {9, 8, "left_knee_link", HumanBone::LeftLowerLeg, {0.0f, -0.34f, 0.0f}, true},
    {10, 9, "left_ankle_pitch_link", HumanBone::LeftFoot, {0.0f, -0.31f, 0.0f}, true},
    {11, 10, "left_ankle_roll_link", HumanBone::LeftToes, {0.0f, -0.04f, 0.09f}, true},

    {12, 0, "right_hip_pitch_link", HumanBone::None, {0.085f, -0.02f, 0.0f}, true},
    {13, 12, "right_hip_roll_link", HumanBone::None, {0.03f, -0.03f, 0.0f}, true},
    {14, 13, "right_hip_yaw_link", HumanBone::RightUpperLeg, {0.0f, -0.04f, 0.0f}, true},
    {15, 14, "right_knee_link", HumanBone::RightLowerLeg, {0.0f, -0.34f, 0.0f}, true},
    {16, 15, "right_ankle_pitch_link", HumanBone::RightFoot, {0.0f, -0.31f, 0.0f}, true},
    {17, 16, "right_ankle_roll_link", HumanBone::RightToes, {0.0f, -0.04f, 0.09f}, true},

    {18, 3, "left_shoulder_pitch_link", HumanBone::LeftShoulder, {-0.145f, 0.12f, 0.0f}, true},
    {19, 18, "left_shoulder_roll_link", HumanBone::LeftUpperArm, {-0.045f, -0.01f, 0.0f}, true},
    {20, 19, "left_shoulder_yaw_link", HumanBone::None, {-0.06f, 0.0f, 0.0f}, true},
    {21, 20, "left_elbow_link", HumanBone::LeftLowerArm, {-0.18f, 0.0f, 0.0f}, true},
    {22, 21, "left_wrist_roll_link", HumanBone::None, {-0.12f, 0.0f, 0.0f}, true},
    {23, 22, "left_wrist_pitch_link", HumanBone::None, {-0.06f, 0.0f, 0.0f}, true},
    {24, 23, "left_wrist_yaw_link", HumanBone::LeftHand, {-0.04f, 0.0f, 0.0f}, true},
    {25, 24, "left_hand_palm_link", HumanBone::None, {-0.05f, 0.0f, 0.0f}, true},

    {26, 3, "right_shoulder_pitch_link", HumanBone::RightShoulder, {0.145f, 0.12f, 0.0f}, true},
    {27, 26, "right_shoulder_roll_link", HumanBone::RightUpperArm, {0.045f, -0.01f, 0.0f}, true},
    {28, 27, "right_shoulder_yaw_link", HumanBone::None, {0.06f, 0.0f, 0.0f}, true},
    {29, 28, "right_elbow_link", HumanBone::RightLowerArm, {0.18f, 0.0f, 0.0f}, true},
    {30, 29, "right_wrist_roll_link", HumanBone::None, {0.12f, 0.0f, 0.0f}, true},
    {31, 30, "right_wrist_pitch_link", HumanBone::None, {0.06f, 0.0f, 0.0f}, true},
    {32, 31, "right_wrist_yaw_link", HumanBone::RightHand, {0.04f, 0.0f, 0.0f}, true},
    {33, 32, "right_hand_palm_link", HumanBone::None, {0.05f, 0.0f, 0.0f}, true},
}};

static_assert(kSomaJointTable.size() == 77u, "SOMA joint table must contain exactly 77 entries");
static_assert(kG1JointTable.size() == 34u, "G1 joint table must contain exactly 34 entries");

Vector3 ConvertPosition(const Vector3& pos, const KimodoBasisOptions& options)
{
    return options.FlipZAxis ? Vector3(pos.x, pos.y, -pos.z) : pos;
}

Mathematics::Quaternion ConvertRotation(const Mathematics::Quaternion& rot, const KimodoBasisOptions& options)
{
    if (!options.FlipZAxis)
        return rot;
    const glm::quat& q = rot.GetGLM();
    // Mirroring Z flips handedness: negate x and y components while keeping z and w.
    return Mathematics::Quaternion(q.w, -q.x, -q.y, q.z);
}

void WriteMat4ColumnMajor(const glm::mat4& m, float* dst)
{
    std::memcpy(dst, &m[0][0], sizeof(float) * 16u);
}

} // namespace

std::span<const KimodoJointDescriptor> GetSomaJointTable()
{
    return kSomaJointTable;
}

std::span<const KimodoJointDescriptor> GetG1JointTable()
{
    return kG1JointTable;
}

std::span<const KimodoJointDescriptor> GetKimodoJointTable(KimodoSkeletonKind kind)
{
    return (kind == KimodoSkeletonKind::G1) ? GetG1JointTable() : GetSomaJointTable();
}

size_t GetKimodoJointCount(KimodoSkeletonKind kind, bool core30Only)
{
    if (kind == KimodoSkeletonKind::G1)
        return kG1JointCount;
    return core30Only ? kSomaCoreJointCount : kSomaFullJointCount;
}

HumanBone MapKimodoJointToHumanBone(KimodoSkeletonKind kind, std::string_view jointName)
{
    if (jointName.starts_with("smplx_") || jointName.starts_with("SMPLX_"))
        return HumanBone::None;

    const auto table = GetKimodoJointTable(kind);
    for (const KimodoJointDescriptor& row : table)
    {
        if (jointName == row.Name)
            return row.MappedBone;
    }

    // Legacy alias compatibility for earlier SOMA exports.
    if (kind == KimodoSkeletonKind::Soma && jointName == "Neck")
        return HumanBone::Neck;

    return HumanBone::None;
}

std::string_view MapHumanBoneToKimodoJoint(KimodoSkeletonKind kind, HumanBone bone)
{
    if (bone == HumanBone::None)
        return {};
    const auto table = GetKimodoJointTable(kind);
    for (const KimodoJointDescriptor& row : table)
    {
        if (row.MappedBone == bone)
            return row.Name;
    }
    return {};
}

size_t MapKimodoFrameToCanonicalPose(const KimodoJointFrame& frame,
                                     const KimodoBasisOptions& options,
                                     Animation::CanonicalHumanoidPose& outPose)
{
    outPose.Reset();
    if (frame.HasRootTranslation)
        outPose.SetRootTranslation(ConvertPosition(frame.RootTranslation, options));

    size_t mapped = 0u;
    for (const KimodoJointSample& joint : frame.Joints)
    {
        const HumanBone bone = MapKimodoJointToHumanBone(frame.Kind, joint.JointName);
        if (bone == HumanBone::None)
            continue;
        outPose.SetRotation(bone, ConvertRotation(joint.LocalRotation, options));
        if (joint.HasPosition)
            outPose.SetPosition(bone, ConvertPosition(joint.LocalPosition, options));
        ++mapped;
    }

    outPose.Sanitize();
    return mapped;
}

size_t MapCanonicalPoseToKimodoFrame(const Animation::CanonicalHumanoidPose& pose,
                                     KimodoSkeletonKind kind,
                                     const KimodoBasisOptions& options,
                                     bool core30Only,
                                     KimodoJointFrame& outFrame)
{
    outFrame.Kind = kind;
    outFrame.HasRootTranslation = pose.HasRootTranslation;
    outFrame.RootTranslation = pose.HasRootTranslation
        ? ConvertPosition(pose.RootTranslation, options)
        : Vector3{};
    outFrame.Joints.clear();

    const auto table = GetKimodoJointTable(kind);
    outFrame.Joints.reserve(GetKimodoJointCount(kind, core30Only));

    size_t emitted = 0u;
    for (const KimodoJointDescriptor& row : table)
    {
        if (kind == KimodoSkeletonKind::Soma && core30Only && !row.IsCore30)
            continue;

        KimodoJointSample sample;
        sample.JointName = row.Name;
        if (row.MappedBone != HumanBone::None)
        {
            const size_t slot = static_cast<size_t>(row.MappedBone);
            sample.LocalRotation = pose.HasRotation[slot]
                ? ConvertRotation(pose.GetRotation(row.MappedBone), options)
                : Mathematics::Quaternion::Identity();
            if (pose.HasPosition[slot])
            {
                sample.LocalPosition = ConvertPosition(pose.GetPosition(row.MappedBone), options);
                sample.HasPosition = true;
            }
            else
            {
                sample.LocalPosition = ConvertPosition(row.RestOffset, options);
                sample.HasPosition = true;
            }
        }
        else
        {
            sample.LocalRotation = Mathematics::Quaternion::Identity();
            sample.LocalPosition = ConvertPosition(row.RestOffset, options);
            sample.HasPosition = true;
        }
        outFrame.Joints.push_back(std::move(sample));
        ++emitted;
    }

    return emitted;
}

void BuildKimodoSkeletonData(KimodoSkeletonKind kind,
                             bool core30Only,
                             Animation::SkeletonData& outSkeleton)
{
    outSkeleton = Animation::SkeletonData{};
    const auto table = GetKimodoJointTable(kind);

    std::vector<const KimodoJointDescriptor*> active;
    active.reserve(GetKimodoJointCount(kind, core30Only));
    std::vector<int32> remap(table.size(), -1);

    for (size_t i = 0u; i < table.size(); ++i)
    {
        if (kind == KimodoSkeletonKind::Soma && core30Only && !table[i].IsCore30)
            continue;
        remap[i] = static_cast<int32>(active.size());
        active.push_back(&table[i]);
    }

    const uint32 count = static_cast<uint32>(active.size());
    outSkeleton.BoneCount = count;
    outSkeleton.SkinJointCount = count;
    outSkeleton.Parent.assign(count, -1);
    outSkeleton.RestTranslation.assign(static_cast<size_t>(count) * 3u, 0.0f);
    outSkeleton.RestRotation.assign(static_cast<size_t>(count) * 4u, 0.0f);
    outSkeleton.RestScale.assign(static_cast<size_t>(count) * 3u, 1.0f);
    outSkeleton.RestLocalMatrix.assign(static_cast<size_t>(count) * 16u, 0.0f);
    outSkeleton.BindPose.assign(static_cast<size_t>(count) * 16u, 0.0f);
    outSkeleton.InverseBind.assign(static_cast<size_t>(count) * 16u, 0.0f);
    outSkeleton.BoneNames.resize(count);
    outSkeleton.JointNodes.resize(count);

    std::vector<glm::mat4> worldBind(count, glm::mat4(1.0f));
    for (uint32 i = 0u; i < count; ++i)
    {
        const KimodoJointDescriptor* desc = active[i];
        int32 parent = -1;
        if (desc->ParentIndex >= 0 && static_cast<size_t>(desc->ParentIndex) < remap.size())
            parent = remap[static_cast<size_t>(desc->ParentIndex)];
        outSkeleton.Parent[i] = parent;
        outSkeleton.BoneNames[i] = desc->Name;
        outSkeleton.JointNodes[i] = i;

        outSkeleton.RestTranslation[static_cast<size_t>(i) * 3u + 0u] = desc->RestOffset.x;
        outSkeleton.RestTranslation[static_cast<size_t>(i) * 3u + 1u] = desc->RestOffset.y;
        outSkeleton.RestTranslation[static_cast<size_t>(i) * 3u + 2u] = desc->RestOffset.z;
        outSkeleton.RestRotation[static_cast<size_t>(i) * 4u + 3u] = 1.0f;

        const glm::mat4 localMat = glm::translate(
            glm::mat4(1.0f),
            glm::vec3(desc->RestOffset.x, desc->RestOffset.y, desc->RestOffset.z));
        worldBind[i] = (parent >= 0) ? (worldBind[static_cast<size_t>(parent)] * localMat) : localMat;

        WriteMat4ColumnMajor(localMat, outSkeleton.RestLocalMatrix.data() + static_cast<size_t>(i) * 16u);
        WriteMat4ColumnMajor(worldBind[i], outSkeleton.BindPose.data() + static_cast<size_t>(i) * 16u);
        WriteMat4ColumnMajor(glm::inverse(worldBind[i]), outSkeleton.InverseBind.data() + static_cast<size_t>(i) * 16u);
    }

    outSkeleton.BuildBoneNameLookup();
    outSkeleton.ComputeTopologicalSort();
}

size_t ApplyCanonicalPoseToSkeletonPose(const Animation::CanonicalHumanoidPose& pose,
                                        const Animation::SkeletonData& skeleton,
                                        KimodoSkeletonKind kind,
                                        Animation::AnimationPose& outAnimPose)
{
    const uint32 boneCount = skeleton.BoneCount;
    outAnimPose.Resize(boneCount);
    size_t applied = 0u;

    for (uint32 i = 0u; i < boneCount; ++i)
    {
        const size_t tBase = static_cast<size_t>(i) * 3u;
        const size_t rBase = static_cast<size_t>(i) * 4u;

        Vector3 restPos{};
        if (tBase + 2u < skeleton.RestTranslation.size())
        {
            restPos = Vector3(skeleton.RestTranslation[tBase + 0u],
                              skeleton.RestTranslation[tBase + 1u],
                              skeleton.RestTranslation[tBase + 2u]);
        }

        Mathematics::Quaternion restRot = Mathematics::Quaternion::Identity();
        if (rBase + 3u < skeleton.RestRotation.size())
        {
            restRot = Mathematics::Quaternion(
                skeleton.RestRotation[rBase + 3u],
                skeleton.RestRotation[rBase + 0u],
                skeleton.RestRotation[rBase + 1u],
                skeleton.RestRotation[rBase + 2u]);
        }

        Vector3 restScale(1.0f, 1.0f, 1.0f);
        if (tBase + 2u < skeleton.RestScale.size())
        {
            restScale = Vector3(skeleton.RestScale[tBase + 0u],
                                skeleton.RestScale[tBase + 1u],
                                skeleton.RestScale[tBase + 2u]);
        }

        outAnimPose.Positions[i] = restPos;
        outAnimPose.Rotations[i] = restRot;
        outAnimPose.Scales[i] = restScale;

        if (i >= skeleton.BoneNames.size())
            continue;
        const std::string_view boneName = skeleton.BoneNames[i];
        HumanBone mapped = MapKimodoJointToHumanBone(kind, boneName);
        if (mapped == HumanBone::None)
            mapped = Animation::HumanBoneFromString(boneName);
        if (mapped == HumanBone::None)
            continue;

        const size_t slot = static_cast<size_t>(mapped);
        if (mapped == HumanBone::Hips && pose.HasRootTranslation)
        {
            outAnimPose.Positions[i] = pose.RootTranslation;
        }
        else if (pose.HasPosition[slot])
        {
            outAnimPose.Positions[i] = pose.GetPosition(mapped);
        }

        if (pose.HasRotation[slot])
        {
            outAnimPose.Rotations[i] = restRot * pose.GetRotation(mapped);
        }
        ++applied;
    }

    return applied;
}

} // namespace GameEngine::KimodoMotion
