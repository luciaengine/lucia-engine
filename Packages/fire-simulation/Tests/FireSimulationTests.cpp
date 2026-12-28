#include "FireSimulationComponent.h"
#include "FireSimulationSceneSchema.h"
#include "FireSimulationSystem.h"
#include "FireSpreadGrid.h"
#include "VolumetricFireParams.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using GameEngine::ColorLinear;
using GameEngine::FireSimulation::EmberHopEvent;
using GameEngine::FireSimulation::EvaluateBlackbodyColor;
using GameEngine::FireSimulation::EvaluateFlameNoise3D;
using GameEngine::FireSimulation::EvaluateFlamePoint;
using GameEngine::FireSimulation::FireCell;
using GameEngine::FireSimulation::FireCellState;
using GameEngine::FireSimulation::FireInstance;
using GameEngine::FireSimulation::FireSpreadConfig;
using GameEngine::FireSimulation::FireSpreadGrid;
using GameEngine::FireSimulation::FireSpreadStats;
using GameEngine::FireSimulation::IntegrateVolumetricFireRay;
using GameEngine::FireSimulation::IntersectShearedBox;
using GameEngine::FireSimulation::VolumetricFireParams;
using GameEngine::FireSimulation::VolumetricFireSample;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;

TEST(FireSimulationTests, IgnitionSpreadsAlongDryFuel)
{
    FireSpreadConfig config{};
    config.Width = 24u;
    config.Height = 24u;
    config.WindVelocity = Vector2(0.0f, 0.0f);
    config.EmberSpawnChance = 0.0f;
    config.HeatDiffusionRate = 3.2f;
    config.BurnHeatRelease = 3.6f;

    FireSpreadGrid grid(config);
    grid.FillUniform(1.0f, 0.0f);
    grid.IgniteCell(12u, 12u, 1.8f);

    const FireSpreadStats initialStats = grid.ComputeStats();
    EXPECT_EQ(initialStats.BurningCellCount, 1u);

    for (int i = 0; i < 180; ++i)
        grid.StepFixed();

    const FireSpreadStats afterStats = grid.ComputeStats();
    EXPECT_GT(afterStats.BurningCellCount + afterStats.BurnedOutCellCount, 5u);
    EXPECT_LT(afterStats.TotalFuel, initialStats.TotalFuel);
}

TEST(FireSimulationTests, MoistureBlocksAndExtinguishesFire)
{
    FireSpreadConfig config{};
    config.Width = 24u;
    config.Height = 16u;
    config.WindVelocity = Vector2(3.5f, 0.0f);
    config.EmberSpawnChance = 0.0f;
    config.ExtinguishMoistureThreshold = 0.6f;

    FireSpreadGrid grid(config);
    grid.FillUniform(1.0f, 0.0f);

    // Build a saturated wet barrier strip across x = 10..12.
    for (std::uint32_t y = 0u; y < config.Height; ++y)
    {
        for (std::uint32_t x = 10u; x <= 12u; ++x)
            grid.SetMoisture(x, y, 0.95f);
    }

    grid.IgniteCell(7u, 8u, 1.8f);
    for (int i = 0; i < 240; ++i)
        grid.StepFixed();

    // Cells past the wet barrier should remain unburnt.
    for (std::uint32_t y = 0u; y < config.Height; ++y)
    {
        for (std::uint32_t x = 14u; x < config.Width; ++x)
            EXPECT_EQ(grid.GetCell(x, y).State, FireCellState::Unburnt);
    }

    // Applying water directly onto a burning cell quenches it immediately.
    grid.Reset(config);
    grid.FillUniform(1.0f, 0.0f);
    grid.IgniteCell(8u, 8u, 1.8f);
    EXPECT_EQ(grid.GetCell(8u, 8u).State, FireCellState::Burning);
    grid.ApplyWaterRadius(8.0f, 8.0f, 1.5f, 0.85f);
    EXPECT_EQ(grid.GetCell(8u, 8u).State, FireCellState::Unburnt);
}

