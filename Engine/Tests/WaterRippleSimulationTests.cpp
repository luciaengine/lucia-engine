#include "Ocean/WaterRippleSimulation.h"
#include "Ocean/WaterRippleFeature.h"
#include "Ocean/Systems/RegisterOceanSystems.h"
#include "Ocean/Systems/WaterRippleSystem.h"
#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Ocean;

namespace
{
WaterRipplePoolDesc DefaultPool()
{
    WaterRipplePoolDesc desc{};
    desc.BoundsMinXZ = {-2.0f, -2.0f};
    desc.BoundsMaxXZ = {2.0f, 2.0f};
    desc.Width = 64u;
    desc.Height = 64u;
    desc.WaveSpeed = 1.6f;
    desc.Damping = 1.2f;
    desc.MaxAmplitude = 0.25f;
    return desc;
}
} // namespace

TEST(WaterRippleSimulationTests, SplashPropagatesSymmetricallyDampsAndBakesNormals)
{
    WaterRippleSimulation sim;
    ASSERT_TRUE(sim.Configure(DefaultPool()));
    EXPECT_TRUE(sim.IsQuiescent());
    EXPECT_EQ(sim.Step(1.0f / 60.0f), 0u);

    ASSERT_TRUE(sim.AddSplashWorld(0.0f, 0.0f, 0.35f, 0.12f));
    EXPECT_FALSE(sim.IsQuiescent());
    const float initialCenter = sim.SampleHeightWorld(0.0f, 0.0f);
    EXPECT_GT(initialCenter, 0.08f);

    // Step forward enough for the circular wavefront to travel outward to r ~= 0.8m.
    for (int i = 0; i < 30; ++i)
        EXPECT_GE(sim.Step(1.0f / 60.0f), 1u);

    const float hPosX = sim.SampleHeightWorld(0.8f, 0.0f);
    const float hNegX = sim.SampleHeightWorld(-0.8f, 0.0f);
    const float hPosZ = sim.SampleHeightWorld(0.0f, 0.8f);
    const float hNegZ = sim.SampleHeightWorld(0.0f, -0.8f);
    EXPECT_NEAR(hPosX, hNegX, 1e-4f);
    EXPECT_NEAR(hPosX, hPosZ, 1e-4f);
    EXPECT_NEAR(hPosX, hNegZ, 1e-4f);
    EXPECT_GT(std::abs(hPosX), 1e-3f);

    // Normal tilts away from a positive height gradient and stays unit length.
    const auto n = sim.SampleNormalWorld(0.8f, 0.0f, 4.0f);
    EXPECT_NEAR(std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z), 1.0f, 1e-4f);
    EXPECT_GT(n.y, 0.0f);

    std::vector<uint8_t> rgba;
    sim.BakeNormalHeightRGBA8(rgba, 4.0f);
    ASSERT_EQ(rgba.size(), 64u * 64u * 4u);

    // Stepping for several seconds damps energy monotonically back toward rest.
    const float midPeak = sim.PeakAmplitude();
    for (int i = 0; i < 360; ++i)
        sim.Step(1.0f / 60.0f);
    EXPECT_LT(sim.PeakAmplitude(), midPeak * 0.1f);
}

