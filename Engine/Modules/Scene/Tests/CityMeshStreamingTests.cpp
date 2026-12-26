#include "Scene/CityMeshStreamer.h"

#include <gtest/gtest.h>

#include <array>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Scene;
using Mathematics::Plane;
using Mathematics::Vector3;

namespace
{

TEST(CityMeshStreamingTests, CoalescesDirtyFlagsAndReportsSupersededRevisions)
{
    CityMeshStreamer streamer;
    std::vector<CityChunkRebuildRequest> executed;
    streamer.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
        executed.push_back(req);
        return CityChunkRebuildResult{true, 0.5};
    });

    EXPECT_EQ(streamer.MarkDirty({2, -3}, CityChunkDirtyFlags::None), 0u);
    EXPECT_EQ(streamer.GetPendingCount(), 0u);

    const uint64 rev1 = streamer.MarkDirty({2, -3}, CityChunkDirtyFlags::Buildings);
    const uint64 rev2 = streamer.MarkDirty({2, -3}, CityChunkDirtyFlags::Roads);
    const uint64 rev3 = streamer.MarkDirty({2, -3}, CityChunkDirtyFlags::Props);

    EXPECT_LT(rev1, rev2);
    EXPECT_LT(rev2, rev3);
    EXPECT_EQ(streamer.GetPendingCount(), 1u);

    const CityMeshStreamTelemetry telemetry = streamer.Step(5.0);
    EXPECT_EQ(telemetry.RebuiltThisFrame, 1u);
    EXPECT_EQ(telemetry.SkippedStale, 2u);
    EXPECT_EQ(telemetry.PendingChunks, 0u);
    EXPECT_EQ(telemetry.DroppedOrDeferred, 0u);
    EXPECT_DOUBLE_EQ(telemetry.SpentMs, 0.5);

    ASSERT_EQ(executed.size(), 1u);
    EXPECT_EQ(executed[0].Revision, rev3);
    EXPECT_TRUE(HasCityChunkDirtyFlag(executed[0].DirtyFlags, CityChunkDirtyFlags::Buildings));
    EXPECT_TRUE(HasCityChunkDirtyFlag(executed[0].DirtyFlags, CityChunkDirtyFlags::Roads));
    EXPECT_TRUE(HasCityChunkDirtyFlag(executed[0].DirtyFlags, CityChunkDirtyFlags::Props));
    EXPECT_FALSE(HasCityChunkDirtyFlag(executed[0].DirtyFlags, CityChunkDirtyFlags::Foliage));
}

TEST(CityMeshStreamingTests, SubmitRevisionSkipsObsoleteAndDuplicateRevisions)
{
    CityMeshStreamer streamer;
    std::vector<uint64> builtRevisions;
    streamer.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
        builtRevisions.push_back(req.Revision);
        return CityChunkRebuildResult{true, 0.5};
    });

    EXPECT_TRUE(streamer.SubmitRevision({0, 0}, 5u, CityChunkDirtyFlags::Terrain));
    EXPECT_FALSE(streamer.SubmitRevision({0, 0}, 5u, CityChunkDirtyFlags::Buildings)); // Duplicate
    EXPECT_FALSE(streamer.SubmitRevision({0, 0}, 3u, CityChunkDirtyFlags::Roads));     // Obsolete
    EXPECT_TRUE(streamer.SubmitRevision({0, 0}, 8u, CityChunkDirtyFlags::Lighting));   // Newer

    const CityMeshStreamTelemetry t1 = streamer.Step(5.0);
    EXPECT_EQ(t1.RebuiltThisFrame, 1u);
    EXPECT_EQ(t1.SkippedStale, 3u); // 2 rejected + 1 superseded (rev 5)
    ASSERT_EQ(builtRevisions.size(), 1u);
    EXPECT_EQ(builtRevisions[0], 8u);

    // Submitting an older revision after rebuild must still be skipped.
    EXPECT_FALSE(streamer.SubmitRevision({0, 0}, 7u, CityChunkDirtyFlags::Props));
    const CityMeshStreamTelemetry t2 = streamer.Step(5.0);
    EXPECT_EQ(t2.RebuiltThisFrame, 0u);
    EXPECT_EQ(t2.SkippedStale, 1u);
    EXPECT_EQ(streamer.GetTotalSkippedStale(), 4u);
}