TEST(FireSimulationTests, WindBiasesHeatAndSpreadDownwind)
{
    FireSpreadConfig config{};
    config.Width = 32u;
    config.Height = 16u;
    config.WindVelocity = Vector2(4.0f, 0.0f);
    config.WindHeatBias = 4.0f;
    config.HeatDiffusionRate = 1.6f;
    config.EmberSpawnChance = 0.0f;

    FireSpreadGrid grid(config);
    grid.FillUniform(1.0f, 0.0f);
    grid.IgniteCell(16u, 8u, 2.0f);

    for (int i = 0; i < 120; ++i)
        grid.StepFixed();

    float upwindHeat = 0.0f;
    float downwindHeat = 0.0f;
    int upwindIgnited = 0;
    int downwindIgnited = 0;
    for (std::uint32_t y = 0u; y < config.Height; ++y)
    {
        for (std::uint32_t x = 0u; x < config.Width; ++x)
        {
            const FireCell cell = grid.GetCell(x, y);
            const bool ignited = cell.State != FireCellState::Unburnt;
            if (x < 16u)
            {
                upwindHeat += cell.Heat;
                if (ignited)
                    ++upwindIgnited;
            }
            else if (x > 16u)
            {
                downwindHeat += cell.Heat;
                if (ignited)
                    ++downwindIgnited;
            }
        }
    }

    EXPECT_GT(downwindHeat, upwindHeat);
    EXPECT_GT(downwindIgnited, upwindIgnited);
}

TEST(FireSimulationTests, FuelDepletionLeadsToBurnout)
{
    FireSpreadConfig config{};
    config.Width = 8u;
    config.Height = 8u;
    config.WindVelocity = Vector2(0.0f, 0.0f);
    config.BurnRate = 0.8f;
    config.EmberSpawnChance = 0.0f;

    FireSpreadGrid grid(config);
    grid.FillUniform(0.0f, 0.0f);
    grid.SetFuel(4u, 4u, 0.4f);
    grid.IgniteCell(4u, 4u, 1.5f);

    EXPECT_EQ(grid.GetCell(4u, 4u).State, FireCellState::Burning);
    for (int i = 0; i < 60; ++i)
        grid.StepFixed();

    const FireCell cell = grid.GetCell(4u, 4u);
    EXPECT_EQ(cell.State, FireCellState::BurnedOut);
    EXPECT_FLOAT_EQ(cell.Fuel, 0.0f);
    EXPECT_FLOAT_EQ(cell.BurnIntensity, 0.0f);
}

TEST(FireSimulationTests, EmberHopsAreDeterministicAndBounded)
{
    FireSpreadConfig config{};
    config.Width = 32u;
    config.Height = 32u;
    config.WindVelocity = Vector2(2.5f, 0.5f);
    config.EmberSpawnChance = 1.5f;
    config.EmberMinDistanceCells = 2.0f;
    config.EmberMaxDistanceCells = 6.0f;
    config.MaxEmberInstances = 16u;
    config.MaxFlameInstances = 12u;
    config.MaxSmokeInstances = 12u;
    config.Seed = 4242u;

    FireSpreadGrid gridA(config);
    gridA.FillUniform(1.0f, 0.0f);
    gridA.IgniteRadius(10.0f, 16.0f, 2.0f, 1.6f);

    FireSpreadGrid gridB(config);
    gridB.FillUniform(1.0f, 0.0f);
    gridB.IgniteRadius(10.0f, 16.0f, 2.0f, 1.6f);

    for (int i = 0; i < 45; ++i)
    {
        gridA.StepFixed();
        gridB.StepFixed();
    }

    EXPECT_GT(gridA.GetTotalEmberHops(), 0u);
    EXPECT_EQ(gridA.GetTotalEmberHops(), gridB.GetTotalEmberHops());

    std::vector<FireInstance> flamesA, smokeA;
    std::vector<EmberHopEvent> embersA;
    std::vector<FireInstance> flamesB, smokeB;
    std::vector<EmberHopEvent> embersB;
    gridA.ExtractRenderInstances(flamesA, smokeA, embersA);
    gridB.ExtractRenderInstances(flamesB, smokeB, embersB);

    EXPECT_LE(flamesA.size(), config.MaxFlameInstances);
    EXPECT_LE(smokeA.size(), config.MaxSmokeInstances);
    EXPECT_LE(embersA.size(), config.MaxEmberInstances);
    EXPECT_EQ(embersA.size(), embersB.size());

    for (std::size_t i = 0u; i < embersA.size(); ++i)
    {
        EXPECT_EQ(embersA[i].SourceX, embersB[i].SourceX);
        EXPECT_EQ(embersA[i].SourceY, embersB[i].SourceY);
        EXPECT_EQ(embersA[i].TargetX, embersB[i].TargetX);
        EXPECT_EQ(embersA[i].TargetY, embersB[i].TargetY);
        EXPECT_EQ(embersA[i].Tick, embersB[i].Tick);
    }

    // Verify a different seed produces a distinct hash sequence.
    EXPECT_NE(FireSpreadGrid::HashState(4242u, 10u, 5u, 6u, 0x101u),
              FireSpreadGrid::HashState(9999u, 10u, 5u, 6u, 0x101u));
}

