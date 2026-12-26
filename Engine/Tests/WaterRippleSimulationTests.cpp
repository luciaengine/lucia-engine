#include "Ocean/WaterRippleSimulation.h"
#include "Ocean/WaterRippleFeature.h"
#include "Ocean/WaterRipplesScriptApi.h"
#include "Ocean/Systems/RegisterOceanSystems.h"
#include "Ocean/Systems/WaterRippleSystem.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "Components/Weather/WeatherManager.h"
#include "ECS/ECSTemplates.h"
#include "ECS/SystemScheduling.h"
#include "ECS/World.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RainWaterGrid.h"
#include "Engine/Rendering/RenderServices.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "TemporaryWorkspaceEngineFixture.h"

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

TEST(WaterRippleSystemTests, RainContactsRespectPoolControlsAndKeepTheHighestWater)
{
    using Engine::Renderer::RainWaterGrid;
    Engine::Renderer::RenderServices services;
    WaterRippleFeature feature;
    WaterRipplePoolSnapshot pool{};
    pool.EntityBits = 42;
    pool.Desc.BoundsMinXZ = {-2, -2};
    pool.Desc.BoundsMaxXZ = {2, 2};
    pool.WaterY = 3.0f;
    pool.Rain = {0, 0.24f, 0.07f};
    feature.SyncPools(services, 7, {&pool, 1}, {}, 0.0f);
    RainWaterGrid grid(0, 0);
    constexpr size_t center = grid.Side * grid.Radius + grid.Radius;
    EXPECT_NEAR(grid.Centers[center].x, 0.09f, 1e-6f);
    EXPECT_NEAR(grid.Centers[center].y, 0.09f, 1e-6f);
    feature.ApplyRainContacts(7, grid);
    EXPECT_FLOAT_EQ(grid.Hits[center].Height, 3.0f);
    EXPECT_FLOAT_EQ(grid.Hits[center].Probability, 0.0f);
    EXPECT_FLOAT_EQ(grid.Hits.front().ShoreDistance, 0.0f);
    pool.Rain.Rate = 120.0f;
    feature.SyncPools(services, 7, {&pool, 1}, {}, 0.0f);
    RainWaterGrid enabled(0, 0);
    enabled.Hits[center + 1].SetSurface(6.0f, 1.0f);
    feature.ApplyRainContacts(7, enabled);
    EXPECT_FLOAT_EQ(enabled.Hits[center].Probability, 1.0f);
    EXPECT_NEAR(enabled.Hits[center].Size, 1.5f, 1e-6f);
    EXPECT_FLOAT_EQ(enabled.Hits[center].Strength, 2.0f);
    EXPECT_FLOAT_EQ(enabled.Hits[center + 1].Height, 6.0f);
    EXPECT_FLOAT_EQ(enabled.Hits[center + 1].Strength, 1.0f);
}

TEST(WaterRippleSystemTests, VisibleStreaksDoNotAlsoSpawnRandomPoolImpacts)
{
    Engine::Renderer::RenderServices services;
    ECS::World world;
    WaterRippleSystem system(&services);
    Components::WeatherManager storm{};
    storm.Rain = 1.0f;
    world.Create(storm);
    Components::WaterRipplePool pool{};
    pool.RainDropRate = 60.0f;
    const auto pond = world.Create(pool, Components::WorldTransform{});
    Engine::Renderer::PostProcessSettings rain{};
    rain.RainSettingsActive = 1;
    rain.RainIntensity = 1.0f;
    const auto id = world.GetWorldId();
    services.SetWorldPostProcessSettings(id, rain);
    system.Update(world, 1.0f / 30.0f);
    auto* feature = services.GetFeature<WaterRippleFeature>();
    ASSERT_NE(feature, nullptr);
    const auto revision = feature->GetRevision(id, pond.GetHandle().Bits());
    for (int step = 0; step < 12; ++step)
        system.Update(world, 1.0f / 30.0f);
    EXPECT_EQ(feature->GetRevision(id, pond.GetHandle().Bits()), revision);
    EXPECT_TRUE(feature->InjectPoolSplash(id, pond.GetHandle().Bits(), 0, 0, 0.3f, 0.1f));
    EXPECT_GT(feature->GetRevision(id, pond.GetHandle().Bits()), revision);
}

