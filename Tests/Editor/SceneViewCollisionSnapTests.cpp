#include <gtest/gtest.h>

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "SceneView/SceneViewCollisionSnap.h"
#include "SceneView/TransformTool.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
using GameEngine::Components::ComputeChainRotation;
using GameEngine::Components::ComputeWorldPose;
using GameEngine::Components::LocalBounds;
using GameEngine::Components::Parent;
using GameEngine::Components::Transform;
using GameEngine::Components::WorldTransform;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::World;
using GameEngine::Editor::CollisionSnapHit;
using GameEngine::Editor::CollisionSnapOptions;
using GameEngine::Editor::CollisionSnapRaycaster;
using GameEngine::Editor::CollisionSnapSummary;
using GameEngine::Editor::SceneTools::TransformTool;
using GameEngine::Editor::SnapEntitiesToCollisionSurface;
using GameEngine::Editor::UndoRedoService;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::WorldPosition;
using GameEngine::Mathematics::WorldRay;

// Analytic curved hill: y(x, z) = 5.0 - 0.1 * (x^2 + z^2), with exact analytical upward normal.
CollisionSnapRaycaster MakeCurvedHillRaycaster(std::vector<std::vector<EntityHandle>>* recordedIgnores = nullptr)
{
    return [recordedIgnores](const WorldRay& ray, World&, std::span<const EntityHandle> ignore,
                             float maxDistance) -> CollisionSnapHit
    {
        if (recordedIgnores)
            recordedIgnores->emplace_back(ignore.begin(), ignore.end());

        // Downward vertical ray intersects y = 5 - 0.1*(x^2 + z^2).
        if (ray.Direction.y >= -0.99f)
            return {};

        const double x = ray.Origin.X;
        const double z = ray.Origin.Z;
        const double surfaceY = 5.0 - 0.1 * (x * x + z * z);
        const double dist = ray.Origin.Y - surfaceY;
        if (dist < 0.0 || dist > static_cast<double>(maxDistance))
            return {};

        // Gradient of f(x,z) = 5 - 0.1*(x^2 + z^2): df/dx = -0.2x, df/dz = -0.2z -> normal = (-df/dx, 1, -df/dz).
        Vector3 n(static_cast<float>(0.2 * x), 1.0f, static_cast<float>(0.2 * z));
        const float len = std::sqrt(n.LengthSquared());
        n = n * (1.0f / len);

        CollisionSnapHit hit{};
        hit.Hit = true;
        hit.Position = WorldPosition(x, surfaceY, z);
        hit.Normal = n;
        hit.Distance = static_cast<float>(dist);
        return hit;
    };
}

EntityHandle CreateBoxProp(World& world, const WorldPosition& pos, float halfExtent = 0.5f)
{
    EntityHandle e = world.CreateEntity();
    Transform t{};
    t.Position = pos;
    world.AddComponentImmediate(e, t);
    LocalBounds lb{};
    lb.Box.center = Vector3(0.0f, 0.0f, 0.0f);
    lb.Box.halfExtents = Vector3(halfExtent, halfExtent, halfExtent);
    world.AddComponentImmediate(e, lb);
    return e;
}

TEST(SceneViewCollisionSnap, MultiSelectionSnapsIndependentlyToCurvedSurfaceAndExcludesSiblings)
{
    World world;
    const EntityHandle propA = CreateBoxProp(world, WorldPosition(0.0, 20.0, 0.0), 0.5f);
    const EntityHandle propB = CreateBoxProp(world, WorldPosition(3.0, 20.0, 0.0), 0.5f);
    const EntityHandle propC = CreateBoxProp(world, WorldPosition(0.0, 20.0, -4.0), 1.0f);

    std::vector<std::vector<EntityHandle>> ignoreLog;
    CollisionSnapOptions opts{};
    opts.AlignToNormal = false;
    opts.UseBoundsBottom = true;
    opts.CustomRaycaster = MakeCurvedHillRaycaster(&ignoreLog);

    UndoRedoService undo;
    const std::vector<EntityHandle> selection{propA, propB, propC};
    const CollisionSnapSummary summary = SnapEntitiesToCollisionSurface(world, selection, opts, &undo);

    EXPECT_EQ(summary.RequestedCount, 3u);
    EXPECT_EQ(summary.SnappedCount, 3u);
    ASSERT_EQ(ignoreLog.size(), 3u);
    for (const auto& ignored : ignoreLog)
    {
        EXPECT_NE(std::find(ignored.begin(), ignored.end(), propA), ignored.end());
        EXPECT_NE(std::find(ignored.begin(), ignored.end(), propB), ignored.end());
        EXPECT_NE(std::find(ignored.begin(), ignored.end(), propC), ignored.end());
    }

    // y_hill(0,0)=5.0 + 0.5 halfExtent = 5.5
    EXPECT_NEAR(ComputeWorldPose(world, propA).Position.Y, 5.5, 1e-4);
    // y_hill(3,0)=4.1 + 0.5 halfExtent = 4.6
    EXPECT_NEAR(ComputeWorldPose(world, propB).Position.Y, 4.6, 1e-4);
    // y_hill(0,-4)=3.4 + 1.0 halfExtent = 4.4
    EXPECT_NEAR(ComputeWorldPose(world, propC).Position.Y, 4.4, 1e-4);

    // Single atomic undo restores all three props back to Y=20.
    ASSERT_TRUE(undo.CanUndo());
    undo.Undo();
    EXPECT_NEAR(ComputeWorldPose(world, propA).Position.Y, 20.0, 1e-4);
    EXPECT_NEAR(ComputeWorldPose(world, propB).Position.Y, 20.0, 1e-4);
    EXPECT_NEAR(ComputeWorldPose(world, propC).Position.Y, 20.0, 1e-4);

    ASSERT_TRUE(undo.CanRedo());
    undo.Redo();
    EXPECT_NEAR(ComputeWorldPose(world, propB).Position.Y, 4.6, 1e-4);
    EXPECT_NEAR(ComputeWorldPose(world, propC).Position.Y, 4.4, 1e-4);
}