TEST(FireSimulationTests, SemiLagrangianSmokeAdvectsWithinBoundsAndConservesInteriorMass)
{
    FireSpreadConfig config{};
    config.Width = 40u;
    config.Height = 40u;
    config.CellSize = 1.0f;
    config.FixedStepSeconds = 1.0f / 60.0f;
    config.WindVelocity = Vector2(12.0f, 0.0f);
    config.SmokeEmissionRate = 0.0f;
    config.SmokeDissipationRate = 0.0f;
    config.EmberSpawnChance = 0.0f;

    FireSpreadGrid grid(config);
    grid.FillUniform(0.0f, 0.0f);

    // Seed an interior Gaussian smoke plume well away from boundaries.
    double initialMass = 0.0;
    double initialWeightedX = 0.0;
    for (std::uint32_t y = 10u; y <= 30u; ++y)
    {
        for (std::uint32_t x = 6u; x <= 18u; ++x)
        {
            const float dx = static_cast<float>(x) - 12.0f;
            const float dy = static_cast<float>(y) - 20.0f;
            const float s = std::exp(-(dx * dx + dy * dy) / 8.0f);
            grid.SetSmoke(x, y, s);
            initialMass += s;
            initialWeightedX += s * static_cast<double>(x);
        }
    }
    const double initialCentroidX = initialWeightedX / initialMass;

    for (int i = 0; i < 30; ++i)
        grid.StepFixed();

    double finalMass = 0.0;
    double finalWeightedX = 0.0;
    for (std::uint32_t y = 0u; y < config.Height; ++y)
    {
        for (std::uint32_t x = 0u; x < config.Width; ++x)
        {
            const float s = grid.GetCell(x, y).Smoke;
            EXPECT_TRUE(std::isfinite(s));
            EXPECT_GE(s, 0.0f);
            EXPECT_LE(s, FireSpreadGrid::kMaxSmoke);
            finalMass += s;
            finalWeightedX += s * static_cast<double>(x);
        }
    }
    const double finalCentroidX = finalWeightedX / finalMass;

    // 30 ticks at 12 cells/sec = 6.0 cells downwind shift.
    EXPECT_NEAR(finalMass, initialMass, initialMass * 0.02);
    EXPECT_NEAR(finalCentroidX - initialCentroidX, 6.0, 0.25);
}

