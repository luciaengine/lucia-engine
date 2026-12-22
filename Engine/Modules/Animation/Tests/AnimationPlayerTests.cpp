#include "Animation/AnimationLibrary.h"
#include "Animation/AnimationPlayer.h"
#include "Animation/AnimationPose.h"
#include "Animation/PoseUtilities.h"

#include <gtest/gtest.h>

#include <limits>

using namespace GameEngine;
using namespace GameEngine::Animation;

TEST(AnimationPlayer, PlaysLibraryEntryAndSeeks)
{
    AnimationLibrary library(GUID(), std::filesystem::path("test://library.animlib"));
    library.SetEntriesForTest({
        AnimationLibraryEntry{"Idle", GUID("aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"), AssetType::Animation, 0.0f, true}
    });

    AnimationPlayer player;
    player.SetLibrary(&library);
    ASSERT_TRUE(player.Play("Idle"));
    player.Update(0.25f, 1.0f);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);
    player.Seek(0.5f);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.5f);
}

TEST(AnimationPlayer, QueuesNextAnimationAtEnd)
{
    AnimationLibrary library(GUID(), std::filesystem::path("test://library.animlib"));
    library.SetEntriesForTest({
        AnimationLibraryEntry{"A", GUID("aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"), AssetType::Animation, 0.0f, false},
        AnimationLibraryEntry{"B", GUID("bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"), AssetType::Animation, 0.0f, true}
    });

    AnimationPlayer player;
    player.SetLibrary(&library);
    ASSERT_TRUE(player.Play("A"));
    ASSERT_TRUE(player.Queue("B"));
    player.Update(1.1f, 1.0f);
    EXPECT_EQ(player.Current().Name, "B");
    EXPECT_TRUE(player.IsPlaying());
}

TEST(AnimationPlayer, StopsOrLoopsWhenTheUpdateLandsExactlyOnTheEnd)
{
    AnimationPlayer player;
    player.PlayAsset(GUID(), AssetType::Animation, false);
    player.Update(1.0f, 1.0f);
    EXPECT_FALSE(player.IsPlaying());
    EXPECT_EQ(player.GetCurrentTime(), 1.0f);

    player.PlayAsset(GUID(), AssetType::Animation, true);
    player.Update(1.0f, 1.0f);
    EXPECT_TRUE(player.IsPlaying());
    EXPECT_EQ(player.GetCurrentTime(), 0.0f);
}

TEST(AnimationPlayer, QueuedBlendStartsFromTheEndpointOfThePreviousClip)
{
    AnimationLibrary library(GUID(), {});
    library.SetEntriesForTest({{"A", GUID(), AssetType::Animation, 0.0f, false},
                               {"B", GUID(), AssetType::Animation, 0.5f, true}});
    AnimationPlayer player;
    player.SetLibrary(&library);
    for (float delta : {1.0f, 1.25f})
    {
        ASSERT_TRUE(player.Play("A"));
        ASSERT_TRUE(player.Queue("B"));
        player.Update(delta, 1.0f);
        EXPECT_EQ(player.Current().Name, "B");
        EXPECT_TRUE(player.IsBlending());
        EXPECT_EQ(player.Previous().TimeSeconds, 1.0f);
    }
}

TEST(AnimationPlayer, MissingQueuedEntryStillCompletesTheCurrentClip)
{
    AnimationLibrary library(GUID(), {});
    library.SetEntriesForTest({{"B", GUID(), AssetType::Animation, 0.0f, true}});
    AnimationPlayer player;
    player.SetLibrary(&library);
    player.PlayAsset(GUID(), AssetType::Animation, false);
    ASSERT_TRUE(player.Queue("B"));
    library.SetEntriesForTest({});
    player.Update(1.25f, 1.0f);
    EXPECT_FALSE(player.IsPlaying());
    EXPECT_EQ(player.GetCurrentTime(), 1.0f);
}

TEST(AnimationPlayer, SectionBoundsApplyToSeekingAndEmptySections)
{
    AnimationLibrary library(GUID(), {});
    library.SetEntriesForTest({{"Clip", GUID(), AssetType::Animation, 0.0f, true}});
    AnimationPlayer player;
    player.SetLibrary(&library);
    ASSERT_TRUE(player.PlaySection("Clip", 2.0f, 3.0f));
    player.Seek(1.0f);
    EXPECT_EQ(player.GetCurrentTime(), 2.0f);
    player.Seek(4.0f);
    EXPECT_EQ(player.GetCurrentTime(), 3.0f);
    ASSERT_TRUE(player.PlaySection("Clip", 2.0f, 2.0f));
    player.Update(0.5f);
    EXPECT_EQ(player.GetCurrentTime(), 2.0f);
    EXPECT_FALSE(player.IsPlaying());

    player.PlayAsset(GUID());
    player.Update(0.5f);
    EXPECT_EQ(player.GetCurrentTime(), 0.5f);
    EXPECT_TRUE(player.IsPlaying());
}