TEST(WaterRippleSimulationTests, DryMaskRejectsImpulsesAndBlocksWaveLeakage)
{
    WaterRippleSimulation sim;
    ASSERT_TRUE(sim.Configure(DefaultPool()));

    // Dry barrier column at x == 32 separating left half (x < 32) from right half (x > 32).
    for (uint32_t z = 0; z < sim.Height(); ++z)
        sim.SetWetCell(32u, z, false);

    EXPECT_FALSE(sim.IsWetCell(32u, 32u));
    // Impulse centered inside a small dry island is rejected when radius stays dry.
    WaterRippleSimulation dryPool;
    ASSERT_TRUE(dryPool.Configure(DefaultPool()));
    std::vector<uint8_t> allDry(64u * 64u, 0u);
    ASSERT_TRUE(dryPool.SetWetMask(allDry));
    EXPECT_FALSE(dryPool.AddSplashWorld(0.0f, 0.0f, 0.4f, 0.1f));

    // Splash on the left side propagates within the left side and never leaks across the dry wall.
    ASSERT_TRUE(sim.AddSplashWorld(-0.75f, 0.0f, 0.3f, 0.12f));
    for (int i = 0; i < 45; ++i)
        sim.Step(1.0f / 60.0f);

    EXPECT_GT(std::abs(sim.SampleHeightWorld(-0.25f, 0.0f)), 1e-4f);
    EXPECT_FLOAT_EQ(sim.SampleHeightWorld(0.5f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(sim.SampleHeightWorld(1.2f, 0.0f), 0.0f);
}

TEST(WaterRippleSimulationTests, LargeDeltaTimeRemainsCflStableAndFootstepTrailPerturbsPath)
{
    WaterRippleSimulation sim;
    ASSERT_TRUE(sim.Configure(DefaultPool()));

    ASSERT_TRUE(sim.AddFootstepTrail(-1.0f, 0.0f, 1.0f, 0.0f, 0.25f, 0.15f));
    EXPECT_GT(sim.SampleHeightWorld(0.0f, 0.0f), 1e-3f);
    EXPECT_GT(sim.SampleHeightWorld(0.9f, 0.0f), 1e-3f);

    // Extreme frame-time spikes (0.5s, 2.0s) must substep cleanly without NaN or blow-up.
    for (int i = 0; i < 20; ++i)
    {
        EXPECT_GE(sim.Step(0.5f), 1u);
        EXPECT_TRUE(std::isfinite(sim.PeakAmplitude()));
        EXPECT_LE(sim.PeakAmplitude(), sim.Desc().MaxAmplitude);
    }

    WaterRipplePoolDesc invalid = DefaultPool();
    invalid.WaveSpeed = std::numeric_limits<float>::quiet_NaN();
    WaterRippleSimulation bad;
    EXPECT_FALSE(bad.Configure(invalid));
}

TEST(WaterRippleSystemTests, SplasherTrailPerturbsPoolWithinHeightBandAndSkipsQuiescentRevisions)
{
    ECS::World world;
    Engine::Renderer::RenderServices services;
    WaterRippleSystem system(&services);

    const ECS::EntityHandle poolEntity = world.CreateEntity();
    Components::WaterRipplePool pool{};
    pool.HalfExtents = {3.0f, 3.0f};
    pool.Resolution = 64u;
    pool.InteractionHeightBand = 0.75f;
    Components::WorldTransform poolXf{};
    poolXf.Position = {0.0, 2.0, 0.0};
    world.AddComponentImmediate(poolEntity, pool);
    world.AddComponentImmediate(poolEntity, poolXf);

    const ECS::EntityHandle splasher = world.CreateEntity();
    Components::WaterRippleSplasher sp{};
    sp.SplashRadius = 0.35f;
    sp.SplashStrength = 0.12f;
    sp.MinMoveDistance = 0.05f;
    Components::WorldTransform spXf{};
    spXf.Position = {-1.0, 2.1, 0.0};
    world.AddComponentImmediate(splasher, sp);
    world.AddComponentImmediate(splasher, spXf);

    // First frame configures the pool and seeds splasher previous position (quiescent).
    system.Update(world, 1.0f / 60.0f);
    auto* feature = services.GetFeature<WaterRippleFeature>();
    ASSERT_NE(feature, nullptr);
    ASSERT_TRUE(feature->HasPool(world.GetWorldId(), poolEntity.Bits()));
    const uint64_t revInitial = feature->GetRevision(world.GetWorldId(), poolEntity.Bits());
    EXPECT_GT(revInitial, 0u);

    // Another frame with no motion keeps the pool quiescent without advancing revision.
    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), poolEntity.Bits()), revInitial);

    // Moving outside the interaction height band does not perturb the water surface.
    spXf.Position = {0.5, 5.0, 0.0};
    *world.GetComponentForWrite<Components::WorldTransform>(splasher) = spXf;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), poolEntity.Bits()), revInitial);

    // Moving back inside the height band injects a wake trail and advances revision.
    spXf.Position = {-0.5, 2.05, 0.0};
    *world.GetComponentForWrite<Components::WorldTransform>(splasher) = spXf;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_GT(feature->GetRevision(world.GetWorldId(), poolEntity.Bits()), revInitial);
    EXPECT_GT(std::abs(feature->SampleHeightWorld(world.GetWorldId(), poolEntity.Bits(), -0.5f, 0.0f)), 1e-3f);
}