TEST(FireSimulationTests, VolumetricBlackbodyAndRayIntegrationAreFiniteAndNonNegative)
{
    // Blackbody ramp monotonicity and chromatic shift (red ember -> hotter yellow/white).
    const ColorLinear ember = EvaluateBlackbodyColor(1100.0f);
    const ColorLinear orange = EvaluateBlackbodyColor(2200.0f);
    const ColorLinear whiteHot = EvaluateBlackbodyColor(5200.0f);

    EXPECT_TRUE(std::isfinite(ember.r) && std::isfinite(ember.g) && std::isfinite(ember.b));
    EXPECT_GE(ember.r, 0.0f);
    EXPECT_GE(ember.g, 0.0f);
    EXPECT_GE(ember.b, 0.0f);
    EXPECT_GT(ember.r, ember.b);
    EXPECT_GT(orange.g, ember.g);
    EXPECT_GT(whiteHot.b, orange.b);

    // Invalid temperatures clamp safely.
    const ColorLinear nanColor = EvaluateBlackbodyColor(std::numeric_limits<float>::quiet_NaN());
    EXPECT_TRUE(std::isfinite(nanColor.r) && std::isfinite(nanColor.g) && std::isfinite(nanColor.b));

    // Deterministic noise stays bounded in [0, 1].
    const float n0 = EvaluateFlameNoise3D(Vector3(1.2f, 3.4f, -0.7f));
    const float n1 = EvaluateFlameNoise3D(Vector3(1.2f, 3.4f, -0.7f));
    EXPECT_FLOAT_EQ(n0, n1);
    EXPECT_GE(n0, 0.0f);
    EXPECT_LE(n0, 1.0f);

    VolumetricFireParams params{};
    params.BoxHalfExtents = Vector3(0.6f, 1.4f, 0.6f);
    params.WindShear = Vector2(0.35f, 0.0f);
    params.RaySteps = 32u;

    // Miss ray produces zero emission and unit transmittance.
    const VolumetricFireSample missSample =
        IntegrateVolumetricFireRay(Vector3(10.0f, 0.0f, -3.0f), Vector3(0.0f, 0.0f, 1.0f), params);
    EXPECT_FALSE(missSample.HitBox);
    EXPECT_FLOAT_EQ(missSample.Transmittance, 1.0f);
    EXPECT_FLOAT_EQ(missSample.Color.a, 0.0f);

    // Sheared box hit produces finite positive radiance and valid transmittance.
    float tMin = 0.0f;
    float tMax = 0.0f;
    EXPECT_TRUE(IntersectShearedBox(Vector3(0.17f, 0.0f, -3.0f), Vector3(0.0f, 0.0f, 1.0f), params, tMin, tMax));
    EXPECT_LT(tMin, tMax);

    float density = 0.0f;
    float temperatureK = 0.0f;
    EvaluateFlamePoint(Vector3(0.17f, 0.0f, 0.0f), params, density, temperatureK);
    EXPECT_GT(density, 0.0f);
    EXPECT_GE(temperatureK, params.MinKelvin);
    EXPECT_LE(temperatureK, params.MaxKelvin);

    const VolumetricFireSample hitSample =
        IntegrateVolumetricFireRay(Vector3(0.17f, 0.0f, -3.0f), Vector3(0.0f, 0.0f, 1.0f), params);
    EXPECT_TRUE(hitSample.HitBox);
    EXPECT_TRUE(std::isfinite(hitSample.Color.r));
    EXPECT_TRUE(std::isfinite(hitSample.Color.g));
    EXPECT_TRUE(std::isfinite(hitSample.Color.b));
    EXPECT_TRUE(std::isfinite(hitSample.Color.a));
    EXPECT_GT(hitSample.Color.r, 0.0f);
    EXPECT_GE(hitSample.Color.g, 0.0f);
    EXPECT_GE(hitSample.Color.b, 0.0f);
    EXPECT_GT(hitSample.Color.a, 0.0f);
    EXPECT_LE(hitSample.Color.a, 1.0f);
    EXPECT_GE(hitSample.Transmittance, 0.0f);
    EXPECT_LT(hitSample.Transmittance, 1.0f);
    EXPECT_GE(hitSample.PeakTemperatureKelvin, params.MinKelvin);
}