TEST(CityMeshStreamingTests, PriorityOrdersByDistanceAndFrustumBoost)
{
    CityMeshStreamerConfig cfg{};
    cfg.ChunkSizeMeters = 64.0f;
    cfg.DistanceWeight = 1.0f;
    cfg.DistanceFalloffMeters = 256.0f;
    cfg.FrustumBoost = 2.0f;
    CityMeshStreamer streamer(cfg);

    std::vector<CityChunkCoord> order;
    streamer.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
        order.push_back(req.Coord);
        return CityChunkRebuildResult{true, 1.0};
    });

    // Plane keeping Z >= 0.5 inside frustum so {0, -1} (Z in [-64, 0]) is strictly outside
    // while remaining equidistant to {0, 0} (Z in [0, 64]) from the camera at the origin.
    const std::array<Plane, 1> planes{
        Plane{Vector3{0.0f, 0.0f, 1.0f}, -0.5f}};
    CityMeshViewState view{};
    view.CameraPosition = Vector3{0.0f, 0.0f, 0.0f};
    view.CameraForward = Vector3{0.0f, 0.0f, 1.0f};
    view.FrustumPlanes = planes;
    view.HasFrustum = true;

    streamer.MarkDirty({0, -1}, CityChunkDirtyFlags::Buildings); // Behind camera (outside frustum), close
    streamer.MarkDirty({0, 2}, CityChunkDirtyFlags::Buildings);  // In front (in frustum), farther
    streamer.MarkDirty({0, 0}, CityChunkDirtyFlags::Buildings);  // In front (in frustum), closest

    const CityMeshStreamTelemetry t = streamer.Step(10.0, view);
    EXPECT_EQ(t.RebuiltThisFrame, 3u);
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], (CityChunkCoord{0, 0}));
    EXPECT_EQ(order[1], (CityChunkCoord{0, 2}));
    EXPECT_EQ(order[2], (CityChunkCoord{0, -1}));
}

TEST(CityMeshStreamingTests, UrgentAndAntiStarvationAgingPreemptFreshNearbyChunks)
{
    CityMeshStreamerConfig cfg{};
    cfg.StarvationAgeFrames = 3u;
    cfg.InitialEstimatedChunkMs = 1.0;
    CityMeshStreamer streamer(cfg);

    std::vector<CityChunkCoord> order;
    streamer.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
        order.push_back(req.Coord);
        return CityChunkRebuildResult{true, 2.0};
    });

    CityMeshViewState view{};
    view.CameraPosition = Vector3{0.0f, 0.0f, 0.0f};

    // Frame 0: mark a far chunk dirty. Keep budget small enough that near chunks win until aging triggers.
    const CityChunkCoord farChunk{10, 10};
    streamer.MarkDirty(farChunk, CityChunkDirtyFlags::Buildings);
    streamer.MarkDirty({0, 0}, CityChunkDirtyFlags::Buildings);
    EXPECT_EQ(streamer.Step(1.0, view).RebuiltThisFrame, 1u);
    EXPECT_EQ(order.back(), (CityChunkCoord{0, 0}));

    // Frame 1: fresh near chunk arrives -> wins while far chunk age is 1 (< 3).
    streamer.MarkDirty({0, 1}, CityChunkDirtyFlags::Buildings);
    EXPECT_EQ(streamer.Step(1.0, view).RebuiltThisFrame, 1u);
    EXPECT_EQ(order.back(), (CityChunkCoord{0, 1}));

    // Frame 2: fresh near chunk arrives -> wins while far chunk age is 2 (< 3).
    streamer.MarkDirty({1, 0}, CityChunkDirtyFlags::Buildings);
    const CityMeshStreamTelemetry t2 = streamer.Step(1.0, view);
    EXPECT_EQ(order.back(), (CityChunkCoord{1, 0}));
    EXPECT_EQ(t2.MaxAgeFrames, 2u);

    // Frame 3: far chunk reaches age 3 (StarvationAgeFrames) and preempts even a fresh nearby chunk.
    streamer.MarkDirty({0, 0}, CityChunkDirtyFlags::Roads);
    const CityMeshStreamTelemetry t3 = streamer.Step(1.0, view);
    EXPECT_EQ(order.back(), farChunk);
    EXPECT_EQ(t3.PendingChunks, 1u);

    // Frame 4: urgent flag on a distant chunk preempts a closer normal chunk.
    const CityChunkCoord urgentFar{20, 20};
    streamer.MarkDirty(urgentFar, CityChunkDirtyFlags::Collision, true);
    streamer.Step(1.0, view);
    EXPECT_EQ(order.back(), urgentFar);
}

