#include <gtest/gtest.h>

#include "Animation/AnimationTimeline.h"
#include "Animation/SpriteAnimGraph.h"
#include "Animation/TimelineSerializer.h"

using namespace GameEngine;
using namespace GameEngine::Animation;

TEST(SpriteAnimGraphTests, TransitionsByParametersPriorityTriggersAndExitTime)
{
    SpriteAnimGraph graph;
    graph.EntryState = "idle";
    graph.Parameters = {
        {"speed", SpriteGraphParamType::Float, 0.0f},
        {"grounded", SpriteGraphParamType::Bool, 1.0f},
        {"jump", SpriteGraphParamType::Trigger, 0.0f},
    };
    graph.States = {
        {"idle", "hero_idle", 1.0f, true, false, false},
        {"run", "hero_run", 1.25f, true, false, false},
        {"jump", "hero_jump", 1.0f, false, false, false},
        {"attack", "hero_attack", 1.0f, false, false, false},
    };
    graph.Transitions = {
        {"idle", "run", {{"speed", SpriteGraphCompareOp::Greater, 0.1f}}, false, 1.0f, 1},
        {"run", "idle", {{"speed", SpriteGraphCompareOp::LessOrEqual, 0.1f}}, false, 1.0f, 1},
        {"*", "jump", {{"jump", SpriteGraphCompareOp::IfTrue, 0.0f}}, false, 1.0f, 10},
        {"jump", "idle", {{"grounded", SpriteGraphCompareOp::IfTrue, 0.0f}}, true, 1.0f, 2},
    };

    // JSON round-trip check.
    const auto json = graph.SaveToJson();
    SpriteAnimGraph loaded;
    std::string error;
    ASSERT_TRUE(SpriteAnimGraph::LoadFromJson(json, loaded, &error)) << error;
    ASSERT_EQ(loaded.States.size(), 4u);
    ASSERT_EQ(loaded.Transitions.size(), 4u);

    SpriteAnimGraphInstance inst(&loaded);
    EXPECT_EQ(inst.CurrentStateName(), "idle");

    inst.SetFloat("speed", 1.5f);
    EXPECT_TRUE(inst.Update(0.016f, 0.4f));
    EXPECT_EQ(inst.CurrentStateName(), "run");

    // Higher-priority trigger beats staying in run.
    inst.SetTrigger("jump");
    EXPECT_TRUE(inst.Update(0.016f, 0.4f));
    EXPECT_EQ(inst.CurrentStateName(), "jump");
    EXPECT_FALSE(inst.GetBool("jump")); // Trigger consumed.

    // Exit time prevents returning to idle until clip finishes.
    EXPECT_FALSE(inst.Update(0.2f, 0.5f));
    EXPECT_EQ(inst.CurrentStateName(), "jump");

    EXPECT_TRUE(inst.Update(0.35f, 0.5f));
    EXPECT_EQ(inst.CurrentStateName(), "idle");
}

TEST(SpriteFramesTimelineTests, SerializesRoundTripAndEvaluatesActiveSpriteKey)
{
    Timeline timeline;
    TimelineTrack track;
    track.Type = TimelineTrackType::SpriteFrames;
    track.Name = "HeroSprite";
    track.TargetPath = "Hero";

    TimelineSpriteKey k0;
    k0.Time = 0.0f;
    k0.SpriteFramesGuid = GUID::Generate();
    k0.AnimationName = "idle";
    k0.FrameIndex = -1;
    k0.SpeedScale = 1.0f;
    k0.FlipX = false;

    TimelineSpriteKey k1;
    k1.Time = 0.5f;
    k1.SpriteFramesGuid = k0.SpriteFramesGuid;
    k1.AnimationName = "attack";
    k1.FrameIndex = 2;
    k1.SpeedScale = 2.0f;
    k1.FlipX = true;

    track.SpriteKeys = {k1, k0}; // intentionally unsorted to test sort on load
    timeline.Tracks.push_back(std::move(track));

    const auto doc = SaveTimelineToJson(timeline);
    Timeline loaded;
    std::string error;
    ASSERT_TRUE(LoadTimelineFromJson(doc, loaded, &error)) << error;
    ASSERT_EQ(loaded.Tracks.size(), 1u);
    EXPECT_EQ(loaded.Tracks[0].Type, TimelineTrackType::SpriteFrames);
    ASSERT_EQ(loaded.Tracks[0].SpriteKeys.size(), 2u);
    EXPECT_FLOAT_EQ(loaded.Tracks[0].SpriteKeys[0].Time, 0.0f);
    EXPECT_FLOAT_EQ(loaded.Tracks[0].SpriteKeys[1].Time, 0.5f);
    EXPECT_EQ(loaded.Tracks[0].SpriteKeys[1].FrameIndex, 2);
    EXPECT_TRUE(loaded.Tracks[0].SpriteKeys[1].FlipX);

    EXPECT_FLOAT_EQ(GetTimelineDuration(loaded), 0.5f);

    TimelineEvaluationResult result;
    EvaluateTimeline(loaded, 0.0f, 0.25f, result);
    ASSERT_EQ(result.SpriteSamples.size(), 1u);
    EXPECT_EQ(result.SpriteSamples[0].AnimationName, "idle");
    EXPECT_FLOAT_EQ(result.SpriteSamples[0].LocalTime, 0.25f);
    EXPECT_FALSE(result.SpriteSamples[0].FlipX);

    EvaluateTimeline(loaded, 0.25f, 0.75f, result);
    ASSERT_EQ(result.SpriteSamples.size(), 1u);
    EXPECT_EQ(result.SpriteSamples[0].AnimationName, "attack");
    EXPECT_EQ(result.SpriteSamples[0].FrameIndex, 2);
    EXPECT_FLOAT_EQ(result.SpriteSamples[0].LocalTime, 0.5f);
    EXPECT_TRUE(result.SpriteSamples[0].FlipX);
}