TEST(AnimationPlayer, CompletingAShortClipAlsoCompletesItsBlend)
{
    AnimationLibrary library(GUID(), {});
    library.SetEntriesForTest({{"Short", GUID(), AssetType::Animation, 0.0f, false}});
    AnimationPlayer player;
    player.SetLibrary(&library);
    player.PlayAsset(GUID());
    ASSERT_TRUE(player.PlayWithBlend("Short", 2.0f));
    player.Update(1.25f, 1.0f);
    EXPECT_FALSE(player.IsPlaying());
    EXPECT_FALSE(player.IsBlending());
    EXPECT_EQ(player.GetBlendWeight(), 1.0f);
}

TEST(AnimationPlayer, RejectsInvalidDeltaDurationAndSeekWithoutCorruptingClock)
{
    AnimationPlayer player;
    player.PlayAsset(GUID(), AssetType::Animation, true);
    ASSERT_TRUE(static_cast<bool>(player.Update(0.25f, 2.0f)));
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    const AnimationUpdateReport nanDt = player.Update(nan, 2.0f);
    EXPECT_FALSE(static_cast<bool>(nanDt));
    EXPECT_EQ(nanDt.Status, AnimationUpdateStatus::InvalidTime);
    EXPECT_EQ(nanDt.AffectedCount, 1u);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);

    const AnimationUpdateReport negDt = player.Update(-0.5f, 2.0f);
    EXPECT_EQ(negDt.Status, AnimationUpdateStatus::InvalidTime);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);

    const AnimationUpdateReport infDt = player.Update(inf, 2.0f);
    EXPECT_EQ(infDt.Status, AnimationUpdateStatus::InvalidTime);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);

    const AnimationUpdateReport badDur = player.Update(0.1f, -1.0f);
    EXPECT_EQ(badDur.Status, AnimationUpdateStatus::InvalidDuration);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);

    const AnimationUpdateReport nanDur = player.Update(0.1f, nan);
    EXPECT_EQ(nanDur.Status, AnimationUpdateStatus::InvalidDuration);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);

    player.Seek(nan);
    EXPECT_FLOAT_EQ(player.GetCurrentTime(), 0.25f);
    EXPECT_TRUE(player.ConsumeMotionHistoryReset());
    EXPECT_FALSE(player.ConsumeMotionHistoryReset());
}

TEST(AnimationPlayer, ValidateAndRecoverPosePreservesLastValidPose)
{
    AnimationPose lastValid;
    AnimationPose good;
    good.Resize(3);
    good.Positions[1] = Mathematics::Vector3(1.0f, 2.0f, 3.0f);

    AnimationUpdateReport report{};
    ASSERT_TRUE(PoseUtilities::ValidateAndRecoverPose(good, lastValid, &report));
    EXPECT_EQ(report.Status, AnimationUpdateStatus::Ok);
    EXPECT_EQ(report.AffectedCount, 0u);
    EXPECT_FLOAT_EQ(lastValid.Positions[1].y, 2.0f);

    AnimationPose corrupt;
    corrupt.CopyFrom(good);
    corrupt.Positions[1].x = std::numeric_limits<float>::quiet_NaN();
    corrupt.Rotations[2] = Mathematics::Quaternion(0.0f, 0.0f, 0.0f, 0.0f);

    EXPECT_FALSE(PoseUtilities::ValidateAndRecoverPose(corrupt, lastValid, &report));
    EXPECT_EQ(report.Status, AnimationUpdateStatus::InvalidPose);
    EXPECT_EQ(report.AffectedCount, 2u);
    EXPECT_EQ(report.FirstAffectedIndex, 1u);
    EXPECT_TRUE(report.MotionHistoryReset);
    EXPECT_FLOAT_EQ(lastValid.Positions[1].x, 1.0f);
    EXPECT_FLOAT_EQ(lastValid.Positions[1].y, 2.0f);

    // Recovers cleanly when the next pose is valid.
    good.Positions[1].y = 4.0f;
    ASSERT_TRUE(PoseUtilities::ValidateAndRecoverPose(good, lastValid, &report));
    EXPECT_EQ(report.Status, AnimationUpdateStatus::Ok);
    EXPECT_FALSE(report.MotionHistoryReset);
    EXPECT_FLOAT_EQ(lastValid.Positions[1].y, 4.0f);
}

TEST(AnimationPlayer, ValidateAndRecoverPoseInitializesIdentityWhenNoPriorValidPose)
{
    AnimationPose lastValid;
    AnimationPose corrupt;
    corrupt.Resize(2);
    corrupt.Scales[0].z = std::numeric_limits<float>::infinity();

    AnimationUpdateReport report{};
    EXPECT_FALSE(PoseUtilities::ValidateAndRecoverPose(corrupt, lastValid, &report));
    EXPECT_EQ(report.Status, AnimationUpdateStatus::InvalidPose);
    ASSERT_EQ(lastValid.BoneCount, 2u);
    EXPECT_FLOAT_EQ(lastValid.Scales[0].z, 1.0f);
    EXPECT_FLOAT_EQ(lastValid.Rotations[0].GetGLM().w, 1.0f);
}