TEST(CityMeshStreamingTests, BudgetedStepReportsDeferralAndForwardProgressPolicy)
{
    CityMeshStreamerConfig cfg{};
    cfg.InitialEstimatedChunkMs = 3.0;
    cfg.GuaranteeForwardProgress = true;
    CityMeshStreamer streamer(cfg);

    streamer.SetRebuildCallback([](const CityChunkRebuildRequest&) {
        return CityChunkRebuildResult{true, 3.0};
    });

    for (int i = 0; i < 4; ++i)
    {
        streamer.MarkDirty({i, 0}, CityChunkDirtyFlags::Buildings);
    }

    // With budget 2.0 < estimate 3.0, GuaranteeForwardProgress still rebuilds 1 chunk and defers 3.
    const CityMeshStreamTelemetry t1 = streamer.Step(2.0);
    EXPECT_EQ(t1.RebuiltThisFrame, 1u);
    EXPECT_EQ(t1.PendingChunks, 3u);
    EXPECT_EQ(t1.DroppedOrDeferred, 3u);
    EXPECT_DOUBLE_EQ(t1.SpentMs, 3.0);

    // Disabling GuaranteeForwardProgress defers all 3 when budget < estimate.
    cfg.GuaranteeForwardProgress = false;
    streamer.SetConfig(cfg);
    const CityMeshStreamTelemetry t2 = streamer.Step(2.0);
    EXPECT_EQ(t2.RebuiltThisFrame, 0u);
    EXPECT_EQ(t2.PendingChunks, 3u);
    EXPECT_EQ(t2.DroppedOrDeferred, 3u);
    EXPECT_DOUBLE_EQ(t2.SpentMs, 0.0);

    // Zero budget never executes work.
    cfg.GuaranteeForwardProgress = true;
    streamer.SetConfig(cfg);
    const CityMeshStreamTelemetry t3 = streamer.Step(0.0);
    EXPECT_EQ(t3.RebuiltThisFrame, 0u);
    EXPECT_EQ(t3.DroppedOrDeferred, 3u);
}

TEST(CityMeshStreamingTests, AdaptiveCostEstimatorTracksHeavyAndLightChunks)
{
    CityMeshStreamerConfig cfg{};
    cfg.InitialEstimatedChunkMs = 1.0;
    cfg.CostEmaAlpha = 0.5;
    cfg.MaxSingleChunkMsHint = 50.0;
    CityMeshStreamer streamer(cfg);

    const CityChunkCoord heavy{1, 1};
    const CityChunkCoord light{2, 2};
    streamer.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
        return CityChunkRebuildResult{true, req.Coord == heavy ? 9.0 : 1.0};
    });

    streamer.MarkDirty(heavy, CityChunkDirtyFlags::Buildings);
    streamer.Step(20.0);

    // Global EMA moves from 1.0 -> 0.5*9 + 0.5*1 = 5.0; heavy chunk estimate blends (9.0 + 5.0)/2 = 7.0.
    EXPECT_DOUBLE_EQ(streamer.GetEstimatedChunkCostMs(), 5.0);
    EXPECT_DOUBLE_EQ(streamer.GetEstimatedChunkCostMs(heavy), 7.0);
    EXPECT_DOUBLE_EQ(streamer.GetEstimatedChunkCostMs(light), 5.0);

    streamer.MarkDirty(light, CityChunkDirtyFlags::Props);
    streamer.Step(20.0);
    // Global EMA moves from 5.0 -> 0.5*1 + 0.5*5 = 3.0; light blends (1.0 + 3.0)/2 = 2.0.
    EXPECT_DOUBLE_EQ(streamer.GetEstimatedChunkCostMs(), 3.0);
    EXPECT_DOUBLE_EQ(streamer.GetEstimatedChunkCostMs(light), 2.0);
    EXPECT_GT(streamer.GetEstimatedChunkCostMs(heavy), streamer.GetEstimatedChunkCostMs(light));
}

