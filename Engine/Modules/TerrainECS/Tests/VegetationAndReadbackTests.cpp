// SPDX-License-Identifier: MIT

#include "TerrainECS/GpuTerrainReadbackQueue.h"
#include "TerrainECS/TerrainDynamicSystems.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "TerrainECS/TrampledVegetationTrails.h"

#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "ECS/World.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <cmath>
#include <limits>
#include <vector>

namespace
{

using GameEngine::float32;
using GameEngine::int32;
using GameEngine::int64;
using GameEngine::uint32;
using GameEngine::uint64;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;
using GameEngine::TerrainECS::GpuTerrainReadbackQueue;
using GameEngine::TerrainECS::GpuTerrainReadbackQueueConfig;
using GameEngine::TerrainECS::TerrainReadbackDiagnostics;
using GameEngine::TerrainECS::TerrainReadbackSnapshot;
using GameEngine::TerrainECS::TerrainReadbackSnapshotDesc;
using GameEngine::TerrainECS::TerrainTileIndexEntry;
using GameEngine::TerrainECS::TrampledVegetationTexel;
using GameEngine::TerrainECS::TrampledVegetationTrails;
using GameEngine::TerrainECS::TrampledVegetationTrailsConfig;
using GameEngine::TerrainECS::VegetationBodyPartingStamp;
using GameEngine::TerrainECS::VegetationFootstepStamp;
using GameEngine::TerrainECS::VegetationTrailDirtyRect;
using GameEngine::TerrainECS::VegetationTrailSample;
using GameEngine::TerrainECS::VegetationTrailScrollReport;
using GameEngine::TerrainECS::VegetationTrailStampResult;
using GameEngine::TerrainECS::VegetationTrailUploadRect;

TrampledVegetationTrails MakeDefaultTrails(uint32 resolution = 64u, float32 texelSize = 0.25f)
{
    TrampledVegetationTrailsConfig cfg{};
    cfg.Resolution = resolution;
    cfg.TexelSize = texelSize;
    cfg.StrengthRecoveryRate = 0.5f;
    cfg.LeanRecoveryRate = 0.5f;
    cfg.PaleRecoveryRate = 0.2f;
    TrampledVegetationTrails trails(cfg);
    trails.UpdateFocus(Vector2(0.0f, 0.0f));
    trails.ClearDirtyRect();
    return trails;
}

TEST(TrampledVegetationTrailsTests, FootstepPartsFoliageRadiallyAndSetsPaleAmount)
{
    TrampledVegetationTrails trails = MakeDefaultTrails(64u, 0.1f);

    VegetationFootstepStamp step{};
    step.CenterWorldXZ = Vector2(0.0f, 0.0f);
    step.Radius = 1.0f;
    step.Strength = 0.9f;
    step.LeanAmount = 1.0f;
    step.PaleAmount = 0.6f;

    const VegetationTrailStampResult res = trails.StampFootstep(step);
    ASSERT_TRUE(res.Applied);
    EXPECT_GT(res.ModifiedTexelCount, 0u);
    EXPECT_FALSE(res.DirtyRect.IsEmpty());

    const VegetationTrailSample center = trails.Sample(Vector2(0.0f, 0.0f));
    EXPECT_TRUE(center.InBounds);
    EXPECT_NEAR(center.Strength, 0.9f, 1e-4f);
    EXPECT_NEAR(center.PaleAmount, 0.6f, 1e-4f);

    // Outward lean directions on all four cardinal sides.
    const VegetationTrailSample east = trails.Sample(Vector2(0.4f, 0.0f));
    const VegetationTrailSample west = trails.Sample(Vector2(-0.4f, 0.0f));
    const VegetationTrailSample north = trails.Sample(Vector2(0.0f, 0.4f));
    const VegetationTrailSample south = trails.Sample(Vector2(0.0f, -0.4f));

    EXPECT_GT(east.Lean.x, 0.2f);
    EXPECT_NEAR(east.Lean.y, 0.0f, 1e-4f);
    EXPECT_LT(west.Lean.x, -0.2f);
    EXPECT_GT(north.Lean.y, 0.2f);
    EXPECT_LT(south.Lean.y, -0.2f);

    // Outside radius stays completely undisturbed.
    const VegetationTrailSample outside = trails.Sample(Vector2(1.5f, 0.0f));
    EXPECT_TRUE(outside.InBounds);
    EXPECT_FLOAT_EQ(outside.Strength, 0.0f);
    EXPECT_FLOAT_EQ(outside.PaleAmount, 0.0f);
    EXPECT_FLOAT_EQ(outside.Lean.x, 0.0f);
    EXPECT_FLOAT_EQ(outside.Lean.y, 0.0f);
}

TEST(TrampledVegetationTrailsTests, BodyPartingSweepsContinuouslyAndPushesLaterally)
{
    TrampledVegetationTrails trails = MakeDefaultTrails(64u, 0.2f);

    VegetationBodyPartingStamp parting{};
    parting.StartWorldXZ = Vector2(-2.0f, 0.0f);
    parting.EndWorldXZ = Vector2(2.0f, 0.0f);
    parting.Radius = 0.8f;
    parting.Strength = 0.85f;
    parting.LeanAmount = 1.0f;
    parting.PaleAmount = 0.5f;
    parting.ForwardDragBias = 0.0f;

    const VegetationTrailStampResult res = trails.StampBodyParting(parting);
    ASSERT_TRUE(res.Applied);

    // Centerline stays uniformly flattened.
    for (float32 x = -1.6f; x <= 1.6f; x += 0.4f)
    {
        const VegetationTrailSample s = trails.Sample(Vector2(x, 0.0f));
        EXPECT_NEAR(s.Strength, 0.85f, 1e-3f);
        EXPECT_NEAR(s.PaleAmount, 0.5f, 1e-3f);
    }

    // Foliage on +Z and -Z sides leans outward perpendicular to travel path.
    EXPECT_GT(trails.Sample(Vector2(0.0f, 0.4f)).Lean.y, 0.2f);
    EXPECT_LT(trails.Sample(Vector2(0.0f, -0.4f)).Lean.y, -0.2f);
}

TEST(TrampledVegetationTrailsTests, ToroidalScrollKeepsTrailsAnchoredWithoutSwimmingOrBlur)
{
    TrampledVegetationTrails trails = MakeDefaultTrails(32u, 0.5f);

    VegetationBodyPartingStamp path{};
    path.StartWorldXZ = Vector2(-1.5f, -1.0f);
    path.EndWorldXZ = Vector2(1.5f, 1.0f);
    path.Radius = 1.0f;
    path.Strength = 0.8f;
    path.LeanAmount = 0.9f;
    path.PaleAmount = 0.45f;
    ASSERT_TRUE(trails.StampBodyParting(path).Applied);

    constexpr int64 kMinCoord = -5;
    constexpr int64 kMaxCoord = 5;
    constexpr int64 kSide = kMaxCoord - kMinCoord + 1;
    std::array<TrampledVegetationTexel, static_cast<size_t>(kSide * kSide)> before{};
    for (int64 gz = kMinCoord; gz <= kMaxCoord; ++gz)
    {
        for (int64 gx = kMinCoord; gx <= kMaxCoord; ++gx)
        {
            const size_t idx = static_cast<size_t>((gz - kMinCoord) * kSide + (gx - kMinCoord));
            before[idx] = trails.GetTexel(gx, gz);
        }
    }

    const std::array<Vector2, 4> moves{
        Vector2(2.0f, 1.5f),
        Vector2(-2.5f, 2.0f),
        Vector2(-3.0f, -2.5f),
        Vector2(1.5f, -2.0f)
    };
    for (const Vector2& focus : moves)
    {
        const VegetationTrailScrollReport report = trails.UpdateFocus(focus);
        EXPECT_TRUE(report.Initialized);
        EXPECT_FALSE(report.FullReset);
    }

    // Sub-texel camera jitter snaps to identical origin with zero cleared texels.
    const VegetationTrailScrollReport jitter = trails.UpdateFocus(Vector2(1.59f, -2.09f));
    EXPECT_EQ(jitter.DeltaTexelX, 0);
    EXPECT_EQ(jitter.DeltaTexelZ, 0);
    EXPECT_EQ(jitter.ClearedTexelCount, 0u);

    // Every stationary texel stays bit-exact.
    for (int64 gz = kMinCoord; gz <= kMaxCoord; ++gz)
    {
        for (int64 gx = kMinCoord; gx <= kMaxCoord; ++gx)
        {
            const size_t idx = static_cast<size_t>((gz - kMinCoord) * kSide + (gx - kMinCoord));
            const TrampledVegetationTexel after = trails.GetTexel(gx, gz);
            EXPECT_FLOAT_EQ(after.Strength, before[idx].Strength);
            EXPECT_FLOAT_EQ(after.LeanX, before[idx].LeanX);
            EXPECT_FLOAT_EQ(after.LeanY, before[idx].LeanY);
            EXPECT_FLOAT_EQ(after.PaleAmount, before[idx].PaleAmount);
        }
    }
}

TEST(TrampledVegetationTrailsTests, EdgeStripClearingAndDirtyUploadSplitAcrossWrapSeam)
{
    TrampledVegetationTrailsConfig cfg{};
    cfg.Resolution = 16u;
    cfg.TexelSize = 1.0f;
    TrampledVegetationTrails trails(cfg);
    trails.UpdateFocus(Vector2(0.0f, 0.0f)); // [-8, 8) x [-8, 8)

    trails.SetTexel(-8, 0, TrampledVegetationTexel{ 0.9f, 1.0f, 0.0f, 0.5f });
    trails.SetTexel(0, -8, TrampledVegetationTexel{ 0.9f, 0.0f, 1.0f, 0.5f });
    trails.ClearDirtyRect();

    const VegetationTrailScrollReport scroll = trails.UpdateFocus(Vector2(2.0f, 3.0f));
    EXPECT_FALSE(scroll.FullReset);
    EXPECT_EQ(scroll.ClearedRectCount, 2u);
    EXPECT_EQ(scroll.ClearedTexelCount, 16u * 16u - 14u * 13u);

    // Newly entered wrapped texels must be zeroed.
    EXPECT_FLOAT_EQ(trails.GetTexel(8, 0).Strength, 0.0f);
    EXPECT_FLOAT_EQ(trails.GetTexel(9, 0).Strength, 0.0f);
    EXPECT_FLOAT_EQ(trails.GetTexel(0, 8).Strength, 0.0f);

    // Dirty rect crossing (-1..1, -1..1) splits into 4 physical atlas rects summing to 9 texels.
    trails.ClearDirtyRect();
    trails.SetTexel(-1, -1, TrampledVegetationTexel{ 0.5f, 0.0f, 0.0f, 0.2f });
    trails.SetTexel(1, 1, TrampledVegetationTexel{ 0.5f, 0.0f, 0.0f, 0.2f });
    std::array<VegetationTrailUploadRect, 4> rects{};
    const uint32 count = trails.GetPendingUploadRects(rects);
    EXPECT_EQ(count, 4u);
    uint64 total = 0u;
    for (uint32 i = 0u; i < count; ++i)
        total += rects[i].TexelCount();
    EXPECT_EQ(total, 9u);

    // Far teleport performs a full reset.
    const VegetationTrailScrollReport teleport = trails.UpdateFocus(Vector2(200.0f, -200.0f));
    EXPECT_TRUE(teleport.FullReset);
    EXPECT_EQ(teleport.ClearedTexelCount, 16u * 16u);
}

TEST(TrampledVegetationTrailsTests, ElasticRecoveryDecaysChannelsIndependentlyAndSnapsToZero)
{
    TrampledVegetationTrailsConfig cfg{};
    cfg.Resolution = 16u;
    cfg.TexelSize = 1.0f;
    cfg.StrengthRecoveryRate = 1.0f;
    cfg.LeanRecoveryRate = 2.0f;
    cfg.PaleRecoveryRate = 0.25f;
    TrampledVegetationTrails trails(cfg);
    trails.UpdateFocus(Vector2(0.0f, 0.0f));

    trails.SetTexel(0, 0, TrampledVegetationTexel{ 1.0f, 1.0f, 0.0f, 1.0f });
    trails.ClearDirtyRect();

    const VegetationTrailDirtyRect d1 = trails.StepRecovery(1.0f);
    EXPECT_FALSE(d1.IsEmpty());
    const TrampledVegetationTexel mid = trails.GetTexel(0, 0);
    EXPECT_NEAR(mid.Strength, std::exp(-1.0f), 1e-4f);
    EXPECT_NEAR(mid.LeanX, std::exp(-2.0f), 1e-4f);
    EXPECT_NEAR(mid.PaleAmount, std::exp(-0.25f), 1e-4f);
    EXPECT_GT(mid.PaleAmount, mid.Strength);
    EXPECT_GT(mid.Strength, mid.LeanX);

    trails.StepRecovery(60.0f);
    const TrampledVegetationTexel upright = trails.GetTexel(0, 0);
    EXPECT_FLOAT_EQ(upright.Strength, 0.0f);
    EXPECT_FLOAT_EQ(upright.LeanX, 0.0f);
    EXPECT_FLOAT_EQ(upright.LeanY, 0.0f);
    EXPECT_FLOAT_EQ(upright.PaleAmount, 0.0f);

    // Further step on fully upright grass reports empty dirty rect.
    EXPECT_TRUE(trails.StepRecovery(1.0f).IsEmpty());
}

TEST(TrampledVegetationTrailsTests, GuardsAgainstUninitializedNaNAndInfInputs)
{
    const float32 kNaN = std::numeric_limits<float32>::quiet_NaN();
    const float32 kInf = std::numeric_limits<float32>::infinity();

    TrampledVegetationTrails uninit{};
    EXPECT_FALSE(uninit.IsInitialized());
    EXPECT_FALSE(uninit.StampFootstep(VegetationFootstepStamp{}).Applied);
    EXPECT_FALSE(uninit.Sample(Vector2(0.0f, 0.0f)).InBounds);

    TrampledVegetationTrails trails = MakeDefaultTrails(16u, 0.5f);
    trails.SetTexel(0, 0, TrampledVegetationTexel{ 0.7f, 0.6f, 0.2f, 0.3f });

    VegetationFootstepStamp badStep{};
    badStep.CenterWorldXZ = Vector2(kNaN, 0.0f);
    EXPECT_FALSE(trails.StampFootstep(badStep).Applied);

    VegetationBodyPartingStamp badPart{};
    badPart.StartWorldXZ = Vector2(0.0f, kInf);
    EXPECT_FALSE(trails.StampBodyParting(badPart).Applied);

    EXPECT_TRUE(trails.StepRecovery(kNaN).IsEmpty());
    EXPECT_TRUE(trails.StepRecovery(-2.0f).IsEmpty());
    EXPECT_FALSE(trails.Sample(Vector2(kNaN, 0.0f)).InBounds);

    trails.SetTexel(1, 0, TrampledVegetationTexel{ kNaN, kInf, -kInf, kNaN });
    const TrampledVegetationTexel sanitized = trails.GetTexel(1, 0);
    EXPECT_TRUE(std::isfinite(sanitized.Strength));
    EXPECT_TRUE(std::isfinite(sanitized.LeanX));
    EXPECT_TRUE(std::isfinite(sanitized.LeanY));
    EXPECT_TRUE(std::isfinite(sanitized.PaleAmount));
    EXPECT_FLOAT_EQ(sanitized.Strength, 0.0f);
    EXPECT_FLOAT_EQ(sanitized.LeanX, 0.0f);
    EXPECT_FLOAT_EQ(sanitized.LeanY, 0.0f);
    EXPECT_FLOAT_EQ(sanitized.PaleAmount, 0.0f);
}

TEST(GpuTerrainReadbackQueueTests, FreezesTileIndexAndPublishesAtomically)
{
    GpuTerrainReadbackQueueConfig cfg{};
    cfg.MaxPendingRequests = 4u;
    cfg.InitialFallbackHeight = -5.0f;
    GpuTerrainReadbackQueue queue(cfg);

    // Before first completion, readers see fallback height.
    bool hit = true;
    EXPECT_FLOAT_EQ(queue.SampleHeight(1.0f, 1.0f, &hit), -5.0f);
    EXPECT_FALSE(hit);

    TerrainReadbackSnapshotDesc desc1{};
    desc1.TileSize = 10.0f;
    desc1.SamplesPerSide = 3u;
    desc1.FallbackHeight = -1.0f;

    std::vector<TerrainTileIndexEntry> mutableTiles{
        TerrainTileIndexEntry{ 0, 0, 0u, 0.0f, 1.0f }
    };
    const uint64 req1 = queue.ScheduleReadback(desc1, mutableTiles);
    ASSERT_NE(req1, GpuTerrainReadbackQueue::kInvalidRequestId);

    // Mutating caller's tile list after scheduling MUST NOT affect the frozen snapshot.
    mutableTiles[0].TileX = 99;
    mutableTiles[0].BaseHeight = 500.0f;

    std::vector<float32> heights1(9u, 2.0f);
    ASSERT_TRUE(queue.CompleteReadback(req1, heights1));

    const std::shared_ptr<const TerrainReadbackSnapshot> snap1 = queue.AcquireSnapshot();
    ASSERT_NE(snap1, nullptr);
    EXPECT_EQ(snap1->GetGeneration(), 1u);
    EXPECT_NEAR(queue.SampleHeight(5.0f, 5.0f, &hit), 2.0f, 1e-5f);
    EXPECT_TRUE(hit);

    // Schedule a second readback that moves the tile to (1, 0) with height 8.0.
    // While req2 is pending, snap1 and queue queries stay strictly at height 2.0 on tile (0, 0).
    std::vector<TerrainTileIndexEntry> tiles2{
        TerrainTileIndexEntry{ 1, 0, 0u, 0.0f, 1.0f }
    };
    const uint64 req2 = queue.ScheduleReadback(desc1, tiles2);
    ASSERT_NE(req2, GpuTerrainReadbackQueue::kInvalidRequestId);
    EXPECT_NEAR(queue.SampleHeight(5.0f, 5.0f, &hit), 2.0f, 1e-5f);
    EXPECT_TRUE(hit);
    EXPECT_FLOAT_EQ(queue.SampleHeight(15.0f, 5.0f, &hit), -1.0f);
    EXPECT_FALSE(hit);

    // Completing req2 atomically publishes tile (1, 0) + height 8.0 together.
    std::vector<float32> heights2(9u, 8.0f);
    ASSERT_TRUE(queue.CompleteReadback(req2, std::move(heights2)));
    EXPECT_EQ(queue.GetPublishedGeneration(), 2u);
    EXPECT_FLOAT_EQ(queue.SampleHeight(5.0f, 5.0f, &hit), -1.0f);
    EXPECT_FALSE(hit);
    EXPECT_NEAR(queue.SampleHeight(15.0f, 5.0f, &hit), 8.0f, 1e-5f);
    EXPECT_TRUE(hit);

    // Older handle held by a concurrent reader remains immutable at generation 1.
    EXPECT_EQ(snap1->GetGeneration(), 1u);
    EXPECT_NEAR(snap1->SampleHeight(5.0f, 5.0f), 2.0f, 1e-5f);
}

TEST(GpuTerrainReadbackQueueTests, BilinearSamplingAndCentralDifferenceNormalAreAccurate)
{
    GpuTerrainReadbackQueue queue;

    TerrainReadbackSnapshotDesc desc{};
    desc.TileSize = 4.0f;
    desc.SamplesPerSide = 5u; // spacing = 1.0m
    desc.FallbackHeight = 0.0f;

    // Linear ramp height(x, z) = 1.5 + 0.5 * x - 0.25 * z
    const std::array<TerrainTileIndexEntry, 1> tiles{
        TerrainTileIndexEntry{ 0, 0, 0u, 1.5f, 1.0f }
    };
    const uint64 req = queue.ScheduleReadback(desc, tiles);
    ASSERT_NE(req, GpuTerrainReadbackQueue::kInvalidRequestId);

    std::vector<float32> heights(25u, 0.0f);
    for (uint32 z = 0u; z < 5u; ++z)
    {
        for (uint32 x = 0u; x < 5u; ++x)
            heights[z * 5u + x] = 0.5f * static_cast<float32>(x) - 0.25f * static_cast<float32>(z);
    }
    ASSERT_TRUE(queue.CompleteReadback(req, std::move(heights)));

    bool hit = false;
    const float32 h = queue.SampleHeight(2.3f, 1.6f, &hit);
    EXPECT_TRUE(hit);
    EXPECT_NEAR(h, 1.5f + 0.5f * 2.3f - 0.25f * 1.6f, 1e-4f);

    const Vector3 expectedNormal = Vector3(-0.5f, 1.0f, 0.25f).Normalize();
    const Vector3 normal = queue.SampleNormal(2.0f, 2.0f);
    EXPECT_NEAR(normal.x, expectedNormal.x, 1e-4f);
    EXPECT_NEAR(normal.y, expectedNormal.y, 1e-4f);
    EXPECT_NEAR(normal.z, expectedNormal.z, 1e-4f);

    // Tile boundary falls back smoothly to one-sided differences.
    const Vector3 edgeNormal = queue.SampleNormal(0.05f, 0.05f, 0.5f);
    EXPECT_NEAR(edgeNormal.Length(), 1.0f, 1e-4f);
    EXPECT_LT(edgeNormal.x, -0.3f);
    EXPECT_GT(edgeNormal.z, 0.1f);
}

TEST(GpuTerrainReadbackQueueTests, BoundedQueueEvictsOldestAndRejectsStaleOrShortBuffers)
{
    GpuTerrainReadbackQueueConfig cfg{};
    cfg.MaxPendingRequests = 2u;
    GpuTerrainReadbackQueue queue(cfg);

    TerrainReadbackSnapshotDesc desc{};
    desc.TileSize = 8.0f;
    desc.SamplesPerSide = 2u; // 4 floats required
    const std::array<TerrainTileIndexEntry, 1> tiles{
        TerrainTileIndexEntry{ 0, 0, 0u, 0.0f, 1.0f }
    };

    const uint64 id1 = queue.ScheduleReadback(desc, tiles);
    const uint64 id2 = queue.ScheduleReadback(desc, tiles);
    const uint64 id3 = queue.ScheduleReadback(desc, tiles); // evicts id1

    const std::vector<float32> validHeights(4u, 3.0f);
    const std::vector<float32> shortHeights(2u, 3.0f);

    // Evicted id1 cannot complete.
    EXPECT_FALSE(queue.CompleteReadback(id1, validHeights));
    // Short buffer rejected without consuming id3.
    EXPECT_FALSE(queue.CompleteReadback(id3, shortHeights));
    // Completing id3 publishes and supersedes older pending id2.
    EXPECT_TRUE(queue.CompleteReadback(id3, validHeights));
    EXPECT_FALSE(queue.CompleteReadback(id2, validHeights));

    const TerrainReadbackDiagnostics diag = queue.GetDiagnostics();
    EXPECT_EQ(diag.EvictedRequestCount, 1u);
    EXPECT_EQ(diag.CompletedRequestCount, 1u);
    EXPECT_EQ(diag.PendingRequestCount, 0u);
    EXPECT_GE(diag.RejectedRequestCount, 2u);
    EXPECT_GE(diag.StaleDroppedCount, 2u);
}

TEST(GpuTerrainReadbackQueueTests, NonFiniteHeightSamplesAndInvalidDescriptorsFallBackCleanly)
{
    GpuTerrainReadbackQueue queue;

    TerrainReadbackSnapshotDesc badDesc{};
    badDesc.TileSize = 0.0f;
    EXPECT_EQ(queue.ScheduleReadback(badDesc, {}), GpuTerrainReadbackQueue::kInvalidRequestId);

    // Duplicate tile coordinates rejected.
    TerrainReadbackSnapshotDesc desc{};
    desc.TileSize = 10.0f;
    desc.SamplesPerSide = 2u;
    desc.FallbackHeight = 7.0f;
    const std::array<TerrainTileIndexEntry, 2> dupTiles{
        TerrainTileIndexEntry{ 0, 0, 0u, 0.0f, 1.0f },
        TerrainTileIndexEntry{ 0, 0, 4u, 0.0f, 1.0f }
    };
    EXPECT_EQ(queue.ScheduleReadback(desc, dupTiles), GpuTerrainReadbackQueue::kInvalidRequestId);

    const std::array<TerrainTileIndexEntry, 1> tiles{
        TerrainTileIndexEntry{ 0, 0, 0u, 0.0f, 1.0f }
    };
    const uint64 req = queue.ScheduleReadback(desc, tiles);
    ASSERT_NE(req, GpuTerrainReadbackQueue::kInvalidRequestId);

    const std::vector<float32> nanHeights{
        1.0f, std::numeric_limits<float32>::quiet_NaN(), 2.0f, 3.0f
    };
    ASSERT_TRUE(queue.CompleteReadback(req, nanHeights));

    bool hit = true;
    const float32 h = queue.SampleHeight(5.0f, 5.0f, &hit);
    EXPECT_FALSE(hit);
    EXPECT_FLOAT_EQ(h, 7.0f);
    EXPECT_GE(queue.GetDiagnostics().NonFiniteQueries, 1u);
}

TEST(VegetationTrailsTests, AutomaticTrackingRequiresActiveTerrain)
{
    using namespace GameEngine;
    ECS::World world;
    const auto walker = world.CreateEntity();
    world.AddComponentImmediate(walker, Components::WorldTransform{});
    const auto terrain = world.CreateEntity();
    world.AddComponentImmediate(terrain, Components::Terrain{});
    world.SetEntityEnabledImmediate(terrain, false);
    ECS::SystemManager schedule;
    auto& system = *schedule.AddSystem<TerrainECS::VegetationTrailSystem>();
    schedule.SetPerformanceTracking(true);
    const auto& updates = schedule.GetPerformanceData().front().UpdateCount;
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(updates, 0u);

    world.SetEntityEnabledImmediate(terrain, true);
    schedule.Update(world, 1.0f / 60.0f);
    world.AddComponentImmediate(terrain, ECS::ComponentDisabled<Components::Terrain>{});
    const uint32 before = updates;
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(updates, before);

    world.GetComponentForWrite<Components::WorldTransform>(walker)->Position = {1.0, 0.0, 0.0};
    world.RemoveComponentImmediate<ECS::ComponentDisabled<Components::Terrain>>(terrain);
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 0u);
    world.GetComponentForWrite<Components::WorldTransform>(walker)->Position = {2.0, 0.0, 0.0};
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 1u);

    world.RemoveComponentImmediate<Components::Terrain>(terrain);
    system.SetFocus(Mathematics::Vector2(0.0f, 0.0f));
    const uint32 focused = updates;
    schedule.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(updates, focused + 1u);
}