TEST(FireSimulationComponentTests, ComponentRegistrationFactoryAndSceneSchemaRoundTrip)
{
    namespace ECS = GameEngine::ECS;
    namespace Scene = GameEngine::Scene;
    namespace Components = GameEngine::Components;

    ECS::ComponentRegistry::RegisterComponent<Components::FireSimulation>("FireSimulation");
    const Components::FireSimulation defaults{};
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::FireSimulation>();
    ECS::ComponentFactory::RegisterDefaultBytes(typeId, &defaults, sizeof(defaults), /*addable=*/true);
    GameEngine::FireSimulation::RegisterFireSimulationSceneSchemas();

    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    const auto addable = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(addable.begin(), addable.end(), typeId), addable.end());

    ECS::World world(nullptr);
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Components::FireSimulation>(entity));

    Components::FireSimulation modified = *world.GetComponent<Components::FireSimulation>(entity);
    modified.Enabled = false;
    modified.Preset = Components::FireSimulationPreset::WindDrivenSpread;
    modified.WindX = 5.0f;
    modified.WindZ = 0.8f;
    modified.GridWidth = 64u;
    modified.RaySteps = 48u;
    modified.EmissionIntensity = 4.4f;
    modified.Seed = 4242u;
    world.AddComponentImmediate(entity, modified);

    const auto* stored = world.GetComponent<Components::FireSimulation>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_FALSE(stored->Enabled);
    EXPECT_EQ(stored->Preset, Components::FireSimulationPreset::WindDrivenSpread);
    EXPECT_FLOAT_EQ(stored->WindX, 5.0f);
    EXPECT_FLOAT_EQ(stored->WindZ, 0.8f);
    EXPECT_EQ(stored->GridWidth, 64u);
    EXPECT_EQ(stored->RaySteps, 48u);
    EXPECT_FLOAT_EQ(stored->EmissionIntensity, 4.4f);
    EXPECT_EQ(stored->Seed, 4242u);

    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("FireSimulation");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle reloaded = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    std::string error;
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(dot + 1u, eq - (dot + 1u));
        const std::string val = line.substr(eq + 3u);
        EXPECT_TRUE(schema->ApplyProperty(world, reloaded, readCtx, prop, val, &error)) << line << ": " << error;
    }

    const auto* roundTripped = world.GetComponent<Components::FireSimulation>(reloaded);
    ASSERT_NE(roundTripped, nullptr);
    EXPECT_FALSE(roundTripped->Enabled);
    EXPECT_EQ(roundTripped->Preset, Components::FireSimulationPreset::WindDrivenSpread);
    EXPECT_FLOAT_EQ(roundTripped->WindX, 5.0f);
    EXPECT_FLOAT_EQ(roundTripped->WindZ, 0.8f);
    EXPECT_EQ(roundTripped->GridWidth, 64u);
    EXPECT_EQ(roundTripped->RaySteps, 48u);
    EXPECT_FLOAT_EQ(roundTripped->EmissionIntensity, 4.4f);
    EXPECT_EQ(roundTripped->Seed, 4242u);
}

