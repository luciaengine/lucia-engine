#include <gtest/gtest.h>

#include "Animation/AnimationPose.h"
#include "Animation/Facial/FacialChannel.h"
#include "Animation/Facial/FacialPose.h"
#include "Animation/Facial/FacialRig.h"
#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Animation/Humanoid/HumanoidRig.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "AssetCore/GUID.h"

#include <cmath>
#include <filesystem>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Animation;

namespace
{

SkeletonData MakeMinimalSkeleton()
{
    SkeletonData skel;
    skel.BoneNames = {"RootHips", "UpperSpine", "LeftArmBone"};
    skel.Parent = {-1, 0, 1};
    skel.BoneCount = 3u;
    skel.BuildBoneNameLookup();
    return skel;
}

void PopulateMinimalRig(HumanoidRig& rig)
{
    auto& map = rig.BoneMapMutable();

    HumanoidBoneMapping hips;
    hips.Canonical = HumanBone::Hips;
    hips.SourceBoneName = "RootHips";
    hips.CachedSourceIndex = 0u;
    hips.RetargetPoseRotation = Mathematics::Quaternion::Identity();
    map.push_back(hips);

    HumanoidBoneMapping spine;
    spine.Canonical = HumanBone::Spine;
    spine.SourceBoneName = "UpperSpine";
    spine.CachedSourceIndex = 1u;
    spine.RetargetPoseRotation = Mathematics::Quaternion::FromAxisAngle(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.5f);
    map.push_back(spine);

    HumanoidBoneMapping invalid;
    invalid.Canonical = HumanBone::Head;
    invalid.SourceBoneName = "MissingBone";
    invalid.CachedSourceIndex = 99u; // out of range
    map.push_back(invalid);
}

void ExpectQuatNear(const Mathematics::Quaternion& a, const Mathematics::Quaternion& b, float eps = 1e-4f)
{
    const glm::quat& ga = a.GetGLM();
    const glm::quat& gb = b.GetGLM();
    const float dot = std::abs(ga.w * gb.w + ga.x * gb.x + ga.y * gb.y + ga.z * gb.z);
    EXPECT_NEAR(dot, 1.0f, eps);
}

} // namespace

TEST(CanonicalHumanoidPoseTests, BindingResolvesMappedBonesAndSkipsInvalid)
{
    const SkeletonData skel = MakeMinimalSkeleton();
    HumanoidRig rig(GUID(), std::filesystem::path{});
    PopulateMinimalRig(rig);

    const HumanoidSkeletonBinding binding = HumanoidSkeletonBinding::Resolve(rig, skel);
    EXPECT_EQ(binding.SourceBoneCount, 3u);
    EXPECT_EQ(binding.MappedBoneCount, 2u);
    EXPECT_TRUE(binding.IsMapped(HumanBone::Hips));
    EXPECT_EQ(binding.GetBoneIndex(HumanBone::Hips), 0u);
    EXPECT_TRUE(binding.IsMapped(HumanBone::Spine));
    EXPECT_EQ(binding.GetBoneIndex(HumanBone::Spine), 1u);
    EXPECT_FALSE(binding.IsMapped(HumanBone::Head));
    EXPECT_FALSE(binding.IsMapped(HumanBone::None));
    EXPECT_TRUE(binding.IsValidFor(3u));
    EXPECT_FALSE(binding.IsValidFor(1u));
}

