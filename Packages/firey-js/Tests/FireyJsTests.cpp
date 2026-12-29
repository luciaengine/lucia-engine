#include <gtest/gtest.h>

#include "Assets/ModelAsset.h"
#include "FireyJsComponent.h"
#include "FireyJsExtractionSystem.h"
#include "FireyJsMeshBuilder.h"
#include "FireyJsSceneSchema.h"
#include "FireyJsSimulation.h"
#include "FireyJsThermal.h"
#include "FireyJsTypes.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/World.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"

#include <cmath>
#include <limits>
#include <type_traits>

namespace GameEngine::FireyJs
{
namespace
{

TEST(FireyJsPresets, CatalogPalettesQualitiesAndTimbresComplete)
{
    EXPECT_EQ(GetFireySceneCatalog().size(), 32u);
    EXPECT_EQ(GetFireyPalettes().size(), 14u);
    EXPECT_EQ(GetFireyQualities().size(), 3u);
    EXPECT_EQ(GetFireyTimbres().size(), 29u);

    const FireyScenePreset& afterburner = FindFireySceneByKey("afterburner");
    EXPECT_EQ(afterburner.Id, FireySceneId::Afterburner);
    EXPECT_EQ(afterburner.Group, FireySceneGroup::Propulsion);
    EXPECT_EQ(afterburner.DefaultPalette, FireyPaletteId::Jet);

    const FireyScenePreset& lava = FindFireySceneByKey("lava");
    EXPECT_EQ(lava.Id, FireySceneId::Lava);
    EXPECT_EQ(lava.Group, FireySceneGroup::Volcanic);
    EXPECT_EQ(lava.DefaultMaterial, FireyThermalMaterial::Basalt);

    const FireyScenePreset& fallback = FindFireySceneByKey("unknown-preset");
    EXPECT_EQ(fallback.Id, FireySceneId::Campfire);
}

TEST(FireyJsThermal, WoodSteelAndBasaltEvolveWithRetainedHistory)
{
    FireyThermalBody wood(FireyThermalMaterial::Wood, 11, 0.1f);
    wood.Step(6.0f, 1.0f, 0.0f, 1.0f);
    EXPECT_GT(wood.State().Heat, 0.7f);
    EXPECT_GT(wood.State().Char, 0.2f);
    EXPECT_LT(wood.State().Fuel, 1.0f);
    EXPECT_GT(wood.State().Flame, 0.0f);
    const Mathematics::Vector3 woodRgb = SampleThermalStateColor(wood.State());
    EXPECT_GT(woodRgb.x, woodRgb.z);

    FireyThermalBody steel(FireyThermalMaterial::Steel, 7, 0.05f);
    steel.Step(4.0f, 0.65f, 0.0f, 1.0f);
    const float peakTemper = steel.State().Temper;
    EXPECT_GT(peakTemper, 0.1f);
    steel.Step(20.0f, 0.0f, 1.0f, 1.0f);
    const float cooledTemper = steel.State().Temper;
    EXPECT_GE(cooledTemper, peakTemper);
    EXPECT_LT(steel.State().Heat, 0.05f);
    steel.Step(10.0f, 0.0f, 1.0f, 1.0f);
    EXPECT_FLOAT_EQ(steel.State().Temper, cooledTemper);

    FireyThermalBody basalt(FireyThermalMaterial::Basalt, 3, 0.95f);
    EXPECT_EQ(basalt.State().Phase, FireyThermalPhase::Liquid);
    basalt.Step(12.0f, 0.0f, 0.9f, 1.0f);
    EXPECT_GT(basalt.State().Crust, 0.1f);
    EXPECT_TRUE(basalt.State().Phase == FireyThermalPhase::Crusting ||
                basalt.State().Phase == FireyThermalPhase::Cooled);
}

TEST(FireyJsThermal, ConductionStripDiffusesSymmetrically)
{
    FireyThermalStrip strip(FireyThermalMaterial::Steel, 16, 0.0f, 0.5f);
    std::vector<float> power(16, 0.0f);
    const std::vector<float> cooling(16, 0.0f);
    power[8] = 1.0f;
    strip.Step(3.0f, power, cooling);
    EXPECT_GT(strip.Heat()[8], strip.Heat()[7]);
    EXPECT_GT(strip.Heat()[7], strip.Heat()[0]);
    EXPECT_NEAR(strip.Heat()[7], strip.Heat()[9], 1e-5f);
}

TEST(FireyJsSimulation, WindHistoryAndSplitEventsAreDeterministic)
{
    WindHistory hist(true);
    hist.Begin(0.0, 1.0f, 0.0f);
    hist.Begin(2.0, 1.0f, 0.0f);
    hist.Begin(3.0, 5.0f, 0.0f);
    hist.Begin(4.0, 5.0f, 0.0f);
    const WindSample mean = hist.Over(2.0);
    EXPECT_NEAR(mean.X, 3.0f, 1e-4f);
    EXPECT_NEAR(mean.Z, 0.0f, 1e-6f);

    const SplitEvent a = ComputeSplitEvent(6138u, 2, FireyEmitterKind::Wood, FireySceneId::Campfire);
    const SplitEvent b = ComputeSplitEvent(6138u, 2, FireyEmitterKind::Wood, FireySceneId::Campfire);
    EXPECT_FLOAT_EQ(a.X, b.X);
    EXPECT_FLOAT_EQ(a.Y, b.Y);
    EXPECT_FLOAT_EQ(a.Z, b.Z);
    EXPECT_FLOAT_EQ(a.TimeSeconds, b.TimeSeconds);
    EXPECT_FLOAT_EQ(a.Strength, b.Strength);

    EXPECT_GT(JetSupplyEnvelope(true, 1.0f), 0.1f);
    EXPECT_GT(JetSupplyEnvelope(false, 1.0f), 0.1f);
}

TEST(FireyJsAudio, AudioParamsScaleWithIntensityDistanceAndPan)
{
    const FireyAudioParams near = ComputeFireyAudioParams(FireyTimbreId::Afterburner, 1.0f, 0.2f, 1.0f, -0.5f, 0.8f);
    const FireyAudioParams far = ComputeFireyAudioParams(FireyTimbreId::Afterburner, 1.0f, 0.2f, 40.0f, -0.5f, 0.8f);
    EXPECT_GT(near.EffectiveGain, far.EffectiveGain);
    EXPECT_GT(near.AirCutoffHz, far.AirCutoffHz);
    EXPECT_GT(near.LeftGain, near.RightGain);

    const FireyAudioParams idle = ComputeFireyAudioParams(FireyTimbreId::Afterburner, 0.2f, 0.0f, 1.0f, 0.0f, 0.8f);
    EXPECT_LT(idle.PitchRateScale, near.PitchRateScale);
}

TEST(FireyJsMesh, AllEmitterKindsProduceValidFiniteMeshes)
{
    static_assert(std::is_trivially_copyable_v<Components::FireyEffect>);

    const FireySceneId samples[] = {
        FireySceneId::Campfire,
        FireySceneId::Candle,
        FireySceneId::Gas,
        FireySceneId::Afterburner,
        FireySceneId::Vacuum,
        FireySceneId::Hall,
        FireySceneId::Lava,
        FireySceneId::Ash,
        FireySceneId::Forge,
    };

    for (FireySceneId id : samples)
    {
        const Components::FireyEffect comp = MakeFireyComponent(id, 4242u);
        const FireyCpuMesh built = BuildFireyMesh(comp);
        ASSERT_NE(built.CpuMesh, nullptr);
        EXPECT_GT(built.CpuMesh->Vertices.size(), 10u);
        EXPECT_GT(built.CpuMesh->Indices.size(), 12u);
        EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u);
        for (const Vertex& v : built.CpuMesh->Vertices)
        {
            EXPECT_TRUE(std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2]));
            EXPECT_TRUE(std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2]));
        }
    }
}

