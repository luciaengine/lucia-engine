#include "WeedsCatalog.h"
#include "WeedsComponent.h"
#include "WeedsExtractionSystem.h"
#include "WeedsField.h"
#include "WeedsMeshBuilder.h"
#include "WeedsSceneSchema.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace GameEngine::WeedsJs
{
namespace
{

void ExpectValidMesh(const WeedsFieldCpuMesh& built)
{
    ASSERT_NE(built.CpuMesh, nullptr);
    const Mesh& mesh = *built.CpuMesh;
    EXPECT_FALSE(mesh.Vertices.empty());
    EXPECT_FALSE(mesh.Indices.empty());
    EXPECT_EQ(mesh.Indices.size() % 3u, 0u);
    for (const Vertex& v : mesh.Vertices)
    {
        EXPECT_TRUE(std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2]));
        EXPECT_TRUE(std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2]));
        const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 0.05f);
    }
    const auto vertCount = static_cast<uint32_t>(mesh.Vertices.size());
    for (uint32_t idx : mesh.Indices)
        EXPECT_LT(idx, vertCount);
    EXPECT_GT(built.LocalBounds.halfExtents.x, 0.0f);
    EXPECT_GT(built.LocalBounds.halfExtents.y, 0.0f);
    EXPECT_GT(built.LocalBounds.halfExtents.z, 0.0f);
    EXPECT_GT(built.Metrics.TriangleCount, 0);
}

TEST(WeedsJsTests, CatalogAndVineyardLayoutsMatchUpstream)
{
    EXPECT_GE(GetPlantCatalog().size(), 40u);
    EXPECT_EQ(GetSurfaceCatalog().size(), 6u);
    EXPECT_NE(FindPlantProfile("wheat"), nullptr);
    EXPECT_NE(FindPlantProfile("maize"), nullptr);
    EXPECT_NE(FindPlantProfile("sunflower"), nullptr);
    EXPECT_NE(FindPlantProfile("vineyard"), nullptr);
    EXPECT_NE(FindPlantProfile("poppy"), nullptr);
    EXPECT_EQ(FindPlantProfile("nonexistent_species"), nullptr);

    const VineyardLayoutResult single = ComputeVineyardLayout(VineyardTraining::SingleArch);
    EXPECT_FLOAT_EQ(single.RowSpacing, 2.25f);
    EXPECT_FLOAT_EQ(single.HeadHeight, 0.70f);
    EXPECT_FLOAT_EQ(single.PostHeight, 1.66f);
    EXPECT_EQ(single.VinesPerBay, 3);

    const VineyardLayoutResult dbl = ComputeVineyardLayout(VineyardTraining::DoubleArch);
    EXPECT_FLOAT_EQ(dbl.HeadHeight, 0.54f);
    EXPECT_FLOAT_EQ(dbl.PostHeight, 1.80f);
    EXPECT_GE(dbl.Spacing, 0.80f);

    const VineyardLayoutResult lyre = ComputeVineyardLayout(VineyardTraining::Lyre);
    EXPECT_FLOAT_EQ(lyre.RowSpacing, 3.20f);
    EXPECT_FLOAT_EQ(lyre.HeadHeight, 0.46f);
    EXPECT_GT(lyre.LyreTiltRad, 0.3f);
}

TEST(WeedsJsTests, SeasonalRulesAndDryingMatchUpstream)
{
    const PlantProfile* wheat = FindPlantProfile("wheat");
    const PlantProfile* meadow = FindPlantProfile("meadow");
    ASSERT_NE(wheat, nullptr);
    ASSERT_NE(meadow, nullptr);

    EXPECT_TRUE(IsSpeciesInSeason(*wheat, Season::Peak));
    EXPECT_TRUE(IsSpeciesInSeason(*wheat, Season::Summer));
    EXPECT_FALSE(IsSpeciesInSeason(*wheat, Season::Winter));
    EXPECT_TRUE(IsSpeciesInSeason(*meadow, Season::Winter));

    EXPECT_FLOAT_EQ(SeasonalDrying(Season::Peak), 0.0f);
    EXPECT_FLOAT_EQ(SeasonalDrying(Season::Autumn), 0.58f);
    EXPECT_FLOAT_EQ(SeasonalDrying(Season::Winter), 1.0f);
    EXPECT_FLOAT_EQ(WinterLeafRetention(GetGrassProfile(GrassStyle::Lawn)), 0.88f);
    EXPECT_FLOAT_EQ(WinterFruitRetention("teasel"), 1.0f);
    EXPECT_FLOAT_EQ(WinterFruitRetention("dandelion"), 0.0f);
}