TEST(CanonicalHumanoidPoseTests, ExtractApplyRoundTripPreservesMappedAndUnmappedBones)
{
    const SkeletonData skel = MakeMinimalSkeleton();
    HumanoidRig rig(GUID(), std::filesystem::path{});
    PopulateMinimalRig(rig);
    const HumanoidSkeletonBinding binding = HumanoidSkeletonBinding::Resolve(rig, skel);

    AnimationPose srcPose;
    srcPose.Resize(3u);
    srcPose.Positions[0] = Mathematics::Vector3(0.25f, 1.0f, -0.1f);
    srcPose.Rotations[0] = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.3f);
    srcPose.Rotations[1] = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f), 0.4f);
    const Mathematics::Quaternion unmappedRot =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 0.0f, 1.0f), 0.9f);
    srcPose.Rotations[2] = unmappedRot;

    CanonicalHumanoidPose canonical;
    CanonicalHumanoidPose::ExtractFromAnimationPose(srcPose, binding, canonical);
    EXPECT_TRUE(canonical.HasRootTranslation);
    EXPECT_NEAR(canonical.RootTranslation.y, 1.0f, 1e-5f);
    EXPECT_EQ(canonical.HasRotation[static_cast<size_t>(HumanBone::Hips)], 1u);
    EXPECT_EQ(canonical.HasRotation[static_cast<size_t>(HumanBone::Spine)], 1u);
    EXPECT_EQ(canonical.HasRotation[static_cast<size_t>(HumanBone::LeftUpperArm)], 0u);

    AnimationPose dstPose;
    dstPose.Resize(3u);
    dstPose.Rotations[2] = unmappedRot;
    CanonicalHumanoidPose::ApplyToAnimationPose(canonical, binding, dstPose);

    EXPECT_NEAR(dstPose.Positions[0].x, 0.25f, 1e-5f);
    EXPECT_NEAR(dstPose.Positions[0].y, 1.0f, 1e-5f);
    EXPECT_NEAR(dstPose.Positions[0].z, -0.1f, 1e-5f);
    ExpectQuatNear(dstPose.Rotations[0], srcPose.Rotations[0]);
    ExpectQuatNear(dstPose.Rotations[1], srcPose.Rotations[1]);
    ExpectQuatNear(dstPose.Rotations[2], unmappedRot);
}

TEST(CanonicalHumanoidPoseTests, BlendAndSanitizeClampInvalidInputs)
{
    CanonicalHumanoidPose a;
    a.Reset();
    a.SetRotation(HumanBone::Hips, Mathematics::Quaternion::Identity());
    a.SetRootTranslation(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    CanonicalHumanoidPose b;
    b.Reset();
    const Mathematics::Quaternion rot90 =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 1.5707963f);
    b.SetRotation(HumanBone::Hips, rot90);
    b.SetRootTranslation(Mathematics::Vector3(2.0f, 1.0f, 0.0f));

    CanonicalHumanoidPose mid;
    CanonicalHumanoidPose::Blend(a, b, 0.5f, mid);
    EXPECT_NEAR(mid.RootTranslation.x, 1.0f, 1e-4f);
    const Mathematics::Quaternion rot45 =
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.78539815f);
    ExpectQuatNear(mid.GetRotation(HumanBone::Hips), rot45);

    CanonicalHumanoidPose clampedHigh;
    CanonicalHumanoidPose::Blend(a, b, 5.0f, clampedHigh);
    EXPECT_NEAR(clampedHigh.RootTranslation.x, 2.0f, 1e-4f);
    ExpectQuatNear(clampedHigh.GetRotation(HumanBone::Hips), rot90);

    // Non-finite and degenerate inputs fall back safely.
    a.SetRotation(HumanBone::Spine, Mathematics::Quaternion(0.0f, 0.0f, 0.0f, 0.0f));
    ExpectQuatNear(a.GetRotation(HumanBone::Spine), Mathematics::Quaternion::Identity());
    a.SetRotation(HumanBone::Neck, Mathematics::Quaternion(
        std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f, 0.0f));
    ExpectQuatNear(a.GetRotation(HumanBone::Neck), Mathematics::Quaternion::Identity());
    a.LocalPositions[static_cast<size_t>(HumanBone::Spine)] =
        Mathematics::Vector3(std::numeric_limits<float>::infinity(), 1.0f, 0.0f);
    a.Sanitize();
    EXPECT_EQ(a.GetPosition(HumanBone::Spine).x, 0.0f);
    EXPECT_EQ(a.GetPosition(HumanBone::Spine).y, 0.0f);
    EXPECT_EQ(a.GetPosition(HumanBone::Spine).z, 0.0f);
}

TEST(FacialChannelTests, Enumerates52UniqueRoundTripChannels)
{
    EXPECT_EQ(kFacialChannelCount, 52u);

    std::set<std::string> seen;
    for (size_t i = 0u; i < kFacialChannelCount; ++i)
    {
        const FacialChannel ch = static_cast<FacialChannel>(i);
        const char* name = FacialChannelToString(ch);
        ASSERT_NE(name, nullptr);
        ASSERT_NE(name[0], '\0');
        EXPECT_TRUE(seen.insert(name).second) << "Duplicate channel name: " << name;

        const auto parsed = FacialChannelFromString(name);
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(*parsed, ch);
    }

    EXPECT_EQ(FacialChannelFromString("eyeBlinkLeft"), FacialChannel::EyeBlinkLeft);
    EXPECT_EQ(FacialChannelFromString("tongueOut"), FacialChannel::TongueOut);
    EXPECT_FALSE(FacialChannelFromString("EyeBlinkLeft").has_value());
    EXPECT_EQ(FacialChannelFromStringInsensitive("EyeBlinkLeft"), FacialChannel::EyeBlinkLeft);
    EXPECT_FALSE(FacialChannelFromString("unknownChannel").has_value());
    EXPECT_STREQ(FacialChannelToString(FacialChannel::Count), "");
}

