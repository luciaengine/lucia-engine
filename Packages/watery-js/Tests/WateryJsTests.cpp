#include "WateryJsComponent.h"
#include "WateryJsExtractionSystem.h"
#include "WateryJsMeshBuilder.h"
#include "WateryJsSceneSchema.h"
#include "WateryJsSimulation.h"
#include "WateryJsTypes.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::WateryJs
{
namespace
{

TEST(WateryJsTests, PresetsProvideValidOpticalDefaults)
{
    EXPECT_EQ(kWaterPresets.size(), static_cast<std::size_t>(WaterPreset::Count));
    for (const auto& preset : kWaterPresets)
    {
        EXPECT_GT(preset.Clarity, 0.0f);
        EXPECT_LE(preset.Clarity, 1.0f);
        EXPECT_GT(preset.WaterDepth, 0.0f);
        EXPECT_GE(preset.Ior, 1.3f);
        EXPECT_LE(preset.Ior, 1.4f);
    }

    Components::WateryWaterBody comp{};
    ApplyPresetToComponent(comp, WaterPreset::Ocean);
    EXPECT_EQ(comp.Preset, static_cast<std::uint8_t>(WaterPreset::Ocean));
    EXPECT_FLOAT_EQ(comp.WaterDepth, 8.0f);
}

TEST(WateryJsTests, WaveSamplingProducesUnitNormalsAndFreezingDamping)
{
    WaveSampleParams warm{};
    warm.WindSpeed = 6.0f;
    warm.TemperatureC = 18.0f;

    WaveSampleParams frozen = warm;
    frozen.TemperatureC = -10.0f;

    const WaveSample ws = SampleWaveHeight(2.7f, -1.4f, 3.1f, warm);
    const WaveSample fs = SampleWaveHeight(2.7f, -1.4f, 3.1f, frozen);

    const float nLen = std::sqrt(ws.Nx * ws.Nx + ws.Ny * ws.Ny + ws.Nz * ws.Nz);
    EXPECT_NEAR(nLen, 1.0f, 1e-4f);
    EXPECT_GT(ws.Ny, 0.0f);
    EXPECT_LT(std::fabs(fs.Height), std::fabs(ws.Height) * 0.25f);
}

TEST(WateryJsTests, BuoyancySolverSettlesMultiPointHull)
{
    WaveSampleParams params{};
    params.WaterLevel = 2.0f;
    params.WindSpeed = 1.5f;

    BuoyancyBody body{};
    body.Y = 0.0f;
    body.Draft = 0.25f;
    body.Points = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}};

    for (int i = 0; i < 90; ++i)
        StepBuoyancy(body, 1.0f / 60.0f, static_cast<float>(i) / 60.0f, params);

    EXPECT_GT(body.Y, 1.2f);
    EXPECT_LT(body.Y, 2.5f);
}

TEST(WateryJsTests, ShoalingMatchesDeepLimitAndAmplifiesShallowWaves)
{
    const ShoalingResult deep = SolveShoaling(100.0f, 1.0f);
    EXPECT_NEAR(deep.WaveNumber, 1.0f, 1e-4f);
    EXPECT_NEAR(deep.Gain, 1.0f, 1e-4f);

    const ShoalingResult shallow = SolveShoaling(0.5f, 0.4f);
    EXPECT_GT(shallow.WaveNumber, 0.4f);
    EXPECT_GT(shallow.Gain, 1.0f);
}

TEST(WateryJsTests, OpticsComputeFresnelRefractionTirExtinctionAndSunEntry)
{
    EXPECT_NEAR(WaterReflectance(1.0f), 0.02037f, 0.002f);
    EXPECT_FLOAT_EQ(WaterReflectance(0.2f, kWaterIndexOfRefraction, 1.0f), 1.0f);

    Mathematics::Vector3 refracted{};
    EXPECT_TRUE(WaterRefract(Mathematics::Vector3(0.0f, -1.0f, 0.0f),
                             Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                             kAirToWaterEta,
                             refracted));
    EXPECT_NEAR(refracted.y, -1.0f, 1e-5f);

    const Mathematics::Vector3 ext = WaterExtinction(0.2f);
    EXPECT_GT(ext.x, ext.y);
    EXPECT_GT(ext.y, ext.z);

    const OpticalSample opt = EvaluateWaterOptics(0.9f, 3.0f, 0.1f, Mathematics::Vector3(0.4f, 0.85f, 0.2f));
    EXPECT_GT(opt.Transmission.z, opt.Transmission.x);

    const SunBendResult constantBend = opt.Bend;
    const SunEntryResult entry = SolveSunEntry(
        1.0f, -2.0f, 0.5f, 0.0f,
        [constantBend](float, float) { return constantBend; });
    EXPECT_TRUE(entry.Converged);
    EXPECT_NEAR(entry.Det, 1.0f, 1e-3f);
    EXPECT_LE(ComputeSunFocus(0.0f), 4.5f);

    const Mathematics::Vector3 col = ComputeWaterColumnLight(
        Mathematics::Vector3(1.0f, 1.0f, 1.0f),
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        Mathematics::Vector3(0.0f, 0.0f, 0.0f),
        2.0f, 2.0f, 2.0f);
    EXPECT_GT(col.z, col.x);
    EXPECT_GE(ComputeWaterBedFocus(1.2f, 1.1f, 0.5f, 1.0f), -0.86f);
}

