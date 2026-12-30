#include "Physics/PhysicsGameplayVolumes.h"

#include <gtest/gtest.h>

using namespace GameEngine::Physics;

TEST(PhysicsGameplayVolumesTests, LaunchSolverHitsTargetAndDetectsOutOfReach)
{
    const Vector3 origin(0.0f, 0.0f, 0.0f);
    const Vector3 target(10.0f, 0.0f, 0.0f);
    const auto timed = SolveLaunchByFlightTime(origin, target, 2.0f);
    ASSERT_TRUE(timed.Reachable);
    const auto pts = PredictTrajectory(origin, timed.InitialVelocity, 2.0f, 11);
    EXPECT_NEAR(pts.back().x, 10.0f, 0.01f);
    EXPECT_NEAR(pts.back().y, 0.0f, 0.01f);

    const auto low = SolveLaunchBySpeed(origin, target, 12.0f, LaunchArcChoice::LowArc);
    const auto high = SolveLaunchBySpeed(origin, target, 12.0f, LaunchArcChoice::HighArc);
    ASSERT_TRUE(low.Reachable);
    ASSERT_TRUE(high.Reachable);
    EXPECT_GT(high.FlightTimeSeconds, low.FlightTimeSeconds);

    const auto fail = SolveLaunchBySpeed(origin, Vector3(100.0f, 0.0f, 0.0f), 5.0f);
    EXPECT_FALSE(fail.Reachable);
    EXPECT_FALSE(fail.Diagnostic.empty());
}

TEST(PhysicsGameplayVolumesTests, EffectorsAndMaterialMaps)
{
    AreaEffectorVolume fan{};
    fan.Center = Vector3(0.0f, 0.0f, 0.0f);
    fan.HalfExtents = Vector3(2.0f, 2.0f, 2.0f);
    fan.ForceDirection = Vector3(0.0f, 1.0f, 0.0f);
    fan.ForceMagnitude = 20.0f;
    EXPECT_GT(fan.ComputeAcceleration(Vector3(0.0f, 0.0f, 0.0f), Vector3{}, 2.0f).y, 9.0f);
    EXPECT_FLOAT_EQ(fan.ComputeAcceleration(Vector3(10.0f, 0.0f, 0.0f), Vector3{}, 2.0f).y, 0.0f);

    SurfaceEffectorVolume belt{};
    belt.TangentDirection = Vector3(1.0f, 0.0f, 0.0f);
    belt.TargetSpeed = 5.0f;
    belt.Acceleration = 10.0f;
    EXPECT_NEAR(belt.ComputeConveyorVelocityDelta(Vector3(0.0f, 0.0f, 0.0f), 0.25f).x, 2.5f, 0.01f);

    PhysicsMaterialMap map;
    map.SetSubmeshMaterial(2, SurfaceMaterialEntry{0.1f, 0.8f, "Ice"});
    EXPECT_EQ(map.ResolveSubmesh(2).Tag, "Ice");
    EXPECT_EQ(map.ResolveSubmesh(9, SurfaceMaterialEntry{0.5f, 0.0f, "Default"}).Tag, "Default");
}
