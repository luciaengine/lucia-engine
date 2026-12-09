#include <gtest/gtest.h>

#include <cmath>
#include <cstring>

#include "SceneView/SceneViewFraming.h"
#include "SceneView/SceneViewCameraRig.h"
#include "SceneView/SceneViewCameraPose.h"

#include "Components/Hierarchy.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"

using GameEngine::ECS::Entity;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::World;

using GameEngine::Components::LocalBounds;
using GameEngine::Components::Parent;
using GameEngine::Components::Transform;
using GameEngine::Components::WorldTransform;

using GameEngine::Editor::ComputeSubtreeWorldBounds;
using GameEngine::Editor::SubtreeWorldBounds;

using GameEngine::Mathematics::BoundingBox;
using GameEngine::Mathematics::Vector3;

namespace
{

constexpr float kEpsilon = 1.0e-4f;

WorldTransform MakeTranslation(float x, float y, float z)
{
    WorldTransform xf{};
    xf.Position = GameEngine::Mathematics::WorldPosition{x, y, z};
    return xf;
}

LocalBounds MakeBounds(const Vector3& center, const Vector3& halfExtents)
{
    LocalBounds bounds{};
    bounds.Box = BoundingBox{center, halfExtents};
    return bounds;
}

class SceneViewFramingTests : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        World* world = GetWorld();
        ASSERT_NE(world, nullptr);
        world->Clear();
    }

    World* GetWorld() const
    {
        static World world;
        return &world;
    }
};

TEST_F(SceneViewFramingTests, SingleEntityWithBoundsUsesWorldSpaceBox)
{
    World* world = GetWorld();

    Entity entity = world->Create();
    entity.Set(MakeTranslation(10.0f, 0.0f, 0.0f));
    entity.Set(MakeBounds(Vector3(1.0f, 2.0f, 3.0f), Vector3(2.0f, 3.0f, 4.0f)));
    world->ProcessCommands();

    SubtreeWorldBounds result{};
    ASSERT_TRUE(ComputeSubtreeWorldBounds(*world, entity.GetHandle(), result));
    ASSERT_TRUE(result.HasBounds);

    EXPECT_NEAR(result.Box.min.x, 9.0f, kEpsilon);
    EXPECT_NEAR(result.Box.min.y, -1.0f, kEpsilon);
    EXPECT_NEAR(result.Box.min.z, -1.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.x, 13.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.y, 5.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.z, 7.0f, kEpsilon);

    const Vector3 center = result.Center() - GameEngine::Mathematics::WorldPosition{};
    EXPECT_NEAR(center.x, 11.0f, kEpsilon);
    EXPECT_NEAR(center.y, 2.0f, kEpsilon);
    EXPECT_NEAR(center.z, 3.0f, kEpsilon);
    EXPECT_NEAR(result.Radius(), std::sqrt(4.0f + 9.0f + 16.0f), kEpsilon);
}

TEST_F(SceneViewFramingTests, SubtreeUnionCoversChildrenWhenRootHasNoBounds)
{
    World* world = GetWorld();

    // Model-root shape: the root carries only a transform, geometry (and
    // therefore LocalBounds) lives on submesh children.
    Entity root = world->Create();
    root.Set(MakeTranslation(5.0f, 0.0f, 0.0f));

    Entity childA = world->Create();
    childA.Set(Parent{root.GetHandle()});
    childA.Set(MakeTranslation(0.0f, 0.0f, 0.0f));
    childA.Set(MakeBounds(Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f)));

    Entity childB = world->Create();
    childB.Set(Parent{root.GetHandle()});
    childB.Set(MakeTranslation(10.0f, 0.0f, 0.0f));
    childB.Set(MakeBounds(Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f)));

    world->ProcessCommands();

    SubtreeWorldBounds result{};
    ASSERT_TRUE(ComputeSubtreeWorldBounds(*world, root.GetHandle(), result));
    ASSERT_TRUE(result.HasBounds);

    EXPECT_NEAR(result.Box.min.x, -1.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.x, 11.0f, kEpsilon);
    EXPECT_NEAR(result.Box.min.y, -1.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.y, 1.0f, kEpsilon);
    EXPECT_NEAR(result.Box.min.z, -1.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.z, 1.0f, kEpsilon);

    const Vector3 center = result.Center() - GameEngine::Mathematics::WorldPosition{};
    EXPECT_NEAR(center.x, 5.0f, kEpsilon);
    EXPECT_NEAR(center.y, 0.0f, kEpsilon);
    EXPECT_NEAR(center.z, 0.0f, kEpsilon);
    EXPECT_NEAR(result.Radius(), std::sqrt(36.0f + 1.0f + 1.0f), kEpsilon);
}

TEST_F(SceneViewFramingTests, NoBoundsAnywhereFallsBackToRootPosition)
{
    World* world = GetWorld();

    Entity root = world->Create();
    root.Set(MakeTranslation(7.0f, 8.0f, 9.0f));

    Entity child = world->Create();
    child.Set(Parent{root.GetHandle()});
    child.Set(MakeTranslation(20.0f, 0.0f, 0.0f));

    world->ProcessCommands();

    SubtreeWorldBounds result{};
    ASSERT_TRUE(ComputeSubtreeWorldBounds(*world, root.GetHandle(), result));
    EXPECT_FALSE(result.HasBounds);
    EXPECT_NEAR(result.FallbackPosition.X, 7.0f, kEpsilon);
    EXPECT_NEAR(result.FallbackPosition.Y, 8.0f, kEpsilon);
    EXPECT_NEAR(result.FallbackPosition.Z, 9.0f, kEpsilon);

    // An invalid root is the only hard failure.
    SubtreeWorldBounds invalidResult{};
    EXPECT_FALSE(ComputeSubtreeWorldBounds(*world, EntityHandle{}, invalidResult));
}