TEST(WateryJsTests, KelvinWakeShoreWetnessAndImpactRing)
{
    const KelvinWakeSample ahead = SampleKelvinWake(5.0f, 0.0f, 0.0f, 0.0f, 4.0f, 0.0f, 1.5f);
    const KelvinWakeSample behind = SampleKelvinWake(-6.0f, 2.1f, 0.0f, 0.0f, 4.0f, 0.0f, 1.5f);
    EXPECT_FLOAT_EQ(ahead.Height, 0.0f);
    EXPECT_GT(behind.Foam, 0.0f);

    EXPECT_FLOAT_EQ(ComputeShoreWetness(0.0f, 0.0f), 1.0f);
    EXPECT_FLOAT_EQ(ComputeShoreWetness(10.0f, 0.0f), 0.0f);

    ImpactRing ring;
    ring.AddImpact(1.5f, -2.5f, 0.4f, 0.8f);
    EXPECT_EQ(ring.Count(), 1u);
    EXPECT_FLOAT_EQ(ring.Data()[0], 1.5f);
    EXPECT_FLOAT_EQ(ring.Data()[1], -2.5f);
    ring.Clear();
    EXPECT_EQ(ring.Count(), 0u);
}

TEST(WateryJsTests, DepressionStorageAndWaterBodyPatches)
{
    const std::vector<double> elev{
        1.0, 1.0, 1.0,
        1.0, 0.2, 1.0,
        1.0, 1.0, 1.0,
    };
    const std::vector<double> spill = ComputeDepressionStorage(elev, 3u);
    ASSERT_EQ(spill.size(), 9u);
    EXPECT_NEAR(spill[4], 0.8, 1e-6);
    EXPECT_DOUBLE_EQ(spill[0], 0.0);
    EXPECT_GT(FilledDepth(0.01f, 0.95f, true), FilledDepth(0.01f, 0.25f, true));

    const WaterBodyPatch patch = MakeWaterBodyPatch(1u, -10.0f, -10.0f, 10.0f, 10.0f, 0.5f, 0.0f, 0.0f, true);
    const std::vector<WaterBodyPatch> patches{patch};
    EXPECT_FLOAT_EQ(BodyAt(patches, 0.0f, 0.0f, 1.0f), 1.5f);
    EXPECT_TRUE(std::isinf(BodyAt(patches, 20.0f, 0.0f, 1.0f)));
}

TEST(WateryJsTests, IceThermalAndFractureMechanics)
{
    IceColumnState col = MakeIceColumn(1.0f, 0.0f);
    const IceThermalWeather cold{-10.0f, 0.0f, 0.01f};
    for (int i = 0; i < 20; ++i)
        StepThermalColumn(col, cold, 0.25f);
    EXPECT_GT(col.Ice, 0.0f);
    EXPECT_TRUE(col.Covered);

    const IceEdgeState before = EvaluateIceEdgeResponse(0.1f, 1.0f, 0.016f);
    const IceEdgeState after = EvaluateIceEdgeResponse(2.0f, 1.0f, 0.016f);
    EXPECT_GT(after.Stress, before.Stress);

    const IceFractureGraph graph = BuildIceFractureGraph(6138u);
    EXPECT_EQ(graph.Pieces.size(), 16u);
    EXPECT_FALSE(graph.Cracks.empty());
    const IceShardPose pose = EvaluateIceShardPose(graph.Pieces[2], after);
    EXPECT_TRUE(std::isfinite(pose.X) && std::isfinite(pose.Rx));
}