TEST(CityMeshStreamingTests, FailedRebuildStaysPendingAndCancelRemoveClearWork)
{
    CityMeshStreamer streamer;
    bool failNext = true;
    streamer.SetRebuildCallback([&](const CityChunkRebuildRequest&) {
        return CityChunkRebuildResult{!failNext, 0.5};
    });

    streamer.MarkDirty({3, 4}, CityChunkDirtyFlags::Roads);
    const CityMeshStreamTelemetry failed = streamer.Step(5.0);
    EXPECT_EQ(failed.RebuiltThisFrame, 0u);
    EXPECT_EQ(failed.FailedThisFrame, 1u);
    EXPECT_EQ(failed.PendingChunks, 1u);

    failNext = false;
    const CityMeshStreamTelemetry retried = streamer.Step(5.0);
    EXPECT_EQ(retried.RebuiltThisFrame, 1u);
    EXPECT_EQ(retried.PendingChunks, 0u);

    // Cancel preserves revision history; Remove drops tracked record completely.
    streamer.MarkDirty({5, 6}, CityChunkDirtyFlags::Terrain);
    EXPECT_TRUE(streamer.CancelChunk({5, 6}));
    EXPECT_FALSE(streamer.CancelChunk({5, 6}));
    EXPECT_EQ(streamer.GetPendingCount(), 0u);
    CityChunkStateSnapshot snap{};
    ASSERT_TRUE(streamer.GetChunkState({5, 6}, snap));
    EXPECT_FALSE(snap.Pending);
    EXPECT_EQ(snap.LatestRevision, 1u);
    EXPECT_EQ(snap.RebuiltRevision, 1u);
    EXPECT_EQ(streamer.GetTotalCancelled(), 1u);

    EXPECT_TRUE(streamer.RemoveChunk({5, 6}));
    EXPECT_FALSE(streamer.GetChunkState({5, 6}, snap));

    streamer.MarkDirty({7, 8}, CityChunkDirtyFlags::Foliage);
    streamer.Clear();
    EXPECT_EQ(streamer.GetPendingCount(), 0u);
    EXPECT_EQ(streamer.GetTrackedChunkCount(), 0u);
    EXPECT_EQ(streamer.GetCurrentFrame(), 0u);
}

TEST(CityMeshStreamingTests, DeterministicTieBreakingAcrossInsertionOrders)
{
    const std::array<CityChunkCoord, 4> orderA{
        CityChunkCoord{1, 1}, CityChunkCoord{-1, -1}, CityChunkCoord{-1, 1}, CityChunkCoord{1, -1}};
    const std::array<CityChunkCoord, 4> orderB{
        CityChunkCoord{1, -1}, CityChunkCoord{-1, 1}, CityChunkCoord{1, 1}, CityChunkCoord{-1, -1}};

    auto runOrder = [](const std::array<CityChunkCoord, 4>& input) {
        CityMeshStreamer streamer;
        std::vector<CityChunkCoord> output;
        streamer.SetRebuildCallback([&](const CityChunkRebuildRequest& req) {
            output.push_back(req.Coord);
            return CityChunkRebuildResult{true, 0.5};
        });
        for (const CityChunkCoord& coord : input)
        {
            streamer.MarkDirty(coord, CityChunkDirtyFlags::Buildings);
        }
        CityMeshViewState view{};
        view.CameraPosition = Vector3{32.0f, 0.0f, 32.0f};
        streamer.Step(10.0, view);
        return output;
    };

    const std::vector<CityChunkCoord> outA = runOrder(orderA);
    const std::vector<CityChunkCoord> outB = runOrder(orderB);
    EXPECT_EQ(outA, outB);
}

} // namespace