TEST_F(SceneViewFramingTests, RotatedScaledChildSwapsExtents)
{
    World* world = GetWorld();

    Entity root = world->Create();
    root.Set(MakeTranslation(0.0f, 0.0f, 0.0f));

    // Child world matrix: rotate 90 degrees about Y, scale local Y by 2,
    // translate to (3, 0, 0). Basis column 0 = image of local X,
    // column 1 = image of local Y, column 2 = image of local Z.
    WorldTransform childXf{};
    childXf.Basis[0] = glm::vec3(0.0f, 0.0f, -1.0f); // local X -> world -Z
    childXf.Basis[1] = glm::vec3(0.0f, 2.0f, 0.0f);  // local Y -> world Y, scaled by 2
    childXf.Basis[2] = glm::vec3(1.0f, 0.0f, 0.0f);  // local Z -> world X
    childXf.Position = GameEngine::Mathematics::WorldPosition{3.0, 0.0, 0.0};

    Entity child = world->Create();
    child.Set(Parent{root.GetHandle()});
    child.Set(childXf);
    // Long axis is local X; after the 90-degree yaw it must map to world Z.
    // A scale-only transform of the extents would leave it on world X.
    child.Set(MakeBounds(Vector3(0.0f, 0.0f, 0.0f), Vector3(4.0f, 1.0f, 1.0f)));

    world->ProcessCommands();

    SubtreeWorldBounds result{};
    ASSERT_TRUE(ComputeSubtreeWorldBounds(*world, root.GetHandle(), result));
    ASSERT_TRUE(result.HasBounds);

    EXPECT_NEAR(result.Box.min.x, 2.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.x, 4.0f, kEpsilon);
    EXPECT_NEAR(result.Box.min.y, -2.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.y, 2.0f, kEpsilon);
    EXPECT_NEAR(result.Box.min.z, -4.0f, kEpsilon);
    EXPECT_NEAR(result.Box.max.z, 4.0f, kEpsilon);
}

// A 0.1 m box 300 km out on x: framing it from an eye at the origin works in the sector of the box, so the box
// center and the framed pivot are within 1 mm of the exact center.
TEST_F(SceneViewFramingTests, AFarBoxFramedFromTheOriginIsCentered)
{
    using namespace GameEngine;
    World* world = GetWorld();
    const Mathematics::WorldPosition boxCenter{300000.007, 0.0, 0.0};
    Entity entity = world->Create();
    WorldTransform xf{};
    xf.Position = boxCenter;
    entity.Set(xf);
    entity.Set(MakeBounds(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.05f, 0.05f, 0.05f)));
    world->ProcessCommands();

    SubtreeWorldBounds result{};
    ASSERT_TRUE(ComputeSubtreeWorldBounds(*world, entity.GetHandle(), result));
    ASSERT_TRUE(result.HasBounds);
    const Mathematics::WorldPosition center = result.Center();
    EXPECT_NEAR(center.X, boxCenter.X, 1.0e-3);
    EXPECT_NEAR(center.Y, boxCenter.Y, 1.0e-3);
    EXPECT_NEAR(center.Z, boxCenter.Z, 1.0e-3);

    const SceneViewCameraPose fromOrigin{{0.0, 2.0, 0.0}, 0.0f, 0.0f, 6.0f};
    const SceneViewCameraPose pose =
        Editor::ComputePerspectiveFramingPose(result.Anchor, result.Box, fromOrigin, 60.0f, 16.0f / 9.0f, 0.1f);
    const Mathematics::WorldPosition pivot =
        Editor::CameraRig::OrbitCameraPosition(pose.Position, pose.YawDeg, pose.PitchDeg, -pose.Distance);
    EXPECT_NEAR(pivot.X, boxCenter.X, 1.0e-3);
    EXPECT_NEAR(pivot.Y, boxCenter.Y, 1.0e-3);
    EXPECT_NEAR(pivot.Z, boxCenter.Z, 1.0e-3);
}

// Frame All's box of a scene whose one bounded entity is 300 km out holds that entity's sector origin, so its
// center is the entity's exact center.
TEST_F(SceneViewFramingTests, AFarSceneIsFramedFromTheSectorOfItsFirstBoundedEntity)
{
    using namespace GameEngine;
    World* world = GetWorld();
    const Mathematics::WorldPosition boxCenter{300000.007, 0.0, 0.0};
    Entity entity = world->Create();
    WorldTransform xf{};
    xf.Position = boxCenter;
    entity.Set(xf);
    entity.Set(MakeBounds(Vector3(0.0f, 0.0f, 0.0f), Vector3(0.05f, 0.05f, 0.05f)));
    world->ProcessCommands();

    const SubtreeWorldBounds scene = Editor::ComputeSceneWorldBounds(*world);
    ASSERT_TRUE(scene.HasBounds);
    const Mathematics::WorldPosition center = scene.Center();
    EXPECT_NEAR(center.X, boxCenter.X, 1.0e-3);
    EXPECT_NEAR(center.Y, boxCenter.Y, 1.0e-3);
    EXPECT_NEAR(center.Z, boxCenter.Z, 1.0e-3);
}

} // namespace
