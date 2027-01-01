#include "CreatorSession/LiveDirection.h"
#include "CreatorSession/CreatorSessionService.h"

#include "Components/Rendering/Camera.h"
#include "Components/SceneEntityTag.h"
#include "Components/World/FlockAgent.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorPluginRegistry.h"

#include <gtest/gtest.h>

namespace GameEngine::CreatorSession
{
namespace
{
using State = LiveDirection::State;

class LiveDirectionTest : public testing::Test
{
protected:
    void SetUp() override
    {
        Editor::EditorHostServices host;
        host.IsPlayingOrPaused = [this] { return Playing; };
        host.GetGameViewCamera = [this](Editor::GameCameraFrame& frame) {
            frame = {World.GetEntityHandleRun(), Camera, World.GetLifecycleResetGeneration(), 40, 4, 60, false};
            return true;
        };
        host.Undo = &Undo;
        Service.Live().Attach(host);
        Select(Bird);
    }

    void Select(ECS::EntityHandle entity)
    {
        nlohmann::json result;
        ASSERT_TRUE(Service.HandleCommand("creator_list_tuning_keys", {{"targetEntityId", entity.ToString()}}, result));
        ASSERT_TRUE(result.contains("keys")) << result;
    }

    float Speed() { return World.GetComponent<Components::FlockAgent>(Bird)->MaxSpeed; }
    void Say(std::string_view words, bool hasReference = false)
    {
        Direction.Prepare(Service, "flock.speed", words, hasReference);
    }

