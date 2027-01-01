#include "Animation/ProceduralSecondaryMotion.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Animation
{
namespace
{

using Mathematics::Vector3;

SkeletonData BuildSyntheticQuadruped()
{
    SkeletonData skel{};
    skel.BoneNames = {"root", "spine_0", "spine_1", "neck", "head", "eye_l", "tail_0", "tail_1", "tail_2"};
    skel.Parent = {-1, 0, 1, 2, 3, 4, 0, 6, 7};
    skel.BoneCount = static_cast<uint32>(skel.BoneNames.size());
    return skel;
}

const ProceduralBoneOffset* FindOffset(const std::vector<ProceduralBoneOffset>& list, uint32 bone)
{
    for (const auto& entry : list)
    {
        if (entry.BoneIndex == bone)
            return &entry;
    }
    return nullptr;
}

TEST(ProceduralSecondaryMotion, InfersRolesAndChainsWithoutAuthoring)
{
    const SkeletonData skel = BuildSyntheticQuadruped();
    const ProceduralRigProfile profile = InferProceduralRigProfile(skel);
    EXPECT_EQ(profile.SpineChain.size(), 2u);
    EXPECT_EQ(profile.NeckBone, 3u);
    EXPECT_EQ(profile.HeadBone, 4u);
    ASSERT_EQ(profile.EyeBones.size(), 1u);
    ASSERT_EQ(profile.TrailingChains.size(), 1u);
    EXPECT_EQ(profile.TrailingChains[0].Role, ProceduralBoneRole::Tail);
    EXPECT_EQ(profile.TrailingChains[0].Bones.size(), 3u);
}

TEST(ProceduralSecondaryMotion, TurnLeanStrikeRecoilAndTrailingTailRespondAndDecay)
{
    const SkeletonData skel = BuildSyntheticQuadruped();
    const ProceduralRigProfile profile = InferProceduralRigProfile(skel);
    ProceduralSecondaryMotionSolver solver;

    ProceduralLifeInput turn{};
    turn.DeltaTime = 1.0f / 60.0f;
    turn.WorldVelocity = Vector3(0.0f, 0.0f, 4.0f);
    turn.YawAngularVelocityRad = 1.5f;

    std::vector<ProceduralBoneOffset> offsets;
    for (int i = 0; i < 20; ++i)
        offsets = solver.Update(profile, turn);

    const ProceduralBoneOffset* spine = FindOffset(offsets, 1u);
    ASSERT_NE(spine, nullptr);
    EXPECT_LT(spine->EulerOffsetRad.z, 0.0f); // banks into turn

    const ProceduralBoneOffset* tailRoot = FindOffset(offsets, 6u);
    const ProceduralBoneOffset* tailTip = FindOffset(offsets, 8u);
    ASSERT_NE(tailRoot, nullptr);
    ASSERT_NE(tailTip, nullptr);
    EXPECT_GT(std::abs(tailTip->EulerOffsetRad.y), std::abs(tailRoot->EulerOffsetRad.y));

    // Apply strike impulse and confirm transient recoil grows then decays.
    solver.ApplyStrikeImpulse(Vector3(0.0f, 0.0f, 1.0f), 1.0f);
    ProceduralLifeInput idle{};
    idle.DeltaTime = 1.0f / 60.0f;
    const auto recoilPeak = solver.Update(profile, idle);
    const auto* spinePeak = FindOffset(recoilPeak, 1u);
    ASSERT_NE(spinePeak, nullptr);
    const float peakPitch = std::abs(spinePeak->EulerOffsetRad.x);

    std::vector<ProceduralBoneOffset> settled;
    for (int i = 0; i < 90; ++i)
        settled = solver.Update(profile, idle);
    const auto* spineSettled = FindOffset(settled, 1u);
    ASSERT_NE(spineSettled, nullptr);
    EXPECT_LT(std::abs(spineSettled->EulerOffsetRad.x), peakPitch);

    // Blink weight stays strictly within [0, 1] and stays finite across a huge dt.
    idle.DeltaTime = 10.0f;
    const auto hugeDt = solver.Update(profile, idle);
    EXPECT_GE(solver.BlinkWeight(), 0.0f);
    EXPECT_LE(solver.BlinkWeight(), 1.0f);
    for (const auto& entry : hugeDt)
    {
        EXPECT_TRUE(std::isfinite(entry.EulerOffsetRad.x));
        EXPECT_TRUE(std::isfinite(entry.EulerOffsetRad.y));
        EXPECT_TRUE(std::isfinite(entry.EulerOffsetRad.z));
    }
}

} // namespace
} // namespace GameEngine::Animation