TEST(WateryJsTests, MeshBuildersGenerateValidGeometryForAllWaterBodyKinds)
{
    Components::WateryWaterBody comp{};

    // Lake (grid)
    comp.Kind = static_cast<std::uint8_t>(WaterBodyKind::Lake);
    comp.UsePondOutline = false;
    const WateryJsMeshOutput lake = BuildWateryWaterBodyMesh(comp);
    ASSERT_NE(lake.CpuMesh, nullptr);
    EXPECT_GT(lake.Stats.VertexCount, 100u);
    EXPECT_GT(lake.Stats.TriangleCount, 100u);
    EXPECT_EQ(lake.CpuMesh->Indices.size() % 3u, 0u);

    // Lake (organic pond outline)
    comp.UsePondOutline = true;
    const WateryJsMeshOutput pond = BuildWateryWaterBodyMesh(comp);
    ASSERT_NE(pond.CpuMesh, nullptr);
    EXPECT_GT(pond.Stats.TriangleCount, 50u);
    EXPECT_NE(lake.Hash, pond.Hash);

    // River course
    comp.Kind = static_cast<std::uint8_t>(WaterBodyKind::River);
    const WateryJsMeshOutput river = BuildWateryWaterBodyMesh(comp);
    ASSERT_NE(river.CpuMesh, nullptr);
    EXPECT_GT(river.Stats.VertexCount, 50u);
    EXPECT_GT(river.Stats.TriangleCount, 50u);

    // Breaking wave (must overturn with positive turnback)
    comp.Kind = static_cast<std::uint8_t>(WaterBodyKind::BreakingWave);
    comp.WavePhase = 0.72f;
    const WateryJsMeshOutput breaker = BuildWateryWaterBodyMesh(comp);
    ASSERT_NE(breaker.CpuMesh, nullptr);
    EXPECT_GT(breaker.Stats.BreakerTurnback, 0.0f);
    EXPECT_GT(breaker.Stats.MeanFoam, 0.0f);

    // Fractured ice sheet
    comp.Kind = static_cast<std::uint8_t>(WaterBodyKind::IceSheet);
    comp.IceAge = 2.0f;
    const WateryJsMeshOutput ice = BuildWateryWaterBodyMesh(comp);
    ASSERT_NE(ice.CpuMesh, nullptr);
    EXPECT_EQ(ice.Stats.IcePieceCount, 16u);
    EXPECT_GT(ice.Stats.TriangleCount, 100u);
}

TEST(WateryJsTests, HashDeterminismAndSceneSchemaRoundTrip)
{
    Components::WateryWaterBody a{};
    Components::WateryWaterBody b{};
    EXPECT_EQ(HashWateryWaterBody(a), HashWateryWaterBody(b));
    b.WindSpeed = 7.5f;
    EXPECT_NE(HashWateryWaterBody(a), HashWateryWaterBody(b));

    RegisterWateryJsSceneSchemas();
    ASSERT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("WateryWaterBody"));
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("WateryWaterBody");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    std::string err;
    EXPECT_TRUE(schema->AddDefault(world, entity, &err));
    const Scene::SceneReadContext readCtx{};
    EXPECT_TRUE(schema->ApplyProperty(world, entity, readCtx, "kind", "2", &err));
    EXPECT_TRUE(schema->ApplyProperty(world, entity, readCtx, "waveHeight", "2.75", &err));
    EXPECT_TRUE(schema->ApplyProperty(world, entity, readCtx, "usePondOutline", "true", &err));

    const auto* loaded = world.GetComponent<Components::WateryWaterBody>(entity);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Kind, 2u);
    EXPECT_FLOAT_EQ(loaded->WaveHeight, 2.75f);
    EXPECT_TRUE(loaded->UsePondOutline);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());
}

TEST(WateryJsTests, ExtractionSystemPublishesAndReleasesMesh)
{
    ECS::ComponentRegistry::RegisterComponent<Components::WateryWaterBody>("WateryWaterBody");
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::WorldTransform{});
    world.AddComponentImmediate(entity, Components::WateryWaterBody{});

    WateryJsExtractionSystem system(nullptr);
    system.Update(world, 0.016f);
    world.ProcessCommands();

    EXPECT_TRUE(world.HasComponent<Components::LocalBounds>(entity));
    Engine::Renderer::ExternalProceduralMeshInfo info{};
    EXPECT_TRUE(Engine::Renderer::ProceduralMeshInstanceService::Get().ResolveExternalMesh(
        kWateryJsProviderId, world, entity, info));
    EXPECT_NE(info.CpuMesh, nullptr);

    world.RemoveComponentImmediate<Components::WateryWaterBody>(entity);
    system.Update(world, 0.016f);
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(kWateryJsProviderId, nullptr);
}

} // namespace
} // namespace GameEngine::WateryJs