    ECS::World World;
    ECS::EntityHandle Camera = World.CreateHandle(Components::Camera{}, Components::SceneEntityTag{"lens"});
    ECS::EntityHandle Bird = World.CreateHandle(Components::FlockAgent{}, Components::SceneEntityTag{"bird"});
    ECS::EntityHandle Second = World.CreateHandle(Components::FlockAgent{}, Components::SceneEntityTag{"other"});
    Editor::UndoRedoService Undo;
    CreatorSessionService Service;
    LiveDirection Direction;
    bool Playing = true;
};

TEST_F(LiveDirectionTest, DictatedStepsAreLocalReversibleAndStartAtTheLastEffectiveValue)
{
    Say("Please make it 25 percent faster.");
    ASSERT_EQ(Direction.Status(), State::Preview) << Direction.Message();
    EXPECT_TRUE(Direction.Request().empty());
    EXPECT_FLOAT_EQ(Speed(), 8);
    EXPECT_EQ(Undo.GetUndoCount(), 0u);
    EXPECT_DOUBLE_EQ(Direction.Value(), 10);
    EXPECT_TRUE(Direction.Apply(Service));
    EXPECT_FALSE(Direction.Apply(Service));
    EXPECT_FLOAT_EQ(Speed(), 10);
    Say("a little less");
    EXPECT_NEAR(Direction.Value(), 9.5, 0.0001);
    EXPECT_TRUE(Direction.Apply(Service));
    EXPECT_EQ(Undo.GetUndoCount(), 2u);
    Undo.Undo();
    Service.Live().Update();
    EXPECT_FLOAT_EQ(Speed(), 10);
    Say("set the speed to 3.7 meters per second");
    ASSERT_TRUE(Direction.Apply(Service)) << Direction.Message();
    Say("Double it!");
    EXPECT_NEAR(Direction.Value(), 7.4, 0.0001);
    EXPECT_TRUE(Direction.Apply(Service));
    Say("reset");
    ASSERT_TRUE(Direction.Apply(Service)) << Direction.Message();
    EXPECT_FLOAT_EQ(Speed(), 8);
}

TEST_F(LiveDirectionTest, ExactFollowUpsAreBoundToOneFieldAndMixedRequestsStayWhole)
{
    Direction.Prepare(Service, LiveTuningController::kLens, "Widen the camera a little.", false);
    ASSERT_EQ(Direction.Status(), State::Preview) << Direction.Message();
    EXPECT_NEAR(Direction.Value(), Service.Live().Degrees() + 5.0, 0.001);
    for (const auto* words : {"faster and move the island", "faster, then replace the sky", "5 ms", "100 m/s",
                              "nan", "7.0 m/s; also save", "2 or 3", "5 m/s and 4 m/s", "widen the camera"})
    {
        Say(words);
        EXPECT_EQ(Direction.Status(), State::Refused) << words;
        EXPECT_TRUE(Direction.Request().empty());
        EXPECT_FALSE(Direction.Apply(Service));
    }
    EXPECT_FLOAT_EQ(Speed(), 8);
    EXPECT_EQ(Undo.GetUndoCount(), 0u);
}

TEST_F(LiveDirectionTest, SlowingTheSelectedObjectIsLocalButAlternativesRequireFreshReview)
{
    Say("Slow it down a little.");
    ASSERT_EQ(Direction.Status(), State::Preview) << Direction.Message();
    EXPECT_NEAR(Direction.Value(), 7.2, 0.0001);
    EXPECT_FLOAT_EQ(Speed(), 8);
    Direction.Prepare(Service, "flock.speed", "Slow it down a little.", false, true);
    EXPECT_EQ(Direction.Status(), State::NeedsAssistant);
    EXPECT_FALSE(Direction.Apply(Service));
    Say("Slow the other car down a little.");
    EXPECT_EQ(Direction.Status(), State::NeedsAssistant);
    EXPECT_FLOAT_EQ(Speed(), 8);
}

TEST_F(LiveDirectionTest, DictationKeepsSpokenNumbersAndUnitsLocal)
{
    Say("Six point two meters per second.");
    ASSERT_EQ(Direction.Status(), State::Preview);
    EXPECT_NEAR(Direction.Value(), 6.2, 0.0001);
    Say("Make it twenty-five percent slower.");
    ASSERT_EQ(Direction.Status(), State::Preview);
    EXPECT_NEAR(Direction.Value(), 6.0, 0.0001);
    Say("Faster by ten percent");
    ASSERT_EQ(Direction.Status(), State::Preview);
    EXPECT_NEAR(Direction.Value(), 8.8, 0.0001);
    Say("A little bit less");
    ASSERT_EQ(Direction.Status(), State::Preview);
    EXPECT_NEAR(Direction.Value(), 7.6, 0.0001);
    Say("0x10");
    EXPECT_EQ(Direction.Status(), State::Refused);
    Say("two seconds");
    EXPECT_EQ(Direction.Status(), State::Refused);
    Say("The flock is too quick. Suggest a gentler speed for this clip.", true);
    EXPECT_EQ(Direction.Status(), State::NeedsAssistant);
    EXPECT_EQ(Undo.GetUndoCount(), 0u);
}

TEST_F(LiveDirectionTest, AmbiguousModelValuesAndUnreviewedTargetsNeverChangeTheGame)
{
    Say("Make the flock feel calmer.");
    Direction.ReadSuggestion(R"({"value":3,"reason":"Slow glide","value":35})");
    EXPECT_EQ(Direction.Status(), State::Refused);
    EXPECT_FALSE(Direction.Apply(Service));
    EXPECT_EQ(Undo.GetUndoCount(), 0u);
    EXPECT_FLOAT_EQ(Speed(), 8);
}

TEST_F(LiveDirectionTest, AnAssistantCanOnlyProposeAnInRangeNumberForThePinnedField)
{
    for (const auto& reply : {R"({"value":4,"reason":"ok","target":"bird"})", R"({"value":-1,"reason":"wrong"})",
                             R"({"value":"8","reason":"text"})", R"([5])", "sorry", R"({"value":1e410})"})
    {
        Say("Like the motion in my reference.", true);
        EXPECT_EQ(Direction.Status(), State::NeedsAssistant);
        Direction.ReadSuggestion(reply);
        EXPECT_EQ(Direction.Status(), State::Refused);
        EXPECT_FALSE(Direction.Apply(Service));
    }
    Say("Match the motion in the clip.", true);
    ASSERT_EQ(Direction.Status(), State::NeedsAssistant);
    EXPECT_EQ(nlohmann::json::parse(Direction.Request()).at("current"), 8);
    Direction.ReadSuggestion("~~~json\n{\"value\":5.14,\"reason\":\"Slower glides.\"}\n~~~");
    ASSERT_EQ(Direction.Status(), State::Preview) << Direction.Message();
    EXPECT_FLOAT_EQ(Speed(), 8);
    EXPECT_NEAR(Direction.Value(), 5.1, 0.0001);
    ASSERT_TRUE(Direction.Apply(Service));
    EXPECT_FLOAT_EQ(Speed(), 5.1f);
    EXPECT_EQ(Undo.GetUndoCount(), 1u);
    Undo.Undo();
    EXPECT_FLOAT_EQ(Speed(), 8);
}

TEST_F(LiveDirectionTest, StopRebindingAndManualOverridesAllInvalidateAProposal)
{
    Say("Give the flock some urgency.");
    ASSERT_EQ(Direction.Status(), State::NeedsAssistant);
    Direction.Stop();
    Direction.ReadSuggestion(R"({"value":11,"reason":"Urgent."})");
    EXPECT_EQ(Direction.Status(), State::Stopped);
    EXPECT_FALSE(Direction.Apply(Service));
    Say("more");
    Select(Second);
    EXPECT_FALSE(Direction.Apply(Service));
    EXPECT_FLOAT_EQ(World.GetComponent<Components::FlockAgent>(Second)->MaxSpeed, 8);
    Select(Bird);
    Say("double it");
    ASSERT_EQ(Direction.Status(), State::Preview);
    World.GetComponentForWrite<Components::FlockAgent>(Bird)->MaxSpeed = 4;
    EXPECT_FALSE(Direction.Apply(Service));
    EXPECT_FLOAT_EQ(Speed(), 4);
    Say("5 m/s");
    Playing = false;
    EXPECT_FALSE(Direction.Apply(Service));
    EXPECT_EQ(Undo.GetUndoCount(), 0u);
}
} // namespace
} // namespace GameEngine::CreatorSession
