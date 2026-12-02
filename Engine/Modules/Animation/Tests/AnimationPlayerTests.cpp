#include "Animation/AnimationLibrary.h"
#include "Animation/AnimationPlayer.h"

#include <gtest/gtest.h>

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