TEST(WaterRippleSystemTests, RegisteredInOceanSchedule)
{
    ECS::SystemScheduleBuilder builder;
    AddOceanSystemsToSchedule(builder, nullptr);
    ECS::SystemManager manager;
    builder.BuildAndRegisterWithWaves(manager, ECS::ScheduleCompleteness::Partial);
    ASSERT_TRUE(manager.GetExecutionPlan().IsValid());

    bool found = false;
    const auto& plan = manager.GetExecutionPlan();
    for (const auto& wave : plan.Waves)
    {
        for (size_t idx : wave.SystemIndices)
        {
            const char* name = manager.GetSequentialSystemName(idx);
            if (name && std::string_view(name) == "WaterRipple")
                found = true;
        }
    }
    EXPECT_TRUE(found);
}

TEST(WaterRippleSystemTests, AutoSplashPhysicsBodiesAndCharactersInjectRipplesWithoutSplasherTag)
{
    Engine::Renderer::RenderServices services;
    ECS::World world;
    WaterRippleSystem system(&services);

    const ECS::EntityHandle poolEntity = world.CreateEntity();
    Components::WaterRipplePool pool{};
    pool.HalfExtents = {4.0f, 4.0f};
    pool.Resolution = 64u;
    pool.AutoSplashPhysicsBodies = true;
    pool.AutoSplashRadius = 0.45f;
    pool.AutoSplashStrength = 0.14f;
    pool.AutoSplashMinMove = 0.05f;
    Components::WorldTransform poolXf{};
    poolXf.Position = {0.0, 1.0, 0.0};
    world.AddComponentImmediate(poolEntity, pool);
    world.AddComponentImmediate(poolEntity, poolXf);

    // Static PhysicsBody must NEVER splash even if moved.
    const ECS::EntityHandle staticRock = world.CreateEntity();
    Components::PhysicsBody staticBody{};
    staticBody.motionType = Physics::MotionType::Static;
    Components::WorldTransform rockXf{};
    rockXf.Position = {-2.0, 1.0, 0.0};
    world.AddComponentImmediate(staticRock, staticBody);
    world.AddComponentImmediate(staticRock, rockXf);

    // Dynamic PhysicsBody plunging across WaterY = 1.0 injects a splash without WaterRippleSplasher.
    const ECS::EntityHandle crate = world.CreateEntity();
    Components::PhysicsBody dynBody{};
    dynBody.motionType = Physics::MotionType::Dynamic;
    Components::WorldTransform crateXf{};
    crateXf.Position = {0.0, 1.6, 0.0};
    world.AddComponentImmediate(crate, dynBody);
    world.AddComponentImmediate(crate, crateXf);

    // CharacterController wading horizontally injects a trail wake without WaterRippleSplasher.
    const ECS::EntityHandle hero = world.CreateEntity();
    Components::CharacterController cc{};
    Components::WorldTransform heroXf{};
    heroXf.Position = {1.5, 1.05, 0.0};
    world.AddComponentImmediate(hero, cc);
    world.AddComponentImmediate(hero, heroXf);

    // Frame 1 seeds positions.
    system.Update(world, 1.0f / 60.0f);
    auto* feature = services.GetFeature<WaterRippleFeature>();
    ASSERT_NE(feature, nullptr);
    const uint64_t revSeed = feature->GetRevision(world.GetWorldId(), poolEntity.Bits());

    // Moving only the static body leaves the pool quiescent.
    rockXf.Position = {-1.2, 1.0, 0.0};
    *world.GetComponentForWrite<Components::WorldTransform>(staticRock) = rockXf;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), poolEntity.Bits()), revSeed);

    // Dynamic body plunges vertically through WaterY = 1.0 -> splash!
    crateXf.Position = {0.0, 0.7, 0.0};
    *world.GetComponentForWrite<Components::WorldTransform>(crate) = crateXf;
    system.Update(world, 1.0f / 60.0f);
    const uint64_t revAfterPlunge = feature->GetRevision(world.GetWorldId(), poolEntity.Bits());
    EXPECT_GT(revAfterPlunge, revSeed);
    EXPECT_GT(std::abs(feature->SampleHeightWorld(world.GetWorldId(), poolEntity.Bits(), 0.0f, 0.0f)), 1e-3f);

    // CharacterController wades horizontally -> trail wake at (2.0, 0.0).
    heroXf.Position = {2.0, 1.05, 0.0};
    *world.GetComponentForWrite<Components::WorldTransform>(hero) = heroXf;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_GT(std::abs(feature->SampleHeightWorld(world.GetWorldId(), poolEntity.Bits(), 2.0f, 0.0f)), 1e-3f);
}