TEST(FireyJsComponent, SanitizeClampsNonFiniteAndOutOfRangeValues)
{
    Components::FireyEffect comp{};
    comp.Scene = 250u;
    comp.Palette = 250u;
    comp.Quality = 250u;
    comp.ThermalMaterial = 250u;
    comp.Width = std::numeric_limits<float>::quiet_NaN();
    comp.Height = -5.0f;
    comp.Intensity = 99.0f;
    comp.AmbientPressure = -2.0f;
    comp.Pan = 4.0f;
    comp.Revision = 0u;
    comp.Sanitize();

    EXPECT_LT(comp.Scene, static_cast<uint8_t>(FireySceneId::Count));
    EXPECT_LT(comp.Palette, static_cast<uint8_t>(FireyPaletteId::Count));
    EXPECT_LT(comp.Quality, static_cast<uint8_t>(FireyQuality::Count));
    EXPECT_LT(comp.ThermalMaterial, static_cast<uint8_t>(FireyThermalMaterial::Count));
    EXPECT_TRUE(std::isfinite(comp.Width));
    EXPECT_GE(comp.Height, 0.02f);
    EXPECT_LE(comp.Intensity, 2.0f);
    EXPECT_GE(comp.AmbientPressure, 0.0f);
    EXPECT_LE(comp.Pan, 1.0f);
    EXPECT_GE(comp.Revision, 1u);
}

TEST(FireyJsExtraction, HeadlessExtractionCachesMeshAndSchemaRoundTrips)
{
    RegisterFireyJsSceneSchemas();
    EXPECT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("FireyEffect"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    const Components::FireyEffect comp = MakeFireyComponent(FireySceneId::Methalox, 9001u);
    world.AddComponentImmediate(entity, comp);

    FireyJsExtractionSystem system(nullptr);
    system.Update(world, 0.016f);

    const uint64_t expectedRev = HashFireyComponent(comp);
    EXPECT_EQ(Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
                  kFireyJsProviderId, world.GetWorldId(), entity),
              expectedRev);

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kFireyJsProviderId, world.GetWorldId(), entity, nullptr);
}

} // namespace
} // namespace GameEngine::FireyJs
