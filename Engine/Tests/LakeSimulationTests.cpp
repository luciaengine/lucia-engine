#include "Components/Rendering/Lake.h"
#include "Components/Rendering/Ocean.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "Ocean/LakeRenderFeature.h"
#include "Ocean/LakeSimulationMath.h"
#include "Ocean/Systems/OceanBuoyancySystem.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "PhysicsECS/Systems/PhysicsStepSystem.h"
#include "PhysicsECS/Systems/PhysicsWritebackSystem.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Ocean;

TEST(LakeSimulationTests, SurfaceAtlasIsTileableAndHasVariedSlopesAndFoamCells)
{
    constexpr uint32_t kSize = 256u;
    const std::vector<uint8_t> atlas = GenerateLakeSurfaceAtlas(kSize);
    ASSERT_EQ(atlas.size(), static_cast<size_t>(kSize) * kSize * 4u);

    uint8_t minR = 255, maxR = 0;
    uint8_t minA = 255, maxA = 0;
    double sumR = 0.0;
    double sumG = 0.0;
    for (size_t i = 0; i < static_cast<size_t>(kSize) * kSize; ++i)
    {
        const uint8_t r = atlas[4u * i + 0u];
        const uint8_t g = atlas[4u * i + 1u];
        const uint8_t a = atlas[4u * i + 3u];
        minR = std::min(minR, r);
        maxR = std::max(maxR, r);
        minA = std::min(minA, a);
        maxA = std::max(maxA, a);
        sumR += static_cast<double>(r);
        sumG += static_cast<double>(g);
    }

    // Slope channels should oscillate around neutral ~127.5 with non-trivial variance.
    EXPECT_GT(maxR - minR, 40);
    EXPECT_GT(maxA - minA, 120);
    const double meanR = sumR / static_cast<double>(kSize * kSize);
    const double meanG = sumG / static_cast<double>(kSize * kSize);
    EXPECT_NEAR(meanR, 127.5, 4.0);
    EXPECT_NEAR(meanG, 127.5, 4.0);

    // Opposite borders should match smoothly because heights wrap periodically.
    int maxEdgeJump = 0;
    for (uint32_t y = 0; y < kSize; ++y)
    {
        const uint8_t hLeft = atlas[(static_cast<size_t>(y) * kSize + 0u) * 4u + 2u];
        const uint8_t hRight = atlas[(static_cast<size_t>(y) * kSize + (kSize - 1u)) * 4u + 2u];
        maxEdgeJump = std::max(maxEdgeJump, std::abs(static_cast<int>(hLeft) - static_cast<int>(hRight)));
    }
    EXPECT_LT(maxEdgeJump, 40);
}

TEST(LakeSimulationTests, ClearWaterSpectralAbsorptionAttenuatesRedFastestAndScalesWithClarity)
{
    const Mathematics::Vector3 lakeAbsorption{0.298f, 0.058f, 0.044f};
    const Mathematics::Vector3 tShallow = EvaluateLakeTransmission(0.5f, 0.6f, 0.4f, 1.0f, lakeAbsorption);
    const Mathematics::Vector3 tDeep = EvaluateLakeTransmission(4.0f, 4.8f, 3.2f, 1.0f, lakeAbsorption);

    EXPECT_GT(tShallow.z, tShallow.y);
    EXPECT_GT(tShallow.y, tShallow.x);
    EXPECT_GT(tDeep.z, tDeep.x);
    EXPECT_LT(tDeep.x, tShallow.x);
    EXPECT_LT(tDeep.z, tShallow.z);

    const Mathematics::Vector3 tHighClarity = EvaluateLakeTransmission(4.0f, 4.8f, 3.2f, 2.5f, lakeAbsorption);
    EXPECT_GT(tHighClarity.x, tDeep.x);
    EXPECT_GT(tHighClarity.y, tDeep.y);
    EXPECT_GT(tHighClarity.z, tDeep.z);
}

TEST(LakeSimulationTests, DielectricFresnelMatchesWaterIorAndPolarizingFilterAttenuatesBrewsterGlare)
{
    const float fNormal = EvaluateLakeFresnel(1.0f, false, 2.0f);
    const float fGrazing = EvaluateLakeFresnel(0.05f, false, 2.0f);
    // Air-water IOR 1.333 gives F0 ~= 0.0204 at normal incidence.
    EXPECT_NEAR(fNormal, 0.0204f, 0.002f);
    EXPECT_GT(fGrazing, 0.6f);

    // At Brewster's angle (~53.1 deg -> cos(theta) ~= 0.60), s-polarized light with low s2
    // sees substantially suppressed reflection relative to unpolarized light.
    const float fUnpolBrewster = EvaluateLakeFresnel(0.60f, false, 2.0f, 0.05f);
    const float fPolBrewster = EvaluateLakeFresnel(0.60f, true, 2.0f, 0.05f);
    EXPECT_LT(fPolBrewster, fUnpolBrewster);

    // Shallow zero-path shore fade reduces Fresnel continuously toward 43% of deep value.
    const float fShoreZero = EvaluateLakeFresnel(0.60f, false, 0.0f);
    EXPECT_NEAR(fShoreZero, fUnpolBrewster * 0.43f, 1e-4f);
}

