#include <gtest/gtest.h>

#include "Components/Rendering/Trail3D.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/Trail3DSystem.h"
#include "Engine/Rendering/Trail3DRibbon.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <cmath>
#include <vector>

namespace
{
using GameEngine::ColorLinear;
using GameEngine::Components::Trail3D;
using GameEngine::Components::Trail3DAlignment;
using GameEngine::Components::Trail3DLimitMode;
using GameEngine::Components::Trail3DTextureMode;
using GameEngine::Components::WorldTransform;
using GameEngine::ECS::EntityHandle;
using GameEngine::ECS::World;
using GameEngine::Engine::Renderer::BuildTrail3DSegments;
using GameEngine::Engine::Renderer::Trail3DHistory;
using GameEngine::Engine::Renderer::Trail3DSegmentGpu;
using GameEngine::Engine::Renderer::Trail3DSystem;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::WorldPosition;

TEST(Trail3DRibbon, MinSectionLengthUpdatesLiveHeadBeforeLockingNewPoints)
{
    Trail3D cfg{};
    cfg.MinSectionLength = 0.5f;
    cfg.MaxPoints = 32u;

    Trail3DHistory history;
    history.Record(WorldPosition(0.0, 0.0, 0.0), Vector3(0, 1, 0), 0.0, cfg);
    history.Record(WorldPosition(0.1, 0.0, 0.0), Vector3(0, 1, 0), 0.1, cfg);
    ASSERT_EQ(history.SampleCount(), 2u);

    // Move to 0.3m (< MinSectionLength from locked sample 0): updates live head in place.
    history.Record(WorldPosition(0.3, 0.0, 0.0), Vector3(0, 1, 0), 0.2, cfg);
    EXPECT_EQ(history.SampleCount(), 2u);
    EXPECT_NEAR(history.Sample(1).Position.X, 0.3, 1e-5);

    // Move to 0.6m (>= MinSectionLength): locks previous head and appends a new sample.
    history.Record(WorldPosition(0.6, 0.0, 0.0), Vector3(0, 1, 0), 0.3, cfg);
    EXPECT_EQ(history.SampleCount(), 3u);
    EXPECT_NEAR(history.Sample(2).Position.X, 0.6, 1e-5);

    // Repeated stationary frames at the same position must NOT append zero-length duplicates.
    history.Record(WorldPosition(0.6, 0.0, 0.0), Vector3(0, 1, 0), 0.35, cfg);
    history.Record(WorldPosition(0.6, 0.0, 0.0), Vector3(0, 1, 0), 0.40, cfg);
    EXPECT_EQ(history.SampleCount(), 3u);
    EXPECT_NEAR(history.Sample(2).Timestamp, 0.40, 1e-5);
}

TEST(Trail3DRibbon, LifetimePruningInterpolatesTailAndExpiresCleanly)
{
    Trail3D cfg{};
    cfg.LimitMode = Trail3DLimitMode::Lifetime;
    cfg.Lifetime = 1.0f;
    cfg.MinSectionLength = 0.1f;

    Trail3DHistory history;
    history.Record(WorldPosition(0.0, 0.0, 0.0), Vector3(0, 1, 0), 0.0, cfg);
    history.Record(WorldPosition(1.0, 0.0, 0.0), Vector3(0, 1, 0), 0.5, cfg);
    history.Record(WorldPosition(2.0, 0.0, 0.0), Vector3(0, 1, 0), 1.0, cfg);

    // At t = 1.25, cutoff = 0.25 -> sample 0 interpolates halfway between (0,0,0)@0.0 and (1,0,0)@0.5.
    history.Prune(1.25, cfg);
    ASSERT_EQ(history.SampleCount(), 3u);
    EXPECT_NEAR(history.Sample(0).Position.X, 0.5, 1e-4);
    EXPECT_NEAR(history.Sample(0).Timestamp, 0.25, 1e-4);

    // At t = 2.1, every sample is older than cutoff = 1.1 -> trail expires completely.
    history.Prune(2.1, cfg);
    EXPECT_TRUE(history.Empty());
}

TEST(Trail3DRibbon, LengthModeClampsArcLengthWithExactTailCut)
{
    Trail3D cfg{};
    cfg.LimitMode = Trail3DLimitMode::Length;
    cfg.MaxLength = 2.5f;
    cfg.MinSectionLength = 0.1f;

    Trail3DHistory history;
    for (int i = 0; i <= 5; ++i)
        history.Record(WorldPosition(static_cast<double>(i), 0.0, 0.0), Vector3(0, 1, 0), static_cast<double>(i) * 0.1, cfg);

    history.Prune(0.5, cfg);
    ASSERT_GE(history.SampleCount(), 2u);
    const float arcLength =
        history.Sample(history.SampleCount() - 1u).CumulativeDistance - history.Sample(0).CumulativeDistance;
    EXPECT_NEAR(arcLength, 2.5f, 1e-4f);
    EXPECT_NEAR(history.Sample(0).Position.X, 2.5, 1e-4);
}

TEST(Trail3DRibbon, BuildsViewAndAxisAlignedSegmentsWithTaperColorAndUVs)
{
    Trail3D cfg{};
    cfg.LimitMode = Trail3DLimitMode::Length;
    cfg.MaxLength = 4.0f;
    cfg.MinSectionLength = 0.1f;
    cfg.Width = 0.8f;
    cfg.EndWidthScale = 0.25f;
    cfg.StartColor = ColorLinear{1.0f, 0.5f, 0.0f, 1.0f};
    cfg.EndColor = ColorLinear{0.0f, 0.2f, 1.0f, 0.0f};
    cfg.EmissiveIntensity = 2.0f;
    cfg.TextureMode = Trail3DTextureMode::Stretch;
    cfg.Alignment = Trail3DAlignment::TransformY;

    Trail3DHistory history;
    history.Record(WorldPosition(0.0, 0.0, 0.0), Vector3(0, 1, 0), 0.0, cfg);
    history.Record(WorldPosition(2.0, 0.0, 0.0), Vector3(0, 1, 0), 0.1, cfg);
    history.Record(WorldPosition(4.0, 0.0, 0.0), Vector3(0, 1, 0), 0.2, cfg);

    std::vector<Trail3DSegmentGpu> segs;
    Vector3 minRel{}, maxRel{};
    const GameEngine::uint32 built = BuildTrail3DSegments(
        history, cfg, WorldPosition(0.0, 0.0, 0.0), Vector3(0.0f, 0.0f, -5.0f), Vector3(0.0f, 0.0f, 1.0f),
        0.2, segs, &minRel, &maxRel);

    ASSERT_EQ(built, 2u);
    ASSERT_EQ(segs.size(), 2u);

    // Segment 0 runs from tail (t=1, x=0) to mid (t=0.5, x=2).
    EXPECT_NEAR(segs[0].PosStartWidth[0], 0.0f, 1e-4f);
    EXPECT_NEAR(segs[0].PosStartWidth[3], 0.5f * 0.8f * 0.25f, 1e-4f); // tail half-width = 0.1
    EXPECT_NEAR(segs[0].SideStartU[1], 1.0f, 1e-4f);                   // TransformY side = +Y
    EXPECT_NEAR(segs[0].SideStartU[3], 1.0f, 1e-4f);                   // Stretch U at tail = 1.0
    EXPECT_NEAR(segs[0].ColorStart[3], 0.0f, 1e-4f);                   // Tail alpha = 0

    // Segment 1 ends at head (t=0, x=4).
    EXPECT_NEAR(segs[1].PosEndWidth[0], 4.0f, 1e-4f);
    EXPECT_NEAR(segs[1].PosEndWidth[3], 0.5f * 0.8f * 1.0f, 1e-4f);    // head half-width = 0.4
    EXPECT_NEAR(segs[1].SideEndU[3], 0.0f, 1e-4f);                     // Stretch U at head = 0.0
    EXPECT_NEAR(segs[1].ColorEnd[0], 2.0f, 1e-4f);                     // StartColor.r * emissive(2.0) = 2.0
    EXPECT_NEAR(segs[1].ColorEnd[3], 1.0f, 1e-4f);                     // Head alpha = 1.0

    // View alignment billboards side orthogonal to both tangent (+X) and toCamera (-Z) -> +Y/-Y.
    cfg.Alignment = Trail3DAlignment::View;
    cfg.TextureMode = Trail3DTextureMode::Tile;
    cfg.TextureRepeatLength = 2.0f;
    segs.clear();
    EXPECT_EQ(BuildTrail3DSegments(history, cfg, WorldPosition(0.0, 0.0, 0.0), Vector3(2.0f, 0.0f, -5.0f),
                                   Vector3(0.0f, 0.0f, 1.0f), 0.2, segs),
              2u);
    EXPECT_NEAR(std::fabs(segs[0].SideStartU[1]), 1.0f, 1e-3f);
    EXPECT_NEAR(segs[0].SideStartU[3], 2.0f, 1e-4f); // 4m / 2m repeat = 2.0 at tail
    EXPECT_NEAR(segs[1].SideEndU[3], 0.0f, 1e-4f);
}

TEST(Trail3DSystemTests, RecordsEntityMovementRespectsEmittingFlagAndCleansUpDestroyedEntities)
{
    World world;
    const EntityHandle e = world.CreateEntity();
    Trail3D trail{};
    trail.Lifetime = 0.5f;
    trail.MinSectionLength = 0.1f;
    world.AddComponentImmediate(e, trail);

    WorldTransform wt{};
    wt.Position = WorldPosition(0.0, 0.0, 0.0);
    world.AddComponentImmediate(e, wt);

    Trail3DSystem system(nullptr);
    system.Update(world, 0.1f);

    wt.Position = WorldPosition(1.0, 0.0, 0.0);
    world.AddComponentImmediate(e, wt);
    system.Update(world, 0.1f);

    wt.Position = WorldPosition(2.0, 0.0, 0.0);
    world.AddComponentImmediate(e, wt);
    system.Update(world, 0.1f);

    const Trail3DHistory* h = system.FindHistory(e);
    ASSERT_NE(h, nullptr);
    EXPECT_EQ(h->SampleCount(), 3u);

    // Pause emission: further movement must not add samples, while time still fades out the trail.
    trail.Emitting = false;
    world.AddComponentImmediate(e, trail);
    wt.Position = WorldPosition(5.0, 0.0, 0.0);
    world.AddComponentImmediate(e, wt);
    system.Update(world, 0.1f);
    ASSERT_NE(system.FindHistory(e), nullptr);
    EXPECT_NEAR(system.FindHistory(e)->Sample(system.FindHistory(e)->SampleCount() - 1u).Position.X, 2.0, 1e-4);

    // Advance past Lifetime: existing samples expire cleanly.
    system.Update(world, 0.6f);
    ASSERT_NE(system.FindHistory(e), nullptr);
    EXPECT_TRUE(system.FindHistory(e)->Empty());

    // Destroy entity: system evicts its history entry.
    world.DestroyEntityImmediate(e);
    system.Update(world, 0.1f);
    EXPECT_EQ(system.FindHistory(e), nullptr);
    EXPECT_EQ(system.ActiveTrailCount(), 0u);
}

} // namespace