TEST(FacialRigAndPoseTests, MapsWithBoundsChecksAndBlendsWeights)
{
    const std::vector<std::string> targets = {"jawOpen", "EyeBlinkLeft", "unrelated", "tongueOut"};
    FacialRig rig;
    EXPECT_EQ(rig.BuildFromTargetNames(targets), 3u);
    EXPECT_EQ(rig.GetMorphTargetIndex(FacialChannel::JawOpen), 0u);
    EXPECT_EQ(rig.GetMorphTargetIndex(FacialChannel::EyeBlinkLeft), 1u);
    EXPECT_EQ(rig.GetMorphTargetIndex(FacialChannel::TongueOut), 3u);
    EXPECT_FALSE(rig.IsMapped(FacialChannel::MouthSmileLeft));
    EXPECT_FALSE(rig.SetMapping(FacialChannel::MouthSmileLeft, 4u, "mouthSmileLeft", 4u));
    EXPECT_TRUE(rig.SetMapping(FacialChannel::MouthSmileLeft, 2u, "mouthSmileLeft", 4u));
    EXPECT_EQ(rig.GetMappedChannelCount(), 4u);

    FacialPose a;
    a.SetWeight(FacialChannel::JawOpen, 0.2f);
    a.SetWeight(FacialChannel::EyeBlinkLeft, 1.8f); // clamped to 1.0
    a.SetWeight(FacialChannel::TongueOut, -0.5f);   // clamped to 0.0
    a.SetWeight(FacialChannel::MouthSmileLeft, std::numeric_limits<float>::quiet_NaN());

    EXPECT_NEAR(a.GetWeight(FacialChannel::EyeBlinkLeft), 1.0f, 1e-6f);
    EXPECT_NEAR(a.GetWeight(FacialChannel::TongueOut), 0.0f, 1e-6f);
    EXPECT_NEAR(a.GetWeight(FacialChannel::MouthSmileLeft), 0.0f, 1e-6f);

    FacialPose b;
    b.SetWeight(FacialChannel::JawOpen, 1.0f);
    b.SetWeight(FacialChannel::EyeBlinkLeft, 0.0f);
    b.SetWeight(FacialChannel::TongueOut, 0.6f);

    FacialPose blended;
    FacialPose::Blend(a, b, 0.5f, blended);
    EXPECT_NEAR(blended.GetWeight(FacialChannel::JawOpen), 0.6f, 1e-5f);
    EXPECT_NEAR(blended.GetWeight(FacialChannel::EyeBlinkLeft), 0.5f, 1e-5f);
    EXPECT_NEAR(blended.GetWeight(FacialChannel::TongueOut), 0.3f, 1e-5f);

    // Shorter output buffer skips out-of-range targets cleanly.
    std::vector<float> shortWeights(2u, 0.0f);
    EXPECT_EQ(rig.ApplyToWeights(blended, shortWeights), 2u);
    EXPECT_NEAR(shortWeights[0], 0.6f, 1e-5f);
    EXPECT_NEAR(shortWeights[1], 0.5f, 1e-5f);

    std::vector<float> fullWeights(4u, 0.0f);
    EXPECT_EQ(rig.ApplyToWeights(blended, fullWeights), 4u);
    EXPECT_NEAR(fullWeights[3], 0.3f, 1e-5f);

    FacialPose roundTrip;
    EXPECT_EQ(rig.ExtractFromWeights(fullWeights, roundTrip), 4u);
    EXPECT_NEAR(roundTrip.GetWeight(FacialChannel::JawOpen), 0.6f, 1e-5f);
    EXPECT_NEAR(roundTrip.GetWeight(FacialChannel::EyeBlinkLeft), 0.5f, 1e-5f);
    EXPECT_NEAR(roundTrip.GetWeight(FacialChannel::TongueOut), 0.3f, 1e-5f);

    rig.ClearMapping(FacialChannel::MouthSmileLeft);
    EXPECT_EQ(rig.GetMappedChannelCount(), 3u);
    rig.Clear();
    EXPECT_EQ(rig.GetMappedChannelCount(), 0u);
}