TEST(VegetationTrailsTests, SystemStampsMovingEntitiesAndPublishesDirtySnapshot)
{
    using namespace GameEngine;
    using namespace GameEngine::TerrainECS;
    VegetationTrailSystemConfig cfg{};
    cfg.TrailsConfig.Resolution = 32u;
    cfg.TrailsConfig.TexelSize = 0.5f;
    cfg.StampRadius = 0.8f;
    cfg.StampStrength = 0.9f;
    cfg.EnableRecovery = false;

    VegetationTrailSystem system(cfg);
    EXPECT_STREQ(system.GetName(), "VegetationTrailSystem");

    ECS::World world;
    const ECS::EntityHandle walker = world.CreateEntity();
    Components::WorldTransform xform{};
    xform.Position = Mathematics::WorldPosition{ -1.0, 0.0, 0.0 };
    xform.Version = 1u;
    world.AddComponentImmediate(walker, xform);

    system.SetFocus(Vector2(0.0f, 0.0f));
    system.ConsumeDirtySnapshot();

    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 0u);

    auto* mutXform = world.GetComponentForWrite<Components::WorldTransform>(walker);
    ASSERT_NE(mutXform, nullptr);
    mutXform->Position = Mathematics::WorldPosition{ 1.0, 0.0, 0.0 };
    mutXform->Version = 2u;

    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(system.GetLastStampCount(), 1u);

    const VegetationTrailDirtySnapshot snapshot = system.ConsumeDirtySnapshot();
    EXPECT_GT(snapshot.Generation, 0u);
    EXPECT_FALSE(snapshot.DirtyRect.IsEmpty());
    EXPECT_GT(snapshot.UploadRectCount, 0u);
    EXPECT_GT(system.GetTrails().Sample(Vector2(0.0f, 0.0f)).Strength, 0.0f);
}

