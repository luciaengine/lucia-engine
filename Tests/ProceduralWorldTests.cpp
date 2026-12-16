#include "AI/FlockingSystem.h"
#include "LevelDesign/ConveyorGeometry.h"
#include "LevelDesign/LevelRoofs.h"
#include "LevelDesign/RockGeometry.h"
#include "Ocean/VesselWash.h"
#include "Wind/DownwashField.h"

#include <cmath>
#include <gtest/gtest.h>
#include <vector>

using namespace GameEngine;

namespace
{

TEST(ProceduralWorldTests, FlockingSimulationMaintainsSpeedBoundsAndPerchLifecycle)
{
    AI::FlockSettings settings;
    settings.MinSpeed = 2.5f;
    settings.MaxSpeed = 6.0f;
    settings.SeparationRadius = 2.0f;
    settings.NeighborRadius = 5.0f;
    settings.PerchSeekRadius = 4.0f;
    settings.PerchArriveDistance = 0.45f;
    settings.PerchDurationSeconds = 0.5f;
    settings.PerchCooldownSeconds = 2.0f;

    AI::FlockSimulation flock(settings);
    const uint32 perchIdx = flock.Perches().AddPerch({0.0f, 5.0f, 0.0f});
    EXPECT_EQ(flock.Perches().FreePerchCount(), 1u);

    const uint64 bird1 = flock.AddAgent({0.0f, 5.0f, -2.5f}, {0.0f, 0.0f, 4.0f}, true);
    const uint64 bird2 = flock.AddAgent({0.2f, 5.1f, -2.4f}, {0.0f, 0.0f, 4.0f}, false);
    const uint64 bird3 = flock.AddAgent({1.5f, 5.2f, -2.0f}, {0.5f, 0.0f, 3.5f}, false);
    ASSERT_NE(bird1, bird2);
    ASSERT_NE(bird2, bird3);

    bool observedPerched = false;
    bool observedTakeoff = false;
    for (int step = 0; step < 120; ++step)
    {
        flock.Step(1.0f / 30.0f, {0.5f, 0.0f, 0.0f});
        const auto& agents = flock.GetAgents();
        ASSERT_EQ(agents.size(), 3u);

        if (agents[0].State == AI::BoidState::Perched)
        {
            observedPerched = true;
            EXPECT_EQ(flock.Perches().GetPerches()[perchIdx].OccupantId, bird1);
        }
        else if (observedPerched && agents[0].State == AI::BoidState::Flying)
        {
            observedTakeoff = true;
            EXPECT_EQ(flock.Perches().FreePerchCount(), 1u);
        }

        for (const AI::BoidAgent& a : agents)
        {
            EXPECT_TRUE(std::isfinite(a.Position.x));
            EXPECT_TRUE(std::isfinite(a.Position.y));
            EXPECT_TRUE(std::isfinite(a.Position.z));
            if (a.State != AI::BoidState::Perched)
            {
                const float32 spd = a.Velocity.Length();
                EXPECT_GE(spd, settings.MinSpeed - 0.05f);
                EXPECT_LE(spd, settings.MaxSpeed + 0.05f);
            }
        }
    }

    EXPECT_TRUE(observedPerched);
    EXPECT_TRUE(observedTakeoff);
}

TEST(ProceduralWorldTests, PolygonHipRoofBuildsConvexAndConcaveLShapedFootprints)
{
    LevelDesign::PolygonRoofDesc desc;
    desc.Height = 2.8f;
    desc.Overhang = 0.25f;
    desc.RingSteps = 4u;

    const std::vector<Mathematics::Vector2> rectFootprint = {
        {-3.0f, -4.0f}, {3.0f, -4.0f}, {3.0f, 4.0f}, {-3.0f, 4.0f},
    };
    const LevelDesign::PolyMesh rectRoof = LevelDesign::BuildPolygonHipRoof(rectFootprint, desc);
    ASSERT_FALSE(rectRoof.Empty());
    const LevelDesign::BuiltLevelMesh builtRect = LevelDesign::BuildLevelMesh(rectRoof);
    EXPECT_GT(builtRect.TriangleCount(), 16u);
    EXPECT_NEAR(builtRect.Bounds.min.y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(builtRect.Bounds.max.y, 2.8f, 0.25f);

    // Concave L-shaped building footprint
    const std::vector<Mathematics::Vector2> lFootprint = {
        {0.0f, 0.0f}, {8.0f, 0.0f}, {8.0f, 4.0f}, {4.0f, 4.0f}, {4.0f, 9.0f}, {0.0f, 9.0f},
    };
    const LevelDesign::PolyMesh lRoof = LevelDesign::BuildPolygonHipRoof(lFootprint, desc);
    ASSERT_FALSE(lRoof.Empty());
    const LevelDesign::BuiltLevelMesh builtL = LevelDesign::BuildLevelMesh(lRoof);
    EXPECT_GT(builtL.TriangleCount(), 20u);
    EXPECT_NEAR(builtL.Bounds.min.y, 0.0f, 1.0e-3f);
    EXPECT_GT(builtL.Bounds.max.y, 2.0f);

    // Top slope faces have positive Y normal; underside soffit faces have negative Y normal.
    uint32 upwardFaces = 0;
    uint32 downwardFaces = 0;
    for (uint32 fi = 0; fi < static_cast<uint32>(lRoof.Faces.size()); ++fi)
    {
        const Mathematics::Vector3 fn = lRoof.ComputeFaceNormal(fi);
        if (fn.y > 0.05f) ++upwardFaces;
        if (fn.y < -0.5f) ++downwardFaces;
    }
    EXPECT_GT(upwardFaces, 8u);
    EXPECT_GT(downwardFaces, 0u);
}

TEST(ProceduralWorldTests, ProceduralRockAndCliffShellAreDeterministicAndValid)
{
    LevelDesign::RockDesc rockDesc;
    rockDesc.Seed = 9001u;
    rockDesc.Radius = 2.0f;
    rockDesc.Subdivisions = 2u;

    const LevelDesign::PolyMesh r1 = LevelDesign::BuildProceduralRock(rockDesc);
    const LevelDesign::PolyMesh r2 = LevelDesign::BuildProceduralRock(rockDesc);
    ASSERT_FALSE(r1.Empty());
    ASSERT_EQ(r1.Positions.size(), r2.Positions.size());
    ASSERT_EQ(r1.Faces.size(), r2.Faces.size());
    for (size_t i = 0; i < r1.Positions.size(); ++i)
    {
        EXPECT_NEAR(r1.Positions[i].x, r2.Positions[i].x, 1.0e-5f);
        EXPECT_NEAR(r1.Positions[i].y, r2.Positions[i].y, 1.0e-5f);
        EXPECT_NEAR(r1.Positions[i].z, r2.Positions[i].z, 1.0e-5f);
    }

    const LevelDesign::BuiltLevelMesh builtRock = LevelDesign::BuildLevelMesh(r1);
    EXPECT_GT(builtRock.TriangleCount(), 100u);

    LevelDesign::CliffDesc cliffDesc;
    cliffDesc.SpinePoints = {{0.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 2.0f}, {22.0f, 0.0f, -1.0f}};
    cliffDesc.Height = 9.0f;
    cliffDesc.WidthSegments = 12u;
    cliffDesc.HeightSegments = 6u;

    const LevelDesign::PolyMesh cliff = LevelDesign::BuildCliffShell(cliffDesc);
    ASSERT_FALSE(cliff.Empty());
    const LevelDesign::BuiltLevelMesh builtCliff = LevelDesign::BuildLevelMesh(cliff);
    EXPECT_GT(builtCliff.TriangleCount(), 40u);
    EXPECT_NEAR(builtCliff.Bounds.min.y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(builtCliff.Bounds.max.y, 9.0f, 1.0e-2f);
}

TEST(ProceduralWorldTests, ConveyorBuildsMeshAndEvaluatesBeltVelocity)
{
    LevelDesign::ConveyorDesc conv;
    conv.PathPoints = {{0.0f, 1.0f, 0.0f}, {10.0f, 1.0f, 0.0f}, {10.0f, 1.0f, 8.0f}};
    conv.BeltWidth = 1.6f;
    conv.BeltSpeedMps = 3.5f;

    const LevelDesign::PolyMesh mesh = LevelDesign::BuildConveyorMesh(conv);
    ASSERT_FALSE(mesh.Empty());
    const LevelDesign::BuiltLevelMesh built = LevelDesign::BuildLevelMesh(mesh);
    EXPECT_GT(built.TriangleCount(), 24u);

    // Point sitting right on first segment (+X direction)
    const Mathematics::Vector3 vSeg1 = LevelDesign::EvaluateConveyorSurfaceVelocity(conv, {5.0f, 1.05f, 0.2f});
    EXPECT_NEAR(vSeg1.x, 3.5f, 1.0e-3f);
    EXPECT_NEAR(vSeg1.y, 0.0f, 1.0e-3f);
    EXPECT_NEAR(vSeg1.z, 0.0f, 1.0e-3f);

    // Point sitting on second segment (+Z direction)
    const Mathematics::Vector3 vSeg2 = LevelDesign::EvaluateConveyorSurfaceVelocity(conv, {10.1f, 1.02f, 4.0f});
    EXPECT_NEAR(vSeg2.x, 0.0f, 1.0e-3f);
    EXPECT_NEAR(vSeg2.z, 3.5f, 1.0e-3f);

    // Off-belt points return zero
    const Mathematics::Vector3 vOffSide = LevelDesign::EvaluateConveyorSurfaceVelocity(conv, {5.0f, 1.05f, 3.0f});
    EXPECT_NEAR(vOffSide.Length(), 0.0f, 1.0e-5f);
    const Mathematics::Vector3 vHighAbove = LevelDesign::EvaluateConveyorSurfaceVelocity(conv, {5.0f, 3.0f, 0.0f});
    EXPECT_NEAR(vHighAbove.Length(), 0.0f, 1.0e-5f);
}

TEST(ProceduralWorldTests, RotorDownwashProducesAxialJetAndGroundOutwash)
{
    Wind::RotorDownwashSource rotor;
    rotor.HubPosition = {0.0f, 6.0f, 0.0f};
    rotor.ThrustAxis = {0.0f, -1.0f, 0.0f};
    rotor.RotorRadiusMeters = 3.0f;
    rotor.InducedVelocityMps = 20.0f;
    rotor.GroundY = 0.0f;
    rotor.MaxRangeMeters = 20.0f;

    // Mid-air directly below rotor -> strong downward axial velocity.
    const Mathematics::Vector3 midAir = Wind::EvaluateRotorDownwashVelocity(rotor, {0.0f, 3.5f, 0.0f});
    EXPECT_LT(midAir.y, -15.0f);
    EXPECT_NEAR(midAir.x, 0.0f, 1.0e-3f);
    EXPECT_NEAR(midAir.z, 0.0f, 1.0e-3f);

    // Near ground radially offset -> strong radial outward ground-effect wall jet.
    const Mathematics::Vector3 nearGround = Wind::EvaluateRotorDownwashVelocity(rotor, {2.5f, 0.25f, 0.0f});
    EXPECT_GT(nearGround.x, 5.0f);

    // Far above rotor -> zero.
    const Mathematics::Vector3 farAbove = Wind::EvaluateRotorDownwashVelocity(rotor, {0.0f, 12.0f, 0.0f});
    EXPECT_NEAR(farAbove.Length(), 0.0f, 1.0e-5f);
}

TEST(ProceduralWorldTests, VesselWashFollowsKelvinWedgeAndSternFoam)
{
    Ocean::VesselWashSource boat;
    boat.PositionXZ = {0.0f, 0.0f};
    boat.HeadingXZ = {0.0f, 1.0f}; // Moving +Z
    boat.SpeedMps = 10.0f;
    boat.BeamMeters = 4.0f;
    boat.LengthMeters = 10.0f;
    boat.WakeDecayDistanceMeters = 60.0f;

    // Directly ahead of bow -> zero wash.
    const Ocean::VesselWashSample ahead = Ocean::EvaluateVesselWash(boat, {0.0f, 12.0f}, 0.0f);
    EXPECT_NEAR(ahead.HeightOffsetMeters, 0.0f, 1.0e-5f);
    EXPECT_NEAR(ahead.FoamIntensity, 0.0f, 1.0e-5f);

    // Far outside Kelvin 19.47 deg wedge -> zero wash.
    // At 15m behind bow, half wedge width ~= 2 + 15*0.3535 = 7.3m. At x=20m it is far outside.
    const Ocean::VesselWashSample outside = Ocean::EvaluateVesselWash(boat, {20.0f, -10.0f}, 0.0f);
    EXPECT_NEAR(outside.HeightOffsetMeters, 0.0f, 1.0e-5f);
    EXPECT_NEAR(outside.FoamIntensity, 0.0f, 1.0e-5f);

    // Stern centerline wake -> strong turbulent foam and aft wash velocity.
    const Ocean::VesselWashSample stern = Ocean::EvaluateVesselWash(boat, {0.0f, -10.0f}, 0.0f);
    EXPECT_GT(stern.FoamIntensity, 0.3f);
    EXPECT_LT(stern.VelocityOffsetXZ.y, -0.5f);

    // Inside cusp edge -> wave height displacement is non-trivial across phase samples.
    const Ocean::VesselWashSample cusp0 = Ocean::EvaluateVesselWash(boat, {6.5f, -15.0f}, 0.0f);
    const Ocean::VesselWashSample cusp1 = Ocean::EvaluateVesselWash(boat, {6.5f, -16.5f}, 0.0f);
    EXPECT_GT(std::max(std::abs(cusp0.HeightOffsetMeters), std::abs(cusp1.HeightOffsetMeters)), 0.01f);
}

} // namespace
