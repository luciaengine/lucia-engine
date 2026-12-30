#include "Physics/PhysicsPlacementSolver.h"

#include <gtest/gtest.h>

using namespace GameEngine::Physics;

TEST(PhysicsPlacementTests, DropToRestLandsOnFloor)
{
    PlacementBody floor{};
    floor.EntityId = 1;
    floor.Position = Vector3(0.0f, -0.5f, 0.0f);
    floor.HalfExtents = Vector3(10.0f, 0.5f, 10.0f);
    floor.IsStatic = true;

    PlacementBody box{};
    box.EntityId = 2;
    box.Position = Vector3(0.0f, 3.0f, 0.0f);
    box.HalfExtents = Vector3(0.5f, 0.5f, 0.5f);
    box.IsSelected = true;

    PlacementOptions opts{};
    opts.Mode = PlacementMode::DropToRest;
    opts.MaxIterations = 300;
    const PlacementResult res = PhysicsPlacementSolver::Solve({floor, box}, opts);
    ASSERT_EQ(res.Deltas.size(), 1u);
    EXPECT_TRUE(res.Deltas[0].HitSurface);
    EXPECT_TRUE(res.Deltas[0].Moved);
    EXPECT_NEAR(res.Deltas[0].FinalPosition.y, 0.5f, 0.01f);
}

TEST(PhysicsPlacementTests, SlideStopsAgainstWall)
{
    PlacementBody wall{};
    wall.EntityId = 1;
    wall.Position = Vector3(3.0f, 1.0f, 0.0f);
    wall.HalfExtents = Vector3(0.5f, 2.0f, 5.0f);
    wall.IsStatic = true;

    PlacementBody box{};
    box.EntityId = 2;
    box.Position = Vector3(0.0f, 1.0f, 0.0f);
    box.HalfExtents = Vector3(0.5f, 0.5f, 0.5f);
    box.IsSelected = true;

    PlacementOptions opts{};
    opts.Mode = PlacementMode::SlideAgainstObstacles;
    opts.DesiredDelta = Vector3(10.0f, 0.0f, 0.0f);
    const PlacementResult res = PhysicsPlacementSolver::Solve({wall, box}, opts);
    ASSERT_EQ(res.Deltas.size(), 1u);
    EXPECT_TRUE(res.Deltas[0].HitSurface);
    EXPECT_NEAR(res.Deltas[0].FinalPosition.x, 2.0f, 0.01f);
    EXPECT_NEAR(res.Deltas[0].ContactNormal.x, -1.0f, 0.01f);
}

TEST(PhysicsPlacementTests, SeparateOverlapsResolvesInterpenetration)
{
    PlacementBody a{};
    a.EntityId = 1;
    a.Position = Vector3(0.0f, 0.0f, 0.0f);
    a.HalfExtents = Vector3(1.0f, 1.0f, 1.0f);
    a.IsSelected = true;

    PlacementBody b{};
    b.EntityId = 2;
    b.Position = Vector3(0.5f, 0.0f, 0.0f);
    b.HalfExtents = Vector3(1.0f, 1.0f, 1.0f);
    b.IsSelected = true;

    PlacementOptions opts{};
    opts.Mode = PlacementMode::SeparateOverlaps;
    const PlacementResult res = PhysicsPlacementSolver::Solve({a, b}, opts);
    EXPECT_TRUE(res.Converged);
    ASSERT_EQ(res.Deltas.size(), 2u);
    const float distX = std::fabs(res.Deltas[1].FinalPosition.x - res.Deltas[0].FinalPosition.x);
    EXPECT_GE(distX, 2.0f);
}

TEST(PhysicsPlacementTests, SnapToSurfaceAlignsOffsetAndNormal)
{
    PlacementBody platform{};
    platform.EntityId = 1;
    platform.Position = Vector3(0.0f, 0.0f, 0.0f);
    platform.HalfExtents = Vector3(5.0f, 0.5f, 5.0f);
    platform.IsStatic = true;

    PlacementBody prop{};
    prop.EntityId = 2;
    prop.Position = Vector3(0.0f, 5.0f, 0.0f);
    prop.HalfExtents = Vector3(0.5f, 0.5f, 0.5f);
    prop.IsSelected = true;

    PlacementOptions opts{};
    opts.Mode = PlacementMode::SnapToSurface;
    opts.SurfaceOffset = 0.0f;
    const PlacementResult res = PhysicsPlacementSolver::Solve({platform, prop}, opts);
    ASSERT_EQ(res.Deltas.size(), 1u);
    EXPECT_TRUE(res.Deltas[0].HitSurface);
    EXPECT_NEAR(res.Deltas[0].FinalPosition.y, 1.0f, 0.01f);
}