TEST(GpuTerrainReadbackQueueTests, ReadbackPumpCompletesAndInvokesCallback)
{
    using namespace GameEngine;
    using namespace GameEngine::TerrainECS;
    GpuTerrainReadbackQueue queue;
    GpuTerrainReadbackPump pump(queue);

    uint64 callbackGen = 0u;
    uint32 callbackCount = 0u;
    pump.SetSnapshotCallback([&](const std::shared_ptr<const TerrainReadbackSnapshot>& snapshot)
    {
        callbackGen = snapshot->GetGeneration();
        ++callbackCount;
    });

    TerrainReadbackSnapshotDesc desc{};
    desc.TileSize = 10.0f;
    desc.SamplesPerSide = 2u;
    const std::array<TerrainTileIndexEntry, 1> tiles{
        TerrainTileIndexEntry{ 0, 0, 0u, 0.0f, 1.0f }
    };

    const uint64 reqId = pump.Schedule(desc, tiles);
    ASSERT_NE(reqId, GpuTerrainReadbackQueue::kInvalidRequestId);
    EXPECT_EQ(pump.GetInFlightCount(), 1u);

    // Not ready yet: zero completions, callback stays silent.
    EXPECT_EQ(pump.Pump([](uint64, std::vector<float32>&) { return false; }), 0u);
    EXPECT_EQ(callbackCount, 0u);

    // Ready on next pump: completes request and fires callback once.
    const uint32 completed = pump.Pump([reqId](uint64 id, std::vector<float32>& outHeights)
    {
        if (id != reqId)
            return false;
        outHeights = { 4.0f, 4.0f, 4.0f, 4.0f };
        return true;
    });
    EXPECT_EQ(completed, 1u);
    EXPECT_EQ(pump.GetInFlightCount(), 0u);
    EXPECT_EQ(callbackCount, 1u);
    EXPECT_EQ(callbackGen, queue.GetPublishedGeneration());
    EXPECT_FLOAT_EQ(queue.SampleHeight(5.0f, 5.0f), 4.0f);

    // Subsequent pump with no new generation does not re-fire callback.
    EXPECT_EQ(pump.Pump(), 0u);
    EXPECT_EQ(callbackCount, 1u);
}

} // namespace
