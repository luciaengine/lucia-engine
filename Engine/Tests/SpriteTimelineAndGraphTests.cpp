#include <gtest/gtest.h>

#include "Animation/AnimationTimeline.h"
#include "Animation/SpriteAnimGraph.h"
#include "Assets/AssetManager.h"
#include "Components/Animation/AnimatedSprite2D.h"
#include "Components/Name.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/2D/SpriteGraphDriver.h"
#include "Engine/Rendering/TimelinePlayback.h"
#include "Sprite2D/SpriteFrames.h"

using namespace GameEngine;

TEST(SpriteTimelineAndGraph, TimelineAppliesSpriteKeyToAnimatedSprite2D)
{
    ECS::World world;
    const auto entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Name("Hero"));
    world.AddComponentImmediate(entity, Components::AnimatedSprite2D{});

    Animation::Timeline timeline;
    Animation::TimelineTrack track;
    track.Type = Animation::TimelineTrackType::SpriteFrames;
    track.Name = "HeroSprite";
    track.TargetPath = "Hero";

    Animation::TimelineSpriteKey key;
    key.Time = 0.0f;
    key.SpriteFramesGuid = GUID::Generate();
    key.AnimationName = "dash";
    key.SpeedScale = 1.5f;
    key.FlipX = true;
    key.FlipY = false;
    track.SpriteKeys.push_back(key);
    timeline.Tracks.push_back(std::move(track));

    Animation::TimelineEvaluationResult eval;
    Animation::EvaluateTimeline(timeline, 0.0f, 0.3f, eval);
    ASSERT_EQ(eval.SpriteSamples.size(), 1u);

    AssetManager assets;
    std::vector<ECS::EntityHandle> subtree{entity};
    Engine::Renderer::TimelinePlaybackApplyContext ctx;
    ctx.world = &world;
    ctx.rootEntity = entity;
    ctx.assetManager = &assets;
    ctx.subtree = &subtree;

    Engine::Renderer::ApplyTimelineEvaluation(timeline, eval, ctx);

    const auto* sprite = world.GetComponent<Components::AnimatedSprite2D>(entity);
    ASSERT_NE(sprite, nullptr);
    EXPECT_EQ(sprite->SpriteFrames.ToGuid(), key.SpriteFramesGuid);
    EXPECT_EQ(sprite->GetAnimationName(), "dash");
    EXPECT_FLOAT_EQ(sprite->SpeedScale, 1.5f);
    EXPECT_TRUE(sprite->FlipX);
    EXPECT_FALSE(sprite->Playing);
    EXPECT_NEAR(sprite->TimeSeconds, 0.45f, 1e-4f);
}

TEST(SpriteTimelineAndGraph, GraphDriverStepsAndAppliesStateToAnimatedSprite2D)
{
    Sprite2D::SpriteFrames frames(GUID::Generate(), {});
    Sprite2D::SpriteFrameAnimation idle;
    idle.Name = "idle";
    idle.Loop = true;
    idle.Frames.resize(2);
    idle.Frames[0].DurationSeconds = 0.25f;
    idle.Frames[1].DurationSeconds = 0.25f;
    frames.AddOrReplaceAnimation(idle);

    Sprite2D::SpriteFrameAnimation run;
    run.Name = "run";
    run.Loop = true;
    run.Frames.resize(2);
    run.Frames[0].DurationSeconds = 0.1f;
    run.Frames[1].DurationSeconds = 0.1f;
    frames.AddOrReplaceAnimation(run);

    Animation::SpriteAnimGraph graph;
    graph.EntryState = "idle";
    graph.Parameters = {{"moving", Animation::SpriteGraphParamType::Bool, 0.0f}};
    graph.States = {
        {"idle", "idle", 1.0f, true, false, false},
        {"run", "run", 1.0f, true, true, false},
    };
    graph.Transitions = {
        {"idle", "run", {{"moving", Animation::SpriteGraphCompareOp::IfTrue, 0.0f}}, false, 1.0f, 1},
    };

    Animation::SpriteAnimGraphInstance inst(&graph);
    Components::AnimatedSprite2D sprite{};

    EXPECT_FALSE(Engine::Renderer::StepAndApplySpriteAnimGraph(inst, &frames, 0.1f, sprite));
    EXPECT_EQ(sprite.GetAnimationName(), "idle");
    EXPECT_NEAR(sprite.TimeSeconds, 0.1f, 1e-4f);

    inst.SetBool("moving", true);
    EXPECT_TRUE(Engine::Renderer::StepAndApplySpriteAnimGraph(inst, &frames, 0.1f, sprite));
    EXPECT_EQ(sprite.GetAnimationName(), "run");
    EXPECT_TRUE(sprite.FlipX);
    EXPECT_FALSE(sprite.Playing);
    EXPECT_NEAR(sprite.TimeSeconds, 0.0f, 1e-4f);
}