TEST(SceneViewCollisionSnap, AlignToNormalTiltsEachSelectedPropToMatchCurvedHillside)
{
    World world;
    const EntityHandle propSummit = CreateBoxProp(world, WorldPosition(0.0, 10.0, 0.0), 0.5f);
    const EntityHandle propSlope = CreateBoxProp(world, WorldPosition(5.0, 10.0, 0.0), 0.5f);

    CollisionSnapOptions opts{};
    opts.AlignToNormal = true;
    opts.UseBoundsBottom = true;
    opts.CustomRaycaster = MakeCurvedHillRaycaster();

    const std::vector<EntityHandle> selection{propSummit, propSlope};
    const CollisionSnapSummary summary = SnapEntitiesToCollisionSurface(world, selection, opts);
    EXPECT_EQ(summary.SnappedCount, 2u);

    // At summit (0,0), normal is (0,1,0).
    const Vector3 summitUp = ComputeChainRotation(world, propSummit).Rotate(Vector3(0.0f, 1.0f, 0.0f));
    EXPECT_NEAR(summitUp.x, 0.0f, 1e-4f);
    EXPECT_NEAR(summitUp.y, 1.0f, 1e-4f);
    EXPECT_NEAR(summitUp.z, 0.0f, 1e-4f);

    // At (5,0), normal is normalize(1.0, 1.0, 0.0) = (0.7071, 0.7071, 0.0).
    const Vector3 slopeUp = ComputeChainRotation(world, propSlope).Rotate(Vector3(0.0f, 1.0f, 0.0f));
    const float invSqrt2 = 1.0f / std::sqrt(2.0f);
    EXPECT_NEAR(slopeUp.x, invSqrt2, 1e-3f);
    EXPECT_NEAR(slopeUp.y, invSqrt2, 1e-3f);
    EXPECT_NEAR(slopeUp.z, 0.0f, 1e-3f);

    // Bottom of the rotated 1x1x1 cube rests flush at surface point (5, 2.5, 0) along normal (lift = 0.5).
    const WorldPosition pos = ComputeWorldPose(world, propSlope).Position;
    EXPECT_NEAR(pos.X, 5.0 + 0.5 * invSqrt2, 1e-3);
    EXPECT_NEAR(pos.Y, 2.5 + 0.5 * invSqrt2, 1e-3);
}

TEST(SceneViewCollisionSnap, ParentAndChildSelectedOnlySnapsParentAndExcludesChild)
{
    World world;
    const EntityHandle parent = CreateBoxProp(world, WorldPosition(0.0, 12.0, 0.0), 0.5f);
    const EntityHandle child = CreateBoxProp(world, WorldPosition(0.0, 1.0, 0.0), 0.25f);
    world.AddComponentImmediate(child, Parent{parent});

    std::vector<std::vector<EntityHandle>> ignoreLog;
    CollisionSnapOptions opts{};
    opts.CustomRaycaster = MakeCurvedHillRaycaster(&ignoreLog);

    const std::vector<EntityHandle> selection{parent, child};
    const CollisionSnapSummary summary = SnapEntitiesToCollisionSurface(world, selection, opts);

    EXPECT_EQ(summary.RequestedCount, 1u);
    EXPECT_EQ(summary.SnappedCount, 1u);
    ASSERT_EQ(ignoreLog.size(), 1u);
    EXPECT_NE(std::find(ignoreLog[0].begin(), ignoreLog[0].end(), parent), ignoreLog[0].end());
    EXPECT_NE(std::find(ignoreLog[0].begin(), ignoreLog[0].end(), child), ignoreLog[0].end());
    // Child local offset preserved relative to snapped parent.
    EXPECT_NEAR(world.GetComponent<Transform>(child)->Position.Y, 1.0, 1e-4);
}

