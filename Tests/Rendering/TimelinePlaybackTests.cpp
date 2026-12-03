#include <gtest/gtest.h>

#include "Animation/AnimationTimeline.h"
#include "Assets/TimelineAsset.h"
#include "ECS/World.h"
#include "Engine/Rendering/TimelinePlayback.h"

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;

TEST(TimelinePlaybackTests, DispatchesRegisteredMethodCallbacks)
{
    ClearTimelineMethodCallbacks();

    bool invoked = false;
    RegisterTimelineMethodCallback("OnTest", [&](ECS::World&, ECS::EntityHandle, const Animation::TimelineMethodEvent& event)
    {
        invoked = true;
        EXPECT_EQ(event.MethodName, "OnTest");
        EXPECT_EQ(event.Arguments, "payload");
    });

    ECS::World world;
    const ECS::EntityHandle root = world.Create().GetHandle();
    Animation::TimelineMethodEvent event;
    event.MethodName = "OnTest";
    event.Arguments = "payload";
    DispatchTimelineMethodEvents(world, root, {event});
    EXPECT_TRUE(invoked);

    ClearTimelineMethodCallbacks();
}

TEST(TimelinePlaybackTests, ReusesTracksUntilTheTimelineDocumentChanges)
{
    TimelineAsset asset({}, {});
    asset.SetDocument({{"schemaVersion", 1}});
    const auto first = asset.GetPlaybackTimeline();
    ASSERT_TRUE(first);
    EXPECT_EQ(first, asset.GetPlaybackTimeline());
    asset.SetDocument({{"schemaVersion", 2}});
    const auto next = asset.GetPlaybackTimeline();
    ASSERT_TRUE(next);
    EXPECT_NE(first, next);
    EXPECT_EQ(first->SchemaVersion, 1);
    EXPECT_EQ(next->SchemaVersion, 2);
    asset.SetDocument(nlohmann::json::parse(R"({"tracks":[{"type":15}]})"));
    EXPECT_FALSE(asset.GetPlaybackTimeline());
    EXPECT_TRUE(asset.GetDocument().is_object());
    asset.Unload();
    EXPECT_FALSE(asset.GetPlaybackTimeline());
}