TEST(WeedsJsTests, SeedRngAndCellSeedAreDeterministic)
{
    SeedRng a(713u);
    SeedRng b(713u);
    for (int i = 0; i < 16; ++i)
    {
        const float va = a.Next();
        const float vb = b.Next();
        EXPECT_FLOAT_EQ(va, vb);
        EXPECT_GE(va, 0.0f);
        EXPECT_LT(va, 1.0f);
    }

    EXPECT_EQ(CellSeed(713u, 3, -5), CellSeed(713u, 3, -5));
    EXPECT_NE(CellSeed(713u, 1, 2), CellSeed(713u, -1, -2));
}

TEST(WeedsJsTests, CultivationPatternProducesTramlinesAndStormLodging)
{
    const CultivationParams tram = GetCultivationParams(CultivationStyle::Tramlines);
    const FieldPatternSample wheelSample = SampleFieldPattern(0.86f, 0.0f, 713u, 18.0f, tram);
    const FieldPatternSample openSample = SampleFieldPattern(3.5f, 0.0f, 713u, 18.0f, tram);
    EXPECT_GT(wheelSample.Wheel, 0.8f);
    EXPECT_LT(wheelSample.Density, openSample.Density);

    const CultivationParams storm = GetCultivationParams(CultivationStyle::Storm);
    float maxLodging = 0.0f;
    for (int x = -8; x <= 8; ++x)
    {
        const FieldPatternSample s = SampleFieldPattern(static_cast<float>(x) * 0.9f, 1.5f, 713u, 18.0f, storm);
        maxLodging = std::max(maxLodging, s.Lodging);
    }
    EXPECT_GT(maxLodging, 0.0f);
}

TEST(WeedsJsTests, WindStateAdvancesAndSamplesGustFront)
{
    WindState wind{};
    wind.VelX = 0.0f;
    wind.VelZ = 0.0f;
    wind.Advance(0.25f, 1.5f, -0.5f);
    EXPECT_GT(wind.VelX, 0.5f);
    EXPECT_LT(wind.VelZ, -0.1f);
    EXPECT_GT(wind.OffsetX, 0.0f);

    const float g0 = wind.SampleGust(0.0f, 0.0f);
    const float g1 = wind.SampleGust(2.3f, 1.7f);
    EXPECT_TRUE(std::isfinite(g0));
    EXPECT_TRUE(std::isfinite(g1));
    EXPECT_NE(g0, g1);
}

TEST(WeedsJsTests, AllModesBuildValidMeshes)
{
    const FieldMode modes[] = {
        FieldMode::Grass,
        FieldMode::RowCrop,
        FieldMode::Vineyard,
        FieldMode::Wildflowers,
        FieldMode::TallGrass,
        FieldMode::SurfaceCover,
    };

    for (FieldMode mode : modes)
    {
        Components::WeedsField comp{};
        comp.Mode = static_cast<uint8_t>(mode);
        comp.Extent = 3.5f;
        comp.MaxInstances = 96;
        const WeedsFieldCpuMesh built = BuildWeedsField(comp);
        ExpectValidMesh(built);
        EXPECT_GT(built.Metrics.InstanceCount, 0);
    }
}

TEST(WeedsJsTests, VineyardTrainingModesDifferAndEmitPosts)
{
    Components::WeedsField arch{};
    arch.Mode = static_cast<uint8_t>(FieldMode::Vineyard);
    arch.Training = static_cast<uint8_t>(VineyardTraining::SingleArch);
    arch.Extent = 4.0f;
    arch.MaxInstances = 128;

    Components::WeedsField lyre = arch;
    lyre.Training = static_cast<uint8_t>(VineyardTraining::Lyre);

    const WeedsFieldCpuMesh archMesh = BuildWeedsField(arch);
    const WeedsFieldCpuMesh lyreMesh = BuildWeedsField(lyre);
    ExpectValidMesh(archMesh);
    ExpectValidMesh(lyreMesh);
    EXPECT_GT(archMesh.Metrics.PostCount, 0);
    EXPECT_GT(lyreMesh.Metrics.PostCount, 0);
    EXPECT_NE(archMesh.Revision, lyreMesh.Revision);
    EXPECT_NE(archMesh.Metrics.TriangleCount, lyreMesh.Metrics.TriangleCount);
}

TEST(WeedsJsTests, GrowthCutAndWindAffectOutputGeometryAndHash)
{
    Components::WeedsField full{};
    full.Mode = static_cast<uint8_t>(FieldMode::Grass);
    full.Extent = 3.0f;
    full.MaxInstances = 64;
    full.Growth = 1.0f;
    full.WindTime = 0.0f;

    Components::WeedsField cut = full;
    cut.Growth = 0.0f;
    cut.CutHeight = 0.03f;

    Components::WeedsField gusted = full;
    gusted.WindX = 3.5f;
    gusted.WindTime = 2.4f;

    const WeedsFieldCpuMesh fullMesh = BuildWeedsField(full);
    const WeedsFieldCpuMesh cutMesh = BuildWeedsField(cut);
    const WeedsFieldCpuMesh gustedMesh = BuildWeedsField(gusted);

    EXPECT_GT(fullMesh.LocalBounds.halfExtents.y, cutMesh.LocalBounds.halfExtents.y * 2.0f);
    EXPECT_NE(fullMesh.Revision, cutMesh.Revision);
    EXPECT_NE(fullMesh.Revision, gustedMesh.Revision);
    EXPECT_NE(fullMesh.CpuMesh->Vertices[2].Position[0], gustedMesh.CpuMesh->Vertices[2].Position[0]);
}

