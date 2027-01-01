#include "Terrain/WorldTopology.h"

#include <gtest/gtest.h>

#include <cmath>

namespace GameEngine::Terrain
{
namespace
{

using Mathematics::Vector3;

TEST(WorldTopology, CurvedWorldProjectionMatchesPlanetAndRingAndRoundTrips)
{
    const Vector3 cam(0.0f, 0.0f, 0.0f);
    const Vector3 ahead(120.0f, 5.0f, 0.0f);

    const CurvedWorldProjection flat({WorldCurveKind::Flat, 1000.0f});
    EXPECT_NEAR((flat.BendPoint(ahead, cam) - ahead).Length(), 0.0f, 1e-5f);

    const CurvedWorldProjection planet({WorldCurveKind::SmallPlanet, 1000.0f});
    const Vector3 bentPlanet = planet.BendPoint(ahead, cam);
    EXPECT_LT(bentPlanet.y, ahead.y);
    const Vector3 unbentPlanet = planet.UnbendPoint(bentPlanet, cam);
    EXPECT_NEAR((unbentPlanet - ahead).Length(), 0.0f, 1e-3f);

    const CurvedWorldProjection ring({WorldCurveKind::RingWorld, 1000.0f});
    const Vector3 bentRing = ring.BendPoint(ahead, cam);
    EXPECT_GT(bentRing.y, ahead.y);
    const Vector3 unbentRing = ring.UnbendPoint(bentRing, cam);
    EXPECT_NEAR((unbentRing - ahead).Length(), 0.0f, 1e-3f);
    EXPECT_GT(ring.EffectiveGravity(ahead, cam).y, -9.81f);
}

TEST(WorldTopology, WalkSurfaceFieldSupportsSpheresAndSixSidedRoundedRooms)
{
    WalkSurfaceField outerMoon;
    outerMoon.AddSphericalMoon(Vector3(0.0f, 0.0f, 0.0f), 10.0f, false);
    const WalkSurfaceSample moonTop = outerMoon.Query(Vector3(0.0f, 12.0f, 0.0f));
    ASSERT_TRUE(moonTop.Valid);
    EXPECT_NEAR(moonTop.Up.y, 1.0f, 1e-4f);
    EXPECT_NEAR(moonTop.SignedAltitude, 2.0f, 1e-4f);

    WalkSurfaceField hollow;
    hollow.AddSphericalMoon(Vector3(0.0f, 0.0f, 0.0f), 10.0f, true);
    const WalkSurfaceSample hollowFloor = hollow.Query(Vector3(0.0f, -8.0f, 0.0f));
    ASSERT_TRUE(hollowFloor.Valid);
    EXPECT_NEAR(hollowFloor.Up.y, 1.0f, 1e-4f);

    WalkSurfaceField room;
    room.AddRoundedRoomBox(Vector3(-5.0f, -5.0f, -5.0f), Vector3(5.0f, 5.0f, 5.0f), 1.0f);
    EXPECT_NEAR(room.Query(Vector3(0.0f, -4.5f, 0.0f)).Up.y, 1.0f, 1e-3f);
    EXPECT_NEAR(room.Query(Vector3(0.0f, 4.5f, 0.0f)).Up.y, -1.0f, 1e-3f);
    EXPECT_NEAR(room.Query(Vector3(4.5f, 0.0f, 0.0f)).Up.x, -1.0f, 1e-3f);

    Vector3 right{};
    Vector3 forward{};
    WalkSurfaceField::AlignWalkingBasis(Vector3(0.0f, 0.0f, 1.0f), Vector3(-1.0f, 0.0f, 0.0f), right, forward);
    EXPECT_NEAR(right.Length(), 1.0f, 1e-4f);
    EXPECT_NEAR(forward.Length(), 1.0f, 1e-4f);
    EXPECT_NEAR(Vector3::Dot(right, forward), 0.0f, 1e-4f);
}

TEST(WorldTopology, OctreePieceStreamerKeepsParentUntilAllChildrenFinish)
{
    PieceStreamerConfig cfg{};
    cfg.RootCenter = Vector3(0.0f, 0.0f, 0.0f);
    cfg.RootSizeMeters = 100.0f;
    cfg.FinestCubeMeters = 50.0f;
    cfg.SplitDistanceRatio = 1.5f;
    cfg.CollapseDistanceRatio = 2.0f;

    HierarchicalPieceStreamer streamer(cfg);
    auto alwaysBuild = [](const PieceCubeKey&) { return true; };

    // Build root.
    streamer.Update(Vector3(0.0f, 0.0f, 0.0f), 1u, alwaysBuild);
    EXPECT_FALSE(streamer.HasCoverageHoles());
    EXPECT_EQ(streamer.ActiveCubeCount(), 1u);

    // Budgeted child builds (2 per frame): parent must stay active until all 8 finish!
    for (int step = 0; step < 3; ++step)
    {
        streamer.Update(Vector3(0.0f, 0.0f, 0.0f), 2u, alwaysBuild);
        EXPECT_FALSE(streamer.HasCoverageHoles());
        EXPECT_EQ(streamer.ActiveCubeCount(), 1u);
        EXPECT_GT(streamer.PendingChildCount(), 0u);
    }

    // Final 2 children finish -> atomic swap to 8 active children.
    streamer.Update(Vector3(0.0f, 0.0f, 0.0f), 2u, alwaysBuild);
    EXPECT_FALSE(streamer.HasCoverageHoles());
    EXPECT_EQ(streamer.ActiveCubeCount(), 8u);
    EXPECT_EQ(streamer.PendingChildCount(), 0u);

    // Retreat beyond collapse range -> back to 1 coarse root.
    streamer.Update(Vector3(500.0f, 0.0f, 0.0f), 4u, alwaysBuild);
    EXPECT_FALSE(streamer.HasCoverageHoles());
    EXPECT_EQ(streamer.ActiveCubeCount(), 1u);
}

} // namespace
} // namespace GameEngine::Terrain
