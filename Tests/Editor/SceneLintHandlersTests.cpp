#include "DebugServer/SceneLintHandlers.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{

TEST(SceneLintHandlers, CameraDoesNotChangeSceneOverlapAtLargeCoordinates)
{
    ECS::World world;
    for (double x : {1e9, 1e9 + 0.5})
    {
        const auto entity = world.CreateEntity();
        ASSERT_TRUE(entity.IsValid());
        world.AddComponentImmediate(entity, Components::MeshRenderer{});
        world.AddComponentImmediate(entity, Components::LocalBounds{});
        world.AddComponentImmediate(entity, Components::WorldTransform{.Position = {x, 0.5, 0.0}});
    }
    const auto withoutCamera = InspectLiveSceneForLint(nlohmann::json::object(), world, nullptr);
    const auto withCamera = InspectLiveSceneForLint(
        {{"camera", {{"eye", {0.0, 0.0, 0.0}}, {"target", {1.0, 0.0, 0.0}}}}}, world, nullptr);

    ASSERT_EQ(withoutCamera.at("totalIssues"), 1u);
    EXPECT_EQ(withoutCamera.at("issues").at(0).at("kind"), "overlapCandidate");
    EXPECT_EQ(withoutCamera.at("issues"), withCamera.at("issues"));
    EXPECT_EQ(withoutCamera.at("totalIssues"), withCamera.at("totalIssues"));
    EXPECT_TRUE(withCamera.contains("framing"));
}

} // namespace
} // namespace GameEngine