TEST(LakeSimulationTests, WhirlpoolDrawdownPeaksAtCoreAndDecaysMonotonically)
{
    EXPECT_FLOAT_EQ(EvaluateLakeWhirlpoolDrop(0.0f, 2.5f, 1.8f, 0.0f), 0.0f);

    const float d0 = EvaluateLakeWhirlpoolDrop(0.0f, 2.5f, 1.8f, 1.0f);
    const float dMid = EvaluateLakeWhirlpoolDrop(2.5f, 2.5f, 1.8f, 1.0f);
    const float dFar = EvaluateLakeWhirlpoolDrop(12.0f, 2.5f, 1.8f, 1.0f);
    const float dOut = EvaluateLakeWhirlpoolDrop(55.0f, 2.5f, 1.8f, 1.0f);

    EXPECT_NEAR(d0, -1.8f, 1e-3f);
    EXPECT_LT(d0, dMid);
    EXPECT_LT(dMid, dFar);
    EXPECT_FLOAT_EQ(dOut, 0.0f);
}

TEST(LakeSimulationTests, LakeSwellModesDampAtShorelineAndPreserveDefaults)
{
    const float hOpen = EvaluateLakeSwellHeight(2.0f, -3.0f, 1.25f, 0.43f, 1.0f, 1.0f, 1.0f);
    const float hMid = EvaluateLakeSwellHeight(2.0f, -3.0f, 1.25f, 0.43f, 1.0f, 1.0f, 0.5f);
    const float hShore = EvaluateLakeSwellHeight(2.0f, -3.0f, 1.25f, 0.43f, 1.0f, 1.0f, 0.0f);

    EXPECT_NEAR(hMid, hOpen * 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(hShore, 0.0f);

    const Components::LakeSurface defaults{};
    EXPECT_EQ(defaults.Shape, Components::LakeShape::Ellipse);
    EXPECT_GT(defaults.HalfExtents.x, 1.0f);
    EXPECT_GT(defaults.Clarity, 0.1f);
    EXPECT_FALSE(defaults.UseSceneWind);
    EXPECT_TRUE(defaults.UnderwaterTint);
    EXPECT_GT(defaults.WetShoreHeight, 0.0f);
}

TEST(LakeSimulationTests, EvaluatePolygonSignedDistanceHandlesConcaveBasinsAndEdges)
{
    // L-shaped cove covering [-10, +10]^2 minus the (+x, +z) quadrant [0, +10]^2.
    const std::vector<Mathematics::Vector2> lShape{
        {-10.0f, -10.0f}, {10.0f, -10.0f}, {10.0f, 0.0f},
        {0.0f, 0.0f},     {0.0f, 10.0f},   {-10.0f, 10.0f},
    };
    EXPECT_LT(EvaluatePolygonSignedDistance2D(-5.0f, -5.0f, lShape), -4.0f);
    EXPECT_LT(EvaluatePolygonSignedDistance2D(-5.0f, 5.0f, lShape), -4.0f);
    EXPECT_GT(EvaluatePolygonSignedDistance2D(5.0f, 5.0f, lShape), 4.0f);
    EXPECT_NEAR(EvaluatePolygonSignedDistance2D(5.0f, 0.0f, lShape), 0.0f, 1e-4f);
}

TEST(LakeSimulationTests, WhirlpoolVelocitySwirlsTangentiallyAndFadesWithDistance)
{
    const auto nearV = EvaluateLakeWhirlpoolVelocityXZ(2.0f, 0.0f, 2.5f, 1.2f);
    EXPECT_LT(nearV.x, 0.0f); // Inward radial pull toward center (-X)
    EXPECT_GT(nearV.y, 0.2f); // Tangential swirl along +Z

    const auto farV = EvaluateLakeWhirlpoolVelocityXZ(80.0f, 0.0f, 2.5f, 1.2f);
    EXPECT_FLOAT_EQ(farV.x, 0.0f);
    EXPECT_FLOAT_EQ(farV.y, 0.0f);
}

TEST(LakeSimulationTests, LakeFeatureSampleSurfaceHandlesSplineFootprintAndWhirlpool)
{
    Engine::Renderer::RenderServices services;
    auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();
    constexpr uint64_t kWorldId = 4242u;

    LakeSnapshot snap{};
    snap.EntityBits = 77u;
    snap.Center = {10.0f, 4.0f, 20.0f};
    snap.Surface.Shape = Components::LakeShape::Spline;
    snap.Surface.WindSpeed = 0.0f;
    snap.Surface.WhirlpoolEnabled = true;
    snap.Surface.WhirlpoolOffsetXZ = {-3.0f, -3.0f};
    snap.Surface.WhirlpoolRadius = 3.0f;
    snap.Surface.WhirlpoolDepth = 2.0f;
    snap.Surface.WhirlpoolStrength = 1.0f;
    snap.ScaledHalfExtents = {12.0f, 12.0f};
    snap.SplinePolygonLocalXZ = {
        {-10.0f, -10.0f}, {10.0f, -10.0f}, {10.0f, 0.0f},
        {0.0f, 0.0f},     {0.0f, 10.0f},   {-10.0f, 10.0f},
    };
    const LakeSnapshot lakes[] = {snap};
    lakeFeature.SyncLakes(services, kWorldId, lakes, LakeLightingState{});

    LakeSurfaceSample insideCenter{};
    ASSERT_TRUE(lakeFeature.SampleSurface(kWorldId, Mathematics::WorldPosition(7.0, 4.0, 17.0), insideCenter));
    EXPECT_LT(insideCenter.Height, 4.0f); // At whirlpool core -> depressed below calm level 4.0

    LakeSurfaceSample insideArm{};
    ASSERT_TRUE(lakeFeature.SampleSurface(kWorldId, Mathematics::WorldPosition(5.0, 4.0, 25.0), insideArm));
    EXPECT_GT(std::hypot(insideArm.VelocityWS.x, insideArm.VelocityWS.z), 0.05f);

    LakeSurfaceSample outsideConcaveBay{};
    EXPECT_FALSE(lakeFeature.SampleSurface(kWorldId, Mathematics::WorldPosition(15.0, 4.0, 25.0), outsideConcaveBay));
}

TEST(LakeSimulationTests, StandaloneLakeBuoyancyFloatsPhysicsBodyWithoutOcean)
{
    Physics::PhysicsWorldSettings settings{};
    settings.numThreads = 1;
    settings.maxBodies = 32;
    settings.maxBodyPairs = 32;
    settings.maxContactConstraints = 32;
    if (PhysicsECS::PhysicsWorldService::IsInitialized())
        PhysicsECS::PhysicsWorldService::Shutdown();
    PhysicsECS::PhysicsWorldService::Initialize(settings, nullptr);

    {
        Physics::PhysicsWorld& physics = PhysicsECS::PhysicsWorldService::Get();
        Engine::Renderer::RenderServices services;
        auto& lakeFeature = services.EnsureFeature<LakeRenderFeature>();

        ECS::World world;
        LakeSnapshot snap{};
        snap.EntityBits = 55u;
        snap.Center = {0.0f, 5.0f, 0.0f};
        snap.ScaledHalfExtents = {25.0f, 25.0f};
        snap.Surface.Shape = Components::LakeShape::Ellipse;
        snap.Surface.WindSpeed = 0.0f;
        const LakeSnapshot lakes[] = {snap};
        lakeFeature.SyncLakes(services, world.GetWorldId(), lakes, LakeLightingState{});

        const Mathematics::WorldPosition start{0.0, 4.2, 0.0};
        Physics::BoxShapeDef box{};
        box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
        Physics::BodySettings bs{};
        bs.shape = physics.CreateShape(box);
        bs.motionType = Physics::MotionType::Dynamic;
        bs.mass = 1.0f;
        bs.position = start;
        Components::PhysicsBody body{};
        body.body = physics.CreateBody(bs);
        body.initialized = true;

        const ECS::EntityHandle entity = world.CreateEntity();
        world.AddComponentImmediate<Components::Transform>(
            entity, Components::Transform::FromTRS(start, Mathematics::Quaternion::Identity(), {1.0f, 1.0f, 1.0f}));
        Components::WorldTransform wt{};
        wt.Position = start;
        world.AddComponentImmediate<Components::WorldTransform>(entity, wt);
        world.AddComponentImmediate<Components::PhysicsBody>(entity, body);
        world.AddComponentImmediate<Components::OceanBuoyancy>(entity, Components::OceanBuoyancy{});

        OceanBuoyancySystem buoyancy(&services);
        PhysicsECS::PhysicsStepSystem step;
        PhysicsECS::PhysicsWritebackSystem writeback;
        const float32 dt = PhysicsECS::PhysicsWorldService::GetSettings().fixedTimeStep;
        for (int i = 0; i < 400; ++i)
        {
            buoyancy.Update(world, dt);
            step.Update(world, dt);
            writeback.Update(world, dt);
        }

        const Physics::Transform finalPose = physics.GetBodyTransform(body.body);
        EXPECT_GT(finalPose.position.Y, 4.8);
        EXPECT_LT(finalPose.position.Y, 5.6);
    }

    PhysicsECS::PhysicsWorldService::Shutdown();
}