TEST(WaterRippleSystemTests, WeatherRainInjectsRipplesAndRainShelterSuppressesCoveredPools)
{
    Engine::Renderer::RenderServices services;
    ECS::World world;
    WaterRippleSystem system(&services);

    const ECS::EntityHandle weatherEntity = world.CreateEntity();
    Components::WeatherManager weather{};
    weather.Condition = Components::WeatherCondition::Storm;
    weather.Rain = 1.0f;
    weather.Hail = 0.0f;
    world.AddComponentImmediate(weatherEntity, weather);

    auto spawnPool = [&](float x, float z, bool reactToRain) {
        const ECS::EntityHandle e = world.CreateEntity();
        Components::WaterRipplePool pool{};
        pool.HalfExtents = {2.0f, 2.0f};
        pool.Resolution = 64u;
        pool.ReactToRain = reactToRain;
        pool.RainDropRate = 40.0f;
        pool.RainSplashStrength = 0.08f;
        pool.RainSplashRadius = 0.16f;
        Components::WorldTransform xf{};
        xf.Position = {x, 1.0, z};
        world.AddComponentImmediate(e, pool);
        world.AddComponentImmediate(e, xf);
        return e;
    };

    const ECS::EntityHandle exposedPool = spawnPool(0.0f, 0.0f, true);
    const ECS::EntityHandle disabledPool = spawnPool(20.0f, 0.0f, false);
    const ECS::EntityHandle shelteredPool = spawnPool(-20.0f, 0.0f, true);

    // Place an overhead canopy above shelteredPool so RainShelter occludes all raindrops over [-22,-18] x [-2,2].
    const ECS::EntityHandle roofEntity = world.CreateEntity();
    const Components::Transform roofLocal = Components::Transform::FromTRS(
        Mathematics::WorldPosition(-20.0, 3.0, 0.0), Mathematics::Quaternion::Identity(), {8.0f, 0.4f, 8.0f});
    Components::WorldTransform roofXf{};
    roofXf.Position = roofLocal.Position;
    roofXf.Basis = roofLocal.Basis;
    world.AddComponentImmediate(roofEntity, roofXf);
    world.AddComponentImmediate(roofEntity,
        Engine::Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(
            nullptr, Engine::Renderer::PrimitiveGenerator::CubeGuid(),
            Engine::Renderer::PrimitiveGenerator::DefaultMaterialGuid()));

    // Frame 1 configures pools and registers WaterRippleFeature; rain accumulates across subsequent ticks.
    system.Update(world, 1.0f / 30.0f);
    auto* feature = services.GetFeature<WaterRippleFeature>();
    ASSERT_NE(feature, nullptr);
    const uint64_t disabledRev0 = feature->GetRevision(world.GetWorldId(), disabledPool.Bits());
    const uint64_t shelteredRev0 = feature->GetRevision(world.GetWorldId(), shelteredPool.Bits());

    for (int step = 0; step < 12; ++step)
        system.Update(world, 1.0f / 30.0f);

    float maxAbsExposed = 0.0f;
    for (int ix = -4; ix <= 4; ++ix)
    {
        for (int iz = -4; iz <= 4; ++iz)
        {
            const float h = feature->SampleHeightWorld(world.GetWorldId(), exposedPool.Bits(),
                                                       static_cast<float>(ix) * 0.4f,
                                                       static_cast<float>(iz) * 0.4f);
            maxAbsExposed = std::max(maxAbsExposed, std::abs(h));
        }
    }
    EXPECT_GT(maxAbsExposed, 1e-4f) << "Exposed ReactToRain pool should accumulate visible raindrop ripples";
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), disabledPool.Bits()), disabledRev0)
        << "Pool with ReactToRain=false should remain quiescent under rain";
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), shelteredPool.Bits()), shelteredRev0)
        << "Sheltered pool under RainShelter roof should suppress raindrop impulses";

    // Clearing ripples and stopping rain keeps the exposed pool quiescent.
    ASSERT_TRUE(feature->ClearPoolRipples(world.GetWorldId(), exposedPool.Bits()));
    world.GetComponentForWrite<Components::WeatherManager>(weatherEntity)->Rain = 0.0f;
    const uint64_t exposedRevCleared = feature->GetRevision(world.GetWorldId(), exposedPool.Bits());
    for (int step = 0; step < 5; ++step)
        system.Update(world, 1.0f / 30.0f);
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), exposedPool.Bits()), exposedRevCleared);
}

class WaterRippleScriptApiTest : public Testing::TemporaryWorkspaceEngineFixture
{
protected:
    Engine::Renderer::RenderServices m_NoDevice;
};