TEST(WeedsJsTests, SanitizeClampsInvalidValues)
{
    Components::WeedsField c{};
    c.Mode = 99u;
    c.GrassStyle = 99u;
    c.Training = 99u;
    c.Season = 99u;
    c.Cultivation = 99u;
    c.SurfaceKind = 99u;
    c.SpeciesIndex = 9999;
    c.MaxInstances = -5;
    c.Extent = std::numeric_limits<float>::quiet_NaN();
    c.Growth = 5.0f;
    c.Wetness = -2.0f;

    SanitizeWeedsField(c);
    EXPECT_LT(c.Mode, static_cast<uint8_t>(FieldMode::Count));
    EXPECT_LT(c.GrassStyle, static_cast<uint8_t>(GrassStyle::Count));
    EXPECT_LT(c.Training, static_cast<uint8_t>(VineyardTraining::Count));
    EXPECT_LT(c.Season, static_cast<uint8_t>(Season::Count));
    EXPECT_LT(c.Cultivation, static_cast<uint8_t>(CultivationStyle::Count));
    EXPECT_LT(c.SurfaceKind, static_cast<uint8_t>(SurfaceKind::Count));
    EXPECT_LT(c.SpeciesIndex, GetCropCatalogCount());
    EXPECT_GE(c.MaxInstances, 8);
    EXPECT_TRUE(std::isfinite(c.Extent));
    EXPECT_FLOAT_EQ(c.Growth, 1.0f);
    EXPECT_FLOAT_EQ(c.Wetness, 0.0f);
}

TEST(WeedsJsTests, SceneSchemaRoundTripsComponent)
{
    RegisterWeedsSceneSchemas();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("WeedsField");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::WeedsField authored{};
    authored.Seed = 1234u;
    authored.Mode = static_cast<uint8_t>(FieldMode::Vineyard);
    authored.Training = static_cast<uint8_t>(VineyardTraining::Lyre);
    authored.Season = static_cast<uint8_t>(Season::Autumn);
    authored.Extent = 6.5f;
    authored.Growth = 0.75f;
    authored.Maturity = 0.85f;
    authored.WindX = 2.25f;
    authored.CastsShadows = 0u;
    authored.Revision = 4u;
    world.AddComponentImmediate(entity, authored);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle target = world.CreateEntity();
    Scene::SceneReadContext readCtx{};
    std::string error;
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(dot + 1u, eq - (dot + 1u));
        const std::string val = line.substr(eq + 3u);
        EXPECT_TRUE(schema->ApplyProperty(world, target, readCtx, prop, val, &error)) << error;
    }

    const auto* restored = world.GetComponent<Components::WeedsField>(target);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->Seed, authored.Seed);
    EXPECT_EQ(restored->Mode, authored.Mode);
    EXPECT_EQ(restored->Training, authored.Training);
    EXPECT_EQ(restored->Season, authored.Season);
    EXPECT_FLOAT_EQ(restored->Extent, authored.Extent);
    EXPECT_FLOAT_EQ(restored->Growth, authored.Growth);
    EXPECT_FLOAT_EQ(restored->Maturity, authored.Maturity);
    EXPECT_FLOAT_EQ(restored->WindX, authored.WindX);
    EXPECT_EQ(restored->CastsShadows, authored.CastsShadows);
    EXPECT_EQ(restored->Revision, authored.Revision);
}

TEST(WeedsJsTests, ExtractionSystemBuildsCachesAndCleansUpHeadless)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::Transform tf{};
    tf.Position = Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(1.0f, 0.0f, -2.0f));
    world.AddComponentImmediate(entity, tf);

    Components::WeedsField field{};
    field.Mode = static_cast<uint8_t>(FieldMode::Wildflowers);
    field.Extent = 3.0f;
    field.MaxInstances = 64;
    world.AddComponentImmediate(entity, field);

    WeedsExtractionSystem sys(nullptr);
    sys.Update(world, 0.016f);
    world.ProcessCommands();

    const uint64_t rev = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kWeedsProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev, 0u);
    EXPECT_TRUE(world.HasComponent<Components::LocalBounds>(entity));

    world.RemoveComponentImmediate<Components::WeedsField>(entity);
    sys.Update(world, 0.016f);
    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kWeedsProviderId, world.GetWorldId(), entity, nullptr);
}

} // namespace
} // namespace GameEngine::WeedsJs