TEST(FireSimulationSystemTests, HeadlessSimulationAndMeshExtractionLifecycle)
{
    namespace ECS = GameEngine::ECS;
    namespace Components = GameEngine::Components;
    namespace FireSim = GameEngine::FireSimulation;
    namespace Renderer = GameEngine::Engine::Renderer;

    ECS::ComponentRegistry::RegisterComponent<Components::Transform>("Transform");
    ECS::ComponentRegistry::RegisterComponent<Components::WorldTransform>("WorldTransform");
    ECS::ComponentRegistry::RegisterComponent<Components::FireSimulation>("FireSimulation");

    FireSim::FireSimulationSystem::ClearActiveFireStats();
    auto& service = Renderer::ProceduralMeshInstanceService::Get();
    service.ReleaseProvider(FireSim::kProceduralProviderId, nullptr);

    ECS::World world(nullptr);
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::WorldTransform wt{};
    wt.Position = GameEngine::Mathematics::WorldPosition{2.0, 0.5, -1.0};
    wt.Basis = GameEngine::Mathematics::Matrix3x3::Identity();
    wt.Version = 1u;
    world.AddComponentImmediate(entity, wt);

    Components::FireSimulation comp{};
    comp.Enabled = true;
    comp.Preset = Components::FireSimulationPreset::WindDrivenSpread;
    comp.GridWidth = 24u;
    comp.GridHeight = 24u;
    comp.CellSize = 0.4f;
    comp.WindX = 3.0f;
    comp.WindZ = 0.5f;
    comp.FlameHalfHeight = 1.6f;
    comp.FlameIntensity = 1.2f;
    comp.Seed = 2026u;
    world.AddComponentImmediate(entity, comp);

    FireSim::FireSimulationSystem system(nullptr);
    system.Update(world, 0.0f);

    FireSim::ActiveFireStats stats0{};
    ASSERT_TRUE(FireSim::FireSimulationSystem::GetActiveFireStats(world.GetWorldId(), entity, stats0));
    EXPECT_GT(stats0.BurningCellCount, 0u);
    EXPECT_EQ(stats0.TickCount, 0u);
    EXPECT_EQ(stats0.GeometryRevision, 1u);
    EXPECT_GT(stats0.VertexCount, 0u);
    EXPECT_GT(stats0.IndexCount, 0u);
    EXPECT_EQ(stats0.IndexCount % 3u, 0u);

    Renderer::ExternalProceduralMeshInfo meshInfo{};
    ASSERT_TRUE(service.ResolveExternalMesh(FireSim::kProceduralProviderId, world, entity, meshInfo));
    ASSERT_NE(meshInfo.CpuMesh, nullptr);
    EXPECT_EQ(meshInfo.GeometryRevision, stats0.GeometryRevision);
    EXPECT_GT(meshInfo.LocalBoundingRadiusMeters, 0.1f);
    for (const GameEngine::Vertex& v : meshInfo.CpuMesh->Vertices)
    {
        EXPECT_TRUE(std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2]));
        EXPECT_TRUE(std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2]));
    }

    // Advance 6 ticks at 60 Hz (0.1 s) and verify live simulation progression and mesh revision bump.
    for (int i = 0; i < 6; ++i)
        system.Update(world, 1.0f / 60.0f);

    FireSim::ActiveFireStats stats1{};
    ASSERT_TRUE(FireSim::FireSimulationSystem::GetActiveFireStats(world.GetWorldId(), entity, stats1));
    EXPECT_GE(stats1.TickCount, 5u);
    EXPECT_GT(stats1.GeometryRevision, stats0.GeometryRevision);
    EXPECT_EQ(stats1.ComponentHash, stats0.ComponentHash);
    EXPECT_GT(stats1.TotalSmoke, 0.0f);

    // Changing component parameters re-initializes the grid with a new component hash.
    comp.Seed = 9001u;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.0f);

    FireSim::ActiveFireStats statsReset{};
    ASSERT_TRUE(FireSim::FireSimulationSystem::GetActiveFireStats(world.GetWorldId(), entity, statsReset));
    EXPECT_NE(statsReset.ComponentHash, stats0.ComponentHash);
    EXPECT_EQ(statsReset.TickCount, 0u);
    EXPECT_GT(statsReset.GeometryRevision, stats1.GeometryRevision);

    // Disabling the component releases the cached mesh and active stats.
    comp.Enabled = false;
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.0f);

    EXPECT_FALSE(FireSim::FireSimulationSystem::GetActiveFireStats(world.GetWorldId(), entity, statsReset));
    EXPECT_FALSE(service.ResolveExternalMesh(FireSim::kProceduralProviderId, world, entity, meshInfo));

    service.ReleaseProvider(FireSim::kProceduralProviderId, nullptr);
    FireSim::FireSimulationSystem::ClearActiveFireStats();
}