TEST_F(WaterRippleScriptApiTest, ScriptApiInjectsSplashesSamplesHeightAndReportsPools)
{
    EngineCore& engine = EngineCore::GetInstance();
    ASSERT_TRUE(engine.EnableRenderingLoop(&m_NoDevice));
    struct LoopGuard
    {
        EngineCore& Engine;
        ~LoopGuard() { Engine.DisableRenderingLoop(); }
    } guard{engine};

    ECS::World* world = engine.GetPrimaryWorld();
    ASSERT_NE(world, nullptr);

    EXPECT_FALSE(Ocean::Script::HasPools(*world));

    const ECS::EntityHandle poolEntity = world->CreateEntity();
    Components::WaterRipplePool pool{};
    pool.HalfExtents = {3.0f, 3.0f};
    pool.Resolution = 64u;
    pool.ReactToRain = false;
    Components::WorldTransform xf{};
    xf.Position = {0.0, 1.0, 0.0};
    world->AddComponentImmediate(poolEntity, pool);
    world->AddComponentImmediate(poolEntity, xf);

    WaterRippleSystem system(&m_NoDevice);
    system.Update(*world, 1.0f / 60.0f);

    EXPECT_TRUE(Ocean::Script::HasPools(*world));
    EXPECT_TRUE(Ocean::Script::InjectSplash(*world, Mathematics::WorldPosition(0.0, 1.0, 0.0), 0.45f, 0.16f));
    system.Update(*world, 1.0f / 60.0f);
    system.Update(*world, 1.0f / 60.0f);

    EXPECT_GT(std::abs(Ocean::Script::SampleHeight(*world, Mathematics::WorldPosition(0.0, 1.0, 0.0))), 1e-3f);
    EXPECT_FLOAT_EQ(Ocean::Script::SampleHeight(*world, Mathematics::WorldPosition(50.0, 1.0, 50.0)), 0.0f);
    EXPECT_FALSE(Ocean::Script::InjectSplash(*world, Mathematics::WorldPosition(50.0, 1.0, 50.0), 0.45f, 0.16f));
}

TEST(WaterRippleSystemTests, WaterRippleSpeedZeroFreezesPoolAndFastSpeedAdvancesMore)
{
    Engine::Renderer::RenderServices services;
    ECS::World world;
    WaterRippleSystem system(&services);

    const ECS::EntityHandle weatherEntity = world.CreateEntity();
    Components::WeatherManager weather{};
    weather.Condition = Components::WeatherCondition::Storm;
    weather.Rain = 1.0f;
    weather.Hail = 0.0f;
    world.AddComponentImmediate(weatherEntity, weather);

    const ECS::EntityHandle poolEntity = world.CreateEntity();
    Components::WaterRipplePool pool{};
    pool.HalfExtents = {2.0f, 2.0f};
    pool.Resolution = 64u;
    pool.ReactToRain = true;
    pool.RainDropRate = 40.0f;
    pool.RainSplashStrength = 0.08f;
    pool.RainSplashRadius = 0.16f;
    Components::WorldTransform xf{};
    xf.Position = {0.0, 1.0, 0.0};
    world.AddComponentImmediate(poolEntity, pool);
    world.AddComponentImmediate(poolEntity, xf);

    Engine::Renderer::PostProcessSettings frozenPp{};
    frozenPp.WaterRippleSpeed = 0.0f;
    frozenPp.WaterDropSize = 1.0f;
    services.SetWorldPostProcessSettings(world.GetWorldId(), frozenPp);

    system.Update(world, 1.0f / 30.0f);
    auto* feature = services.GetFeature<WaterRippleFeature>();
    ASSERT_NE(feature, nullptr);
    const uint64_t revFrozen0 = feature->GetRevision(world.GetWorldId(), poolEntity.Bits());
    for (int step = 0; step < 10; ++step)
        system.Update(world, 1.0f / 30.0f);
    EXPECT_EQ(feature->GetRevision(world.GetWorldId(), poolEntity.Bits()), revFrozen0);

    // Non-zero speed advances and drops accumulate ripples.
    Engine::Renderer::PostProcessSettings fastPp{};
    fastPp.WaterRippleSpeed = 2.0f;
    fastPp.WaterDropSize = 1.5f;
    services.SetWorldPostProcessSettings(world.GetWorldId(), fastPp);
    for (int step = 0; step < 10; ++step)
        system.Update(world, 1.0f / 30.0f);
    EXPECT_GT(feature->GetRevision(world.GetWorldId(), poolEntity.Bits()), revFrozen0);
}