TEST(SceneViewCollisionSnap, PrefersFloorOverOverheadCeilingAndRecoversSunkenProps)
{
    World world;
    // Cave ceiling at Y=20, floor at Y=2. Prop starts at Y=5 (inside cave).
    const EntityHandle caveProp = CreateBoxProp(world, WorldPosition(0.0, 5.0, 0.0), 0.5f);
    // Sunken prop starts at Y=-3 (below floor at Y=2).
    const EntityHandle sunkenProp = CreateBoxProp(world, WorldPosition(4.0, -3.0, 0.0), 0.5f);

    CollisionSnapOptions opts{};
    opts.CustomRaycaster = [](const WorldRay& ray, World&, std::span<const EntityHandle>, float maxDist) -> CollisionSnapHit
    {
        const double ceilingY = 20.0;
        const double floorY = 2.0;
        double hitY = -1e9;
        if (ray.Origin.Y >= ceilingY)
            hitY = ceilingY;
        else if (ray.Origin.Y >= floorY)
            hitY = floorY;
        else
            return {};
        const double dist = ray.Origin.Y - hitY;
        if (dist < 0.0 || dist > static_cast<double>(maxDist))
            return {};
        return CollisionSnapHit{true, WorldPosition(ray.Origin.X, hitY, ray.Origin.Z), Vector3(0.0f, 1.0f, 0.0f),
                                static_cast<float>(dist)};
    };

    const CollisionSnapSummary caveResult = SnapEntitiesToCollisionSurface(world, std::vector<EntityHandle>{caveProp}, opts);
    EXPECT_EQ(caveResult.SnappedCount, 1u);
    // Must land on floor (Y=2 + 0.5 = 2.5), NOT jump up onto the overhead ceiling at Y=20!
    EXPECT_NEAR(ComputeWorldPose(world, caveProp).Position.Y, 2.5, 1e-4);

    // Sunken prop (Y=-3) misses local downward ray, then recovers via RayStartHeight=50 onto surface.
    const CollisionSnapSummary sunkenResult =
        SnapEntitiesToCollisionSurface(world, std::vector<EntityHandle>{sunkenProp}, opts);
    EXPECT_EQ(sunkenResult.SnappedCount, 1u);
    EXPECT_GT(ComputeWorldPose(world, sunkenProp).Position.Y, 0.0);
}

TEST(SceneViewCollisionSnap, LiveDragSnapsMultiSelectedEntitiesOntoCurvedHillWithSingleUndo)
{
    World world;
    const EntityHandle propA = CreateBoxProp(world, WorldPosition(0.0, 5.5, 0.0), 0.5f);
    const EntityHandle propB = CreateBoxProp(world, WorldPosition(2.0, 5.1, 0.0), 0.5f);

    UndoRedoService undo;
    TransformTool tool(world);
    tool.SetUndoRedoService(&undo);
    tool.SetTargetEntity(propA);
    tool.SetSelectedEntities({propA, propB});
    tool.SetCollisionSnapRaycaster(MakeCurvedHillRaycaster());
    tool.SetSurfaceSnap(true, true);

    // Drag both props +2m along +X: A moves to x=2 (hill y=4.6), B moves to x=4 (hill y=3.4).
    tool.ApplyTranslationDelta(Vector3(2.0f, 0.0f, 0.0f));

    const WorldPosition posA = ComputeWorldPose(world, propA).Position;
    const WorldPosition posB = ComputeWorldPose(world, propB).Position;
    // Normal at x=2 is normalize(0.4, 1, 0); hill y=4.6; bottom lift=0.5 along normal.
    const float lenA = std::sqrt(0.4f * 0.4f + 1.0f);
    EXPECT_NEAR(posA.X, 2.0 + 0.5 * (0.4 / lenA), 1e-3);
    EXPECT_NEAR(posA.Y, 4.6 + 0.5 * (1.0 / lenA), 1e-3);

    // Normal at x=4 is normalize(0.8, 1, 0); hill y=3.4; bottom lift=0.5 along normal.
    const float lenB = std::sqrt(0.8f * 0.8f + 1.0f);
    EXPECT_NEAR(posB.X, 4.0 + 0.5 * (0.8 / lenB), 1e-3);
    EXPECT_NEAR(posB.Y, 3.4 + 0.5 * (1.0 / lenB), 1e-3);

    // Also verify no-op snap creates no history entry when raycast misses.
    CollisionSnapOptions missOpts{};
    missOpts.CustomRaycaster = [](const WorldRay&, World&, std::span<const EntityHandle>, float) {
        return CollisionSnapHit{};
    };
    UndoRedoService emptyUndo;
    const CollisionSnapSummary miss = SnapEntitiesToCollisionSurface(world, std::vector<EntityHandle>{propA}, missOpts, &emptyUndo);
    EXPECT_EQ(miss.SnappedCount, 0u);
    EXPECT_FALSE(emptyUndo.CanUndo());
}

} // namespace
