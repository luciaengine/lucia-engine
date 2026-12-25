#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/LodAssetSettings.h"
#include "Assets/MeshLODGenerator.h"
#include "Assets/Packages/PackageCodeDiscovery.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeNativeBackend.h"
#include "ProcThreeTreeGlbExporter.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeRuntimeMaterials.h"
#include "ProcThreeTreeSceneSchema.h"
#include "ProcThreeTreeService.h"
#include "ProcThreeTreeThumbnails.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

using namespace GameEngine;
using namespace GameEngine::ProcThreeTree;

namespace
{

class ProcThreeTreeTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        std::string err;
        ASSERT_TRUE(ProcThreeTreeRuntime::Get().EnsureInitialized(err)) << err;
    }
};

} // namespace

TEST_F(ProcThreeTreeTest, LoadsBundleAndReportsFullCatalog)
{
    std::string err;
    const std::string version = ProcThreeTreeRuntime::Get().GetVersion(err);
    ASSERT_TRUE(err.empty()) << err;
    EXPECT_EQ(version, "2.26.0");

    CatalogMeta meta{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetCatalogMeta(meta, err)) << err;
    EXPECT_GE(meta.Total, 2237u);
    EXPECT_FALSE(meta.Kinds.empty());
    EXPECT_GT(meta.Collections.size(), 20u);
    EXPECT_FALSE(meta.HangingPlants.empty());
    EXPECT_FALSE(meta.GrassPresets.empty());
    EXPECT_FALSE(meta.ShaderPresets.empty());

    CatalogFilterQuery q{};
    q.Search = "English Oak";
    q.Limit = 10;
    CatalogFilterResult res{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().FilterCatalog(q, res, err)) << err;
    ASSERT_GE(res.Total, 1u);
    EXPECT_EQ(res.Items[0].Name, "English Oak");
}

TEST_F(ProcThreeTreeTest, BuildsInspectorDescriptorForMultipleAssetKinds)
{
    std::string err;
    InspectorDescriptor oak{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetInspectorDescriptor(
        R"({"species":"English Oak","seed":334})", oak, err)) << err;
    EXPECT_EQ(oak.Species, "English Oak");
    ASSERT_EQ(oak.Tabs.size(), 4u);
    EXPECT_GE(oak.Tabs[0].Sections.size(), 4u);
    EXPECT_GE(oak.Tabs[1].Sections.size(), 2u);

    CatalogFilterQuery rq{};
    rq.Kind = "rock";
    rq.Limit = 1;
    CatalogFilterResult rocks{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().FilterCatalog(rq, rocks, err)) << err;
    ASSERT_EQ(rocks.Items.size(), 1u);

    InspectorDescriptor rockDesc{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetInspectorDescriptor(
        "{\"species\":\"" + rocks.Items[0].Name + "\"}", rockDesc, err)) << err;
    EXPECT_TRUE(rockDesc.IsRock);
    EXPECT_EQ(rockDesc.Tabs.size(), 4u);
}

TEST_F(ProcThreeTreeTest, GeneratesLeftHandedGeometryMapsLODsAndColliders)
{
    std::string err;
    GenerationOptions opts{};
    opts.GenerateLODs = true;
    opts.GenerateColliders = true;
    opts.GenerateMaps = true;

    GeneratedAsset asset{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced"})",
        opts, asset, err)) << err;

    EXPECT_GT(asset.Wood.Vertices.size(), 0u);
    EXPECT_GT(asset.Wood.Indices.size(), 0u);
    EXPECT_GT(asset.Foliage.Vertices.size(), 0u);
    EXPECT_GT(asset.Foliage.Indices.size(), 0u);
    EXPECT_EQ(asset.Combined.Vertices.size(),
              asset.Wood.Vertices.size() + asset.Foliage.Vertices.size());
    EXPECT_TRUE(asset.BarkMaps.HasData());
    EXPECT_TRUE(asset.LeafMaps.HasData());
    EXPECT_GT(asset.LeafMaps.Albedo.Mips.size(), 1u);
    EXPECT_GT(asset.Colliders.size(), 0u);
    EXPECT_GT(asset.Stats.TotalTriangles, 100u);
    EXPECT_GT(asset.Bounds.halfExtents.y, 0.5f);
    EXPECT_FLOAT_EQ(asset.MatParams.LeafOpacity, 1.0f);
}

TEST_F(ProcThreeTreeTest, DescribesTreeFromEnglishPrompt)
{
    std::string err;
    DescribeResult res{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().DescribeTree(
        "A 12 m English Oak with Silver Birch bark, seed 42", res, err)) << err;
    EXPECT_FALSE(res.RecipeJson.empty());
    EXPECT_NE(res.RecipeJson.find("\"seed\":42"), std::string::npos);
    EXPECT_NE(res.RecipeJson.find("\"barkType\":\"paper\""), std::string::npos);
}

TEST_F(ProcThreeTreeTest, GeneratesHangingPlantGrassTileForestPlanAndExports)
{
    std::string err;

    HangingPlantAsset hang{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateHangingPlant(
        R"({"species":"English Ivy","width":4,"height":3,"radius":1.0})", hang, err)) << err;
    EXPECT_GT(hang.Foliage.Vertices.size(), 0u);
    EXPECT_TRUE(hang.LeafMaps.HasData());

    GrassTileAsset grass{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateGrassTile(
        R"({"preset":"meadow","size":2,"mapSize":64})", grass, err)) << err;
    EXPECT_GT(grass.Ground.Vertices.size(), 0u);
    EXPECT_GT(grass.Foliage.Vertices.size(), 0u);
    EXPECT_TRUE(grass.GroundMaps.HasData());

    ForestPlanResult plan{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().PlanForest(
        R"({"seed":734,"count":12,"speciesLimit":3})", plan, err)) << err;
    EXPECT_GT(plan.Placements.size(), 0u);

    std::vector<ShaderPresetInfo> presets;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetShaderPresets(presets, err)) << err;
    EXPECT_GT(presets.size(), 0u);

    ExportResult obj{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().ExportAsset(
        R"({"species":"English Oak","resolution":128,"detail":"balanced"})", "obj", "{}", obj, err)) << err;
    EXPECT_NE(obj.Text.find("o Wood"), std::string::npos);
    EXPECT_NE(obj.Mtl.find("newmtl bark"), std::string::npos);

    ExportResult ply{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().ExportAsset(
        R"({"species":"English Oak","resolution":128,"detail":"balanced"})", "ply", "{}", ply, err)) << err;
    EXPECT_EQ(ply.Text.rfind("ply\n", 0), 0u);

    ExportResult stl{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().ExportAsset(
        R"({"species":"English Oak","resolution":128,"detail":"balanced"})", "stl", "{}", stl, err)) << err;
    EXPECT_EQ(stl.Text.rfind("solid TreeGen", 0), 0u);
}

TEST(ProcThreeTreeComponentTest, DataStoreAndSceneSchemaRoundTrip)
{
    RegisterProcThreeTreeSceneSchemas();
    ECS::World world;
    ECS::EntityHandle e = world.CreateEntity();

    Components::ProcThreeTree comp{};
    SetRecipeJson(comp, R"({"species":"Red Maple","seed":87,"height":9})");
    comp.WindStrength = 1.25f;
    comp.GenerateLODs = true;
    comp.LodProfile = Components::ProcThreeTreeLodProfile::Mobile;
    world.AddComponentImmediate(e, comp);

    const auto* stored = world.GetComponent<Components::ProcThreeTree>(e);
    ASSERT_NE(stored, nullptr);
    EXPECT_EQ(GetSpecies(*stored), "Red Maple");
    EXPECT_FLOAT_EQ(stored->WindStrength, 1.25f);
    EXPECT_TRUE(stored->GenerateLODs);
    EXPECT_EQ(stored->LodProfile, Components::ProcThreeTreeLodProfile::Mobile);

    const auto* schema = Scene::SceneSchemaRegistry::Find("ProcThreeTree");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    const Scene::SceneWriteContext wctx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, e, wctx, lines);
    EXPECT_FALSE(lines.empty());

    const auto woodDoc = MakeWoodRuntimeMaterialShape();
    const auto foliageDoc = MakeFoliageRuntimeMaterialShape();
    const auto woodWind = woodDoc.properties.find("useSceneWindVolumes");
    const auto foliageWind = foliageDoc.properties.find("useSceneWindVolumes");
    ASSERT_NE(woodWind, woodDoc.properties.end());
    ASSERT_NE(foliageWind, foliageDoc.properties.end());
    EXPECT_FLOAT_EQ(std::get<float>(woodWind->second), 1.0f);
    EXPECT_FLOAT_EQ(std::get<float>(foliageWind->second), 1.0f);
}

TEST(ProcThreeTreeNativeTest, NativeFastPathGeneratesTreeWithPbrMips)
{
    EXPECT_GE(NativeSpeciesCount(), 2137u);
    EXPECT_TRUE(IsNativeSpecies("English Oak"));

    GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = true;
    opts.ColliderMode = "trunk";
    opts.GenerateMaps = true;

    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced"})",
        opts, asset, err)) << err;

    EXPECT_EQ(asset.Backend, "native-cpp23");
    EXPECT_TRUE(asset.PbrFinished);
    EXPECT_GT(asset.Wood.Vertices.size(), 0u);
    EXPECT_GT(asset.Wood.Indices.size(), 0u);
    EXPECT_GT(asset.Foliage.Vertices.size(), 0u);
    EXPECT_GT(asset.Foliage.Indices.size(), 0u);
    EXPECT_EQ(asset.Combined.Vertices.size(),
              asset.Wood.Vertices.size() + asset.Foliage.Vertices.size());
    EXPECT_TRUE(asset.BarkMaps.HasData());
    EXPECT_TRUE(asset.LeafMaps.HasData());
    ASSERT_FALSE(asset.BarkMaps.Albedo.Mips.empty());
    EXPECT_EQ(asset.BarkMaps.Albedo.Mips.back().Width, 1u);
    EXPECT_EQ(asset.BarkMaps.Albedo.Mips.back().Height, 1u);
    ASSERT_FALSE(asset.LeafMaps.Albedo.Mips.empty());
    EXPECT_EQ(asset.LeafMaps.Albedo.Mips.back().Width, 1u);
    EXPECT_EQ(asset.LeafMaps.Albedo.Mips.back().Height, 1u);
    EXPECT_FALSE(asset.LeafMaps.Scatter.Mips.empty());
    EXPECT_GT(asset.Colliders.size(), 0u);
    EXPECT_GT(asset.Bounds.halfExtents.y, 0.5f);
    EXPECT_FLOAT_EQ(asset.MatParams.LeafOpacity, 1.0f);
}

TEST(ProcThreeTreeNativeTest, GenerateLodsPopulatesMeshExtraLods)
{
    GenerationOptions opts{};
    opts.GenerateLODs = true;
    opts.LodProfile = "balanced";
    opts.GenerateColliders = true;
    opts.GenerateMaps = false;

    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced"})",
        opts, asset, err)) << err;

    EXPECT_EQ(asset.Backend, "native-cpp23");
    EXPECT_FALSE(asset.Wood.ExtraLODs.empty());
    EXPECT_FALSE(asset.Foliage.ExtraLODs.empty());
    EXPECT_GT(asset.Stats.LodCount, 1u);
}

TEST(ProcThreeTreeComponentTest, PackageDiscoverySeparatesRuntimeAndEditorRoots)
{
    const std::filesystem::path pkgRoot =
        std::filesystem::path(GE_PROCTHREETREE_SOURCE_ROOT) / "Packages" / "procthreetree";
    const auto modules = DiscoverPackageCodeModules(pkgRoot, "procthreetree");
    bool foundRuntime = false;
    bool foundEditor = false;
    for (const auto& m : modules)
    {
        if (m.Kind == PackageModuleRecord::ModuleKind::Runtime)
            foundRuntime = true;
        if (m.Kind == PackageModuleRecord::ModuleKind::Editor)
            foundEditor = true;
    }
    EXPECT_TRUE(foundRuntime);
    EXPECT_TRUE(foundEditor);
}

TEST_F(ProcThreeTreeTest, JsFallbackHandlesStudioFeaturesAndAppliesPbr)
{
    GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = true;
    opts.GenerateMaps = true;

    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced","growth":{"age":25,"sunlight":85,"water":24}})",
        opts, asset, err)) << err;

    EXPECT_EQ(asset.Backend, "js-studio");
    EXPECT_TRUE(asset.PbrFinished);
    EXPECT_GT(asset.Wood.Vertices.size(), 0u);
    EXPECT_GT(asset.Foliage.Vertices.size(), 0u);
    EXPECT_TRUE(asset.BarkMaps.HasData());
    EXPECT_TRUE(asset.LeafMaps.HasData());
    EXPECT_FALSE(asset.LeafMaps.Scatter.Mips.empty());
}

TEST(ProcThreeTreeNativeTest, NativeFastPathGeneratesGrassTileWithPbrSoil)
{
    GrassTileAsset grass{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateGrassTile(
        R"({"preset":"meadow","size":2,"mapSize":64})", grass, err)) << err;
    EXPECT_GT(grass.Ground.Vertices.size(), 0u);
    EXPECT_GT(grass.Foliage.Vertices.size(), 0u);
    EXPECT_TRUE(grass.GroundMaps.HasData());
    EXPECT_FALSE(grass.GroundMaps.Scatter.Mips.empty());
    EXPECT_EQ(grass.GroundMaps.Albedo.Mips.back().Width, 1u);
}

TEST(ProcThreeTreeNativeTest, NativeWebHelpersCoverCatalogInspectorForestAndExports)
{
    CatalogMeta meta{};
    ASSERT_TRUE(GetNativeCatalogMeta(meta));
    EXPECT_GE(meta.Total, 1837u);
    EXPECT_FALSE(meta.Kinds.empty());
    EXPECT_EQ(meta.GrassPresets.size(), 9u);

    CatalogFilterQuery q{};
    q.Search = "English Oak";
    q.Limit = 5;
    CatalogFilterResult res{};
    ASSERT_TRUE(FilterNativeCatalog(q, res));
    ASSERT_GE(res.Total, 1u);
    EXPECT_EQ(res.Items[0].Name, "English Oak");

    std::string err;
    std::string defaultsJson;
    ASSERT_TRUE(GetNativeRecipeDefaults("English Oak", R"({"seed":42,"height":12})", defaultsJson, err)) << err;
    EXPECT_NE(defaultsJson.find("\"seed\":42"), std::string::npos);

    InspectorDescriptor desc{};
    ASSERT_TRUE(GetNativeInspectorDescriptor(defaultsJson, desc, err)) << err;
    EXPECT_EQ(desc.Species, "English Oak");
    ASSERT_EQ(desc.Tabs.size(), 4u);
    EXPECT_GE(desc.Tabs[0].Sections.size(), 4u);

    ForestPlanResult plan{};
    ASSERT_TRUE(PlanNativeForest(R"({"seed":734,"count":8,"speciesLimit":2})", plan, err)) << err;
    EXPECT_EQ(plan.Placements.size(), 8u);

    ExportResult jsonExp{};
    ASSERT_TRUE(ExportNativeAsset(R"({"species":"English Oak","seed":42})", "json", "{}", jsonExp, err)) << err;
    EXPECT_NE(jsonExp.Text.find("English Oak"), std::string::npos);

    ExportResult objExp{};
    ASSERT_TRUE(ExportNativeAsset(R"({"species":"English Oak","resolution":128})", "obj", "{}", objExp, err)) << err;
    EXPECT_NE(objExp.Text.find("o Wood"), std::string::npos);
    EXPECT_NE(objExp.Mtl.find("newmtl bark"), std::string::npos);

    ExportResult plyExp{};
    ASSERT_TRUE(ExportNativeAsset(R"({"species":"English Oak","resolution":128})", "ply", "{}", plyExp, err)) << err;
    EXPECT_EQ(plyExp.Text.rfind("ply\n", 0), 0u);

    ExportResult stlExp{};
    ASSERT_TRUE(ExportNativeAsset(R"({"species":"English Oak","resolution":128})", "stl", "{}", stlExp, err)) << err;
    EXPECT_EQ(stlExp.Text.rfind("solid TreeGen", 0), 0u);
}

namespace
{

class ProcThreeTreeServiceTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ProcThreeTreeService::Get().Shutdown();
        ProcThreeTreeService::Get().Initialize(nullptr);
    }

    void TearDown() override
    {
        ProcThreeTreeService::Get().Shutdown();
    }
};

} // namespace

TEST_F(ProcThreeTreeServiceTest, ReacquiringReleasedVariantWithinGraceWindowSkipsRebuild)
{
    auto& service = ProcThreeTreeService::Get();
    const std::string recipe = R"({"species":"English Oak","seed":334,"resolution":64,"detail":"balanced"})";
    Components::ProcThreeTree comp{};
    comp.GenerateColliders = false;
    const uint64_t hash = ComputeVariantHash(comp, recipe);

    const ProcThreeTreeVariant first = service.AcquireVariant(hash, comp, recipe);
    EXPECT_EQ(first.Hash, hash);
    auto stats = service.GetCacheStats();
    EXPECT_EQ(stats.BuildCount, 1u);
    EXPECT_EQ(stats.CachedVariants, 1u);
    EXPECT_EQ(stats.IdleVariants, 0u);

    service.ReleaseVariant(hash);
    stats = service.GetCacheStats();
    EXPECT_EQ(stats.CachedVariants, 1u);
    EXPECT_EQ(stats.IdleVariants, 1u);

    service.SweepUnusedVariants();
    stats = service.GetCacheStats();
    EXPECT_EQ(stats.CachedVariants, 1u);
    EXPECT_EQ(stats.IdleVariants, 1u);

    const ProcThreeTreeVariant reacquired = service.AcquireVariant(hash, comp, recipe);
    EXPECT_EQ(reacquired.Slot, first.Slot);
    stats = service.GetCacheStats();
    EXPECT_EQ(stats.BuildCount, 1u);
    EXPECT_EQ(stats.CachedVariants, 1u);
    EXPECT_EQ(stats.IdleVariants, 0u);

    service.ReleaseVariant(hash);
    for (uint64_t i = 0; i < ProcThreeTreeService::kZeroRefGraceSweeps; ++i)
        service.SweepUnusedVariants();
    stats = service.GetCacheStats();
    EXPECT_EQ(stats.CachedVariants, 0u);
    EXPECT_EQ(stats.IdleVariants, 0u);
}

TEST_F(ProcThreeTreeServiceTest, ReleaseForEntityRetainsVariantAcrossImmediateReacquire)
{
    auto& service = ProcThreeTreeService::Get();
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    const std::string recipe = R"({"species":"English Oak","seed":334,"resolution":64,"detail":"balanced"})";
    Components::ProcThreeTree comp{};
    comp.GenerateColliders = false;
    const uint64_t hash = ComputeVariantHash(comp, recipe);

    const ProcThreeTreeVariant first = service.AcquireVariant(hash, comp, recipe);
    ProcThreeTreeRuntimeState state{};
    state.VariantHash = hash;
    state.MeshGuid = first.MeshKey;
    service.StoreRuntime(world.GetWorldId(), entity, state);

    service.ReleaseForEntity(world.GetWorldId(), entity, comp);
    EXPECT_FALSE(service.FindRuntime(world.GetWorldId(), entity).has_value());
    auto stats = service.GetCacheStats();
    EXPECT_EQ(stats.CachedVariants, 1u);
    EXPECT_EQ(stats.IdleVariants, 1u);

    const ProcThreeTreeVariant reacquired = service.AcquireVariant(hash, comp, recipe);
    EXPECT_EQ(reacquired.Slot, first.Slot);
    stats = service.GetCacheStats();
    EXPECT_EQ(stats.BuildCount, 1u);
    EXPECT_EQ(stats.CachedVariants, 1u);
    EXPECT_EQ(stats.IdleVariants, 0u);
}

TEST_F(ProcThreeTreeTest, CutWoodSplitPopulatesCutWoodMeshAndMaps)
{
    GenerationOptions opts{};
    opts.GenerateMaps = true;
    opts.GenerateColliders = false;
    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced","cutHeight":2.5})",
        opts, asset, err)) << err;
    EXPECT_EQ(asset.Backend, "js-studio");
    EXPECT_TRUE(asset.MatParams.HasCutWood);
    EXPECT_TRUE(asset.CutMaps.HasData());
    EXPECT_FALSE(asset.CutWood.Vertices.empty());
    EXPECT_FALSE(asset.CutWood.Indices.empty());
    EXPECT_GT(asset.Combined.Indices.size(), asset.Wood.Indices.size() + asset.Foliage.Indices.size());
}

TEST_F(ProcThreeTreeTest, BranchCollidersProduceMultipleCapsules)
{
    GenerationOptions opts{};
    opts.GenerateMaps = false;
    opts.GenerateColliders = true;
    opts.ColliderMode = "branches";
    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced"})",
        opts, asset, err)) << err;
    EXPECT_GT(asset.Colliders.size(), 1u);

    Components::ProcThreeTree trunkComp{};
    trunkComp.ColliderMode = Components::ProcThreeTreeColliderMode::Trunk;
    Components::ProcThreeTree branchComp = trunkComp;
    branchComp.ColliderMode = Components::ProcThreeTreeColliderMode::Branches;
    EXPECT_NE(ComputeVariantHash(trunkComp, "{}"), ComputeVariantHash(branchComp, "{}"));
}

TEST_F(ProcThreeTreeTest, GenerateAssetSupportsLiveGrassTileAndHangingPlant)
{
    GenerationOptions opts{};
    opts.GenerateMaps = true;
    opts.GenerateColliders = false;

    GeneratedAsset grass{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"asset":"grassTile","preset":"meadow","size":2.0,"density":12,"seed":7})",
        opts, grass, err)) << err;
    EXPECT_EQ(grass.Kind, "grassTile");
    EXPECT_FALSE(grass.Wood.Vertices.empty());
    EXPECT_FALSE(grass.Foliage.Vertices.empty());
    EXPECT_TRUE(grass.BarkMaps.HasData());
    EXPECT_TRUE(grass.LeafMaps.HasData());
    EXPECT_TRUE(grass.MatParams.HasVertexColorsFoliage);

    InspectorDescriptor grassDesc{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetInspectorDescriptor(
        R"({"asset":"grassTile","preset":"meadow","size":2.0,"density":12,"seed":7})",
        grassDesc, err)) << err;
    EXPECT_EQ(grassDesc.Kind, "grassTile");
    ASSERT_FALSE(grassDesc.Tabs.empty());

    GeneratedAsset hang{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"asset":"hangingPlant","species":"English Ivy","width":2.0,"height":2.0,"seed":11})",
        opts, hang, err)) << err;
    EXPECT_EQ(hang.Kind, "hangingPlant");
    EXPECT_FALSE(hang.Foliage.Vertices.empty());
    EXPECT_TRUE(hang.LeafMaps.HasData());

    InspectorDescriptor hangDesc{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetInspectorDescriptor(
        R"({"asset":"hangingPlant","species":"English Ivy","width":2.0,"height":2.0,"seed":11})",
        hangDesc, err)) << err;
    EXPECT_EQ(hangDesc.Kind, "hangingPlant");
    ASSERT_FALSE(hangDesc.Tabs.empty());
}

TEST_F(ProcThreeTreeTest, UnlitShaderPresetSetsMaterialUnlitParam)
{
    const MaterialDocument woodDoc = MakeWoodRuntimeMaterialShape();
    const MaterialDocument leafDoc = MakeFoliageRuntimeMaterialShape();
    EXPECT_TRUE(woodDoc.properties.find("unlit") != woodDoc.properties.end());
    EXPECT_TRUE(woodDoc.properties.find("mineralClarity") != woodDoc.properties.end());
    EXPECT_TRUE(woodDoc.properties.find("mineralPages") != woodDoc.properties.end());
    EXPECT_TRUE(woodDoc.properties.find("mineralFacets") != woodDoc.properties.end());
    EXPECT_TRUE(leafDoc.properties.find("unlit") != leafDoc.properties.end());

    GenerationOptions opts{};
    opts.GenerateMaps = false;
    opts.GenerateColliders = false;
    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":128,"detail":"balanced","shader":{"version":1,"output":{"unlit":true}}})",
        opts, asset, err)) << err;
    EXPECT_TRUE(asset.MatParams.Unlit);
}

TEST_F(ProcThreeTreeTest, MineralAndNativeCutWoodAndCrossedCardWind)
{
    std::string err;
    GenerationOptions opts{};
    opts.GenerateMaps = true;
    opts.GenerateColliders = false;

    GeneratedAsset crystal{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"Purple Fluorite","resolution":128})", opts, crystal, err)) << err;
    EXPECT_TRUE(crystal.MatParams.IsMineral);
    EXPECT_GT(crystal.MatParams.MineralClarity, 0.0f);
    EXPECT_FLOAT_EQ(crystal.MatParams.BarkDepth, 0.0f);
    EXPECT_FALSE(crystal.Wood.Vertices.empty());
    EXPECT_TRUE(crystal.BarkMaps.HasData());

    GeneratedAsset cutNative{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","habit":"pollarded","seed":334,"resolution":128,"detail":"balanced"})",
        opts, cutNative, err)) << err;
    EXPECT_EQ(cutNative.Backend, "native-cpp23");
    EXPECT_TRUE(cutNative.MatParams.HasCutWood);
    EXPECT_FALSE(cutNative.CutWood.Vertices.empty());
    EXPECT_TRUE(cutNative.CutMaps.HasData());
    EXPECT_EQ(cutNative.Combined.Indices.size(),
              cutNative.Wood.Indices.size() + cutNative.CutWood.Indices.size() + cutNative.Foliage.Indices.size());

    GeneratedAsset card{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"Meadow Fescue","planes":"cross","resolution":128,"detail":"balanced"})",
        opts, card, err)) << err;
    EXPECT_TRUE(card.MatParams.DisableLeafFlutter);
}

TEST_F(ProcThreeTreeTest, NativeNoJsParityCoversForestCatalogInspectorAndExport)
{
    CatalogMeta meta{};
    ASSERT_TRUE(GetNativeCatalogMeta(meta));
    EXPECT_GE(meta.Total, 1800u);
    EXPECT_FALSE(meta.Kinds.empty());

    InspectorDescriptor desc{};
    std::string err;
    ASSERT_TRUE(GetNativeInspectorDescriptor(R"({"species":"English Oak","seed":42})", desc, err)) << err;
    EXPECT_EQ(desc.Species, "English Oak");
    EXPECT_FALSE(desc.Tabs.empty());

    ForestPlanResult plan{};
    ASSERT_TRUE(PlanNativeForest(
        R"({"seed":123,"count":6,"speciesLimit":3,"spacing":1.2})", plan, err)) << err;
    EXPECT_EQ(plan.Placements.size(), 6u);

    ExportResult exported{};
    ASSERT_TRUE(ExportNativeAsset(
        R"({"species":"English Oak","seed":42,"resolution":128,"detail":"balanced"})",
        "obj", "{}", exported, err)) << err;
    EXPECT_FALSE(exported.Text.empty());
    EXPECT_NE(exported.Text.find("v "), std::string::npos);
}

namespace
{

bool ReadPngDimensions(const std::filesystem::path& path, uint32_t& outWidth, uint32_t& outHeight)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
        return false;
    unsigned char hdr[24]{};
    in.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (in.gcount() != static_cast<std::streamsize>(sizeof(hdr)))
        return false;
    const unsigned char sig[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    for (size_t i = 0; i < 8; ++i)
    {
        if (hdr[i] != sig[i])
            return false;
    }
    if (hdr[12] != 'I' || hdr[13] != 'H' || hdr[14] != 'D' || hdr[15] != 'R')
        return false;
    outWidth = (uint32_t(hdr[16]) << 24) | (uint32_t(hdr[17]) << 16) | (uint32_t(hdr[18]) << 8) | uint32_t(hdr[19]);
    outHeight = (uint32_t(hdr[20]) << 24) | (uint32_t(hdr[21]) << 16) | (uint32_t(hdr[22]) << 8) | uint32_t(hdr[23]);
    return true;
}

std::string ReadAllText(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

TEST_F(ProcThreeTreeTest, CatalogThumbnailSlotMappingAndAtlasFiles)
{
    EXPECT_FALSE(TryResolveCatalogThumbSlot(-1).has_value());
    EXPECT_FALSE(TryResolveCatalogThumbSlot(kCatalogThumbCatalogCount).has_value());

    const auto slot0 = TryResolveCatalogThumbSlot(0);
    ASSERT_TRUE(slot0.has_value());
    EXPECT_EQ(slot0->Page, 0);
    EXPECT_EQ(slot0->Col, 0);
    EXPECT_EQ(slot0->Row, 0);
    EXPECT_FLOAT_EQ(slot0->PosXPercent, 0.0f);
    EXPECT_FLOAT_EQ(slot0->PosYPercent, 0.0f);
    EXPECT_EQ(slot0->AtlasClass, "ptt-catalog-atlas-0");

    const auto slot23 = TryResolveCatalogThumbSlot(23);
    ASSERT_TRUE(slot23.has_value());
    EXPECT_EQ(slot23->Page, 0);
    EXPECT_EQ(slot23->Col, 23);
    EXPECT_EQ(slot23->Row, 0);
    EXPECT_FLOAT_EQ(slot23->PosXPercent, 100.0f);
    EXPECT_FLOAT_EQ(slot23->PosYPercent, 0.0f);

    const auto slot24 = TryResolveCatalogThumbSlot(24);
    ASSERT_TRUE(slot24.has_value());
    EXPECT_EQ(slot24->Page, 0);
    EXPECT_EQ(slot24->Col, 0);
    EXPECT_EQ(slot24->Row, 1);

    const auto slot575 = TryResolveCatalogThumbSlot(575);
    ASSERT_TRUE(slot575.has_value());
    EXPECT_EQ(slot575->Page, 0);
    EXPECT_EQ(slot575->Col, 23);
    EXPECT_EQ(slot575->Row, 23);
    EXPECT_FLOAT_EQ(slot575->PosXPercent, 100.0f);
    EXPECT_FLOAT_EQ(slot575->PosYPercent, 100.0f);

    const auto slot576 = TryResolveCatalogThumbSlot(576);
    ASSERT_TRUE(slot576.has_value());
    EXPECT_EQ(slot576->Page, 1);
    EXPECT_EQ(slot576->AtlasClass, "ptt-catalog-atlas-1");

    const auto slot2236 = TryResolveCatalogThumbSlot(2236);
    ASSERT_TRUE(slot2236.has_value());
    EXPECT_EQ(slot2236->Page, 3);
    EXPECT_EQ(slot2236->AtlasClass, "ptt-catalog-atlas-3");
    EXPECT_FALSE(TryResolveCatalogThumbSlot(2237).has_value());

    const auto last = TryResolveCatalogThumbSlot(kCatalogThumbCatalogCount - 1);
    ASSERT_TRUE(last.has_value());
    EXPECT_EQ(last->Page, 3);
    EXPECT_EQ(last->AtlasClass, "ptt-catalog-atlas-3");

    const std::filesystem::path pkgAssets =
        std::filesystem::path(GE_PROCTHREETREE_SOURCE_ROOT) / "Packages" / "procthreetree" / "Assets";
    const std::string manifest = ReadAllText(pkgAssets / ".assetmanifest");
    const std::string chromeCss = ReadAllText(pkgAssets / "Editor" / "UI" / "ProcThreeTreeEditorChrome.css");

    for (int32_t page = 0; page < kCatalogThumbAtlasPageCount; ++page)
    {
        const std::string fileName = "catalog_thumbs_" + std::to_string(page) + ".png";
        const std::filesystem::path atlasPath = pkgAssets / "Editor" / "UI" / "Thumbnails" / fileName;
        uint32_t w = 0, h = 0;
        ASSERT_TRUE(ReadPngDimensions(atlasPath, w, h)) << atlasPath.string();
        EXPECT_EQ(w, static_cast<uint32_t>(kCatalogThumbAtlasSizePx));
        EXPECT_EQ(h, static_cast<uint32_t>(kCatalogThumbAtlasSizePx));
        EXPECT_NE(manifest.find("editor/ui/thumbnails/" + fileName), std::string::npos);
        EXPECT_NE(chromeCss.find("." + std::string(kCatalogThumbAtlasClasses[static_cast<size_t>(page)])),
                  std::string::npos);
    }
}

TEST_F(ProcThreeTreeTest, PresetThumbnailsHaveCssFilesAndManifestEntries)
{
    std::string err;
    CatalogMeta meta{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetCatalogMeta(meta, err)) << err;
    std::vector<ShaderPresetInfo> shaders;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetShaderPresets(shaders, err)) << err;

    const std::filesystem::path pkgAssets =
        std::filesystem::path(GE_PROCTHREETREE_SOURCE_ROOT) / "Packages" / "procthreetree" / "Assets";
    const std::string manifest = ReadAllText(pkgAssets / ".assetmanifest");
    const std::string chromeCss = ReadAllText(pkgAssets / "Editor" / "UI" / "ProcThreeTreeEditorChrome.css");
    EXPECT_EQ(chromeCss.find("option-picture--"), std::string::npos);

    auto verifyVisual = [&](const PresetVisualInfo* visual, std::string_view label) {
        ASSERT_NE(visual, nullptr) << "Missing visual metadata for " << label;
        EXPECT_FALSE(visual->PictureClass.starts_with("option-picture--"));
        EXPECT_NE(visual->PictureClass.find("ptt-"), std::string::npos);
        const std::string ruleNeedle = "." + std::string(visual->PictureClass) + " {";
        const size_t rulePos = chromeCss.find(ruleNeedle);
        ASSERT_NE(rulePos, std::string::npos) << "Missing CSS rule " << ruleNeedle;
        const size_t urlStart = chromeCss.find("procthreetree:", rulePos);
        ASSERT_NE(urlStart, std::string::npos);
        const size_t urlEnd = chromeCss.find('"', urlStart);
        ASSERT_NE(urlEnd, std::string::npos);
        const std::string relPath = chromeCss.substr(urlStart + 14u, urlEnd - (urlStart + 14u));
        uint32_t w = 0, h = 0;
        ASSERT_TRUE(ReadPngDimensions(pkgAssets / relPath, w, h)) << relPath;
        EXPECT_EQ(w, static_cast<uint32_t>(kPresetThumbWidthPx));
        EXPECT_EQ(h, static_cast<uint32_t>(kPresetThumbHeightPx));
        std::string lowerRel = relPath;
        std::transform(lowerRel.begin(), lowerRel.end(), lowerRel.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        EXPECT_NE(manifest.find(lowerRel), std::string::npos) << lowerRel;
    };

    ASSERT_FALSE(meta.GrassPresets.empty());
    for (const std::string& grassKey : meta.GrassPresets)
        verifyVisual(FindGrassPresetVisual(grassKey), grassKey);

    ASSERT_FALSE(meta.HangingPlants.empty());
    for (const std::string& plantName : meta.HangingPlants)
        verifyVisual(FindHangingPlantVisual(plantName), plantName);

    ASSERT_FALSE(shaders.empty());
    for (const ShaderPresetInfo& preset : shaders)
    {
        const PresetVisualInfo* visual = FindShaderPresetVisual(preset.Id);
        if (!visual)
            visual = FindShaderPresetVisual(preset.Name);
        verifyVisual(visual, preset.Id);
    }
}

TEST_F(ProcThreeTreeTest, InspectorDescriptorResolvesCatalogId)
{
    std::string err;
    InspectorDescriptor oak{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetInspectorDescriptor(
        R"({"species":"English Oak","seed":334})", oak, err)) << err;
    EXPECT_EQ(oak.CatalogId, 0);
    EXPECT_TRUE(TryResolveCatalogThumbSlot(oak.CatalogId).has_value());

    CatalogFilterQuery rq{};
    rq.Kind = "rock";
    rq.Limit = 1;
    CatalogFilterResult rocks{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().FilterCatalog(rq, rocks, err)) << err;
    ASSERT_EQ(rocks.Items.size(), 1u);

    InspectorDescriptor rockDesc{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GetInspectorDescriptor(
        std::string(R"({"species":")") + rocks.Items[0].Name + R"(","seed":1})", rockDesc, err)) << err;
    EXPECT_EQ(rockDesc.CatalogId, rocks.Items[0].Id);
}

TEST_F(ProcThreeTreeTest, GlbExporterProducesValidTexturedGlbForTreeAndRock)
{
    const auto tempDir = std::filesystem::temp_directory_path() / "lucia-procthreetree-glb-test";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    auto readGlbJson = [](const std::filesystem::path& path, nlohmann::json& outJson, uint32_t& outBinSize) -> bool {
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open())
            return false;
        uint32_t header[3]{};
        f.read(reinterpret_cast<char*>(header), sizeof(header));
        if (!f.good() || header[0] != 0x46546C67u || header[1] != 2u)
            return false;
        uint32_t jsonChunk[2]{};
        f.read(reinterpret_cast<char*>(jsonChunk), sizeof(jsonChunk));
        if (!f.good() || jsonChunk[1] != 0x4E4F534Au)
            return false;
        std::string jsonText(jsonChunk[0], '\0');
        f.read(jsonText.data(), jsonChunk[0]);
        outJson = nlohmann::json::parse(jsonText, nullptr, false);
        if (outJson.is_discarded())
            return false;
        uint32_t binChunk[2]{};
        f.read(reinterpret_cast<char*>(binChunk), sizeof(binChunk));
        if (!f.good() || binChunk[1] != 0x004E4942u)
            return false;
        outBinSize = binChunk[0];
        return header[2] == 12u + 8u + jsonChunk[0] + 8u + binChunk[0];
    };

    GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = false;
    opts.GenerateMaps = true;

    std::string err;
    GeneratedAsset oak{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":256,"height":10})",
        opts, oak, err)) << err;
    const auto oakGlb = tempDir / "oak.glb";
    ASSERT_TRUE(ExportGeneratedAssetToGlb(oak, oakGlb, &err)) << err;

    nlohmann::json oakJson;
    uint32_t oakBin = 0;
    ASSERT_TRUE(readGlbJson(oakGlb, oakJson, oakBin));
    EXPECT_GT(oakBin, 0u);
    ASSERT_TRUE(oakJson.contains("meshes") && !oakJson["meshes"].empty());
    const auto& oakPrims = oakJson["meshes"][0]["primitives"];
    EXPECT_GE(oakPrims.size(), 2u);
    ASSERT_TRUE(oakJson.contains("images") && !oakJson["images"].empty());
    ASSERT_TRUE(oakJson.contains("textures") && !oakJson["textures"].empty());
    for (const auto& img : oakJson["images"])
        EXPECT_EQ(img["mimeType"], "image/png");

    bool foundFoliageMask = false;
    for (const auto& mat : oakJson["materials"])
    {
        if (mat["name"] == "Foliage")
        {
            EXPECT_EQ(mat["alphaMode"], "MASK");
            EXPECT_TRUE(mat["doubleSided"].get<bool>());
            foundFoliageMask = true;
        }
    }
    EXPECT_TRUE(foundFoliageMask);
    // Tree wood/foliage Color0 carries wind/joint packing unless HasVertexColors* is true.
    if (!oak.MatParams.HasVertexColorsWood)
        EXPECT_FALSE(oakPrims[0]["attributes"].contains("COLOR_0"));

    // Verify compact GLB packing: normalized uint8 COLOR_0 (5121) and uint16 indices (5123) when vCount <= 65535.
    const auto& accessors = oakJson["accessors"];
    for (const auto& prim : oakPrims)
    {
        const auto& attrs = prim["attributes"];
        const size_t posCount = accessors[attrs["POSITION"].get<size_t>()]["count"].get<size_t>();
        const auto& idxAcc = accessors[prim["indices"].get<size_t>()];
        EXPECT_EQ(idxAcc["componentType"].get<int>(), posCount <= 65535u ? 5123 : 5125);
        if (attrs.contains("COLOR_0"))
        {
            const auto& colAcc = accessors[attrs["COLOR_0"].get<size_t>()];
            EXPECT_EQ(colAcc["componentType"].get<int>(), 5121);
            EXPECT_TRUE(colAcc.value("normalized", false));
        }
    }

    // Rock preset should also produce a valid GLB.
    GeneratedAsset rock{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"River Basalt","seed":17})",
        opts, rock, err)) << err;
    const auto rockGlb = tempDir / "rock.glb";
    ASSERT_TRUE(ExportGeneratedAssetToGlb(rock, rockGlb, &err)) << err;

    nlohmann::json rockJson;
    uint32_t rockBin = 0;
    ASSERT_TRUE(readGlbJson(rockGlb, rockJson, rockBin));
    EXPECT_GT(rockBin, 0u);
    ASSERT_TRUE(rockJson.contains("meshes") && !rockJson["meshes"].empty());
    EXPECT_FALSE(rockJson["meshes"][0]["primitives"].empty());
    for (const auto& prim : rockJson["meshes"][0]["primitives"])
    {
        const auto& rockAccessors = rockJson["accessors"];
        const auto& attrs = prim["attributes"];
        const size_t posCount = rockAccessors[attrs["POSITION"].get<size_t>()]["count"].get<size_t>();
        const auto& idxAcc = rockAccessors[prim["indices"].get<size_t>()];
        EXPECT_EQ(idxAcc["componentType"].get<int>(), posCount <= 65535u ? 5123 : 5125);
        if (attrs.contains("COLOR_0"))
        {
            const auto& colAcc = rockAccessors[attrs["COLOR_0"].get<size_t>()];
            EXPECT_EQ(colAcc["componentType"].get<int>(), 5121);
            EXPECT_TRUE(colAcc.value("normalized", false));
        }
    }

    // Synthetic mesh with explicit vertex colors verifies uint8 normalized COLOR_0 packing even when
    // the Oak/Rock recipe happens to leave HasVertexColors* false.
    GeneratedAsset colored{};
    colored.Species = "ColoredQuad";
    colored.MatParams.IsRock = true;
    colored.MatParams.HasVertexColorsFoliage = true;
    colored.Foliage.Vertices.resize(3);
    colored.Foliage.Vertices[0].Position[0] = 0.0f;
    colored.Foliage.Vertices[0].Position[1] = 0.0f;
    colored.Foliage.Vertices[0].Position[2] = 0.0f;
    colored.Foliage.Vertices[1].Position[0] = 1.0f;
    colored.Foliage.Vertices[1].Position[1] = 0.0f;
    colored.Foliage.Vertices[1].Position[2] = 0.0f;
    colored.Foliage.Vertices[2].Position[0] = 0.0f;
    colored.Foliage.Vertices[2].Position[1] = 1.0f;
    colored.Foliage.Vertices[2].Position[2] = 0.0f;
    colored.Foliage.Indices = {0u, 1u, 2u};
    colored.Foliage.Color0 = {
        1.0f, 0.5f, 0.0f, 1.0f,
        0.0f, 1.0f, 0.25f, 1.0f,
        0.2f, 0.4f, 0.8f, 0.5f,
    };
    const auto coloredGlb = tempDir / "colored.glb";
    ASSERT_TRUE(ExportGeneratedAssetToGlb(colored, coloredGlb, &err)) << err;
    nlohmann::json coloredJson;
    uint32_t coloredBin = 0;
    ASSERT_TRUE(readGlbJson(coloredGlb, coloredJson, coloredBin));
    const auto& coloredPrim = coloredJson["meshes"][0]["primitives"][0];
    ASSERT_TRUE(coloredPrim["attributes"].contains("COLOR_0"));
    const auto& colAcc = coloredJson["accessors"][coloredPrim["attributes"]["COLOR_0"].get<size_t>()];
    EXPECT_EQ(colAcc["componentType"].get<int>(), 5121);
    EXPECT_TRUE(colAcc.value("normalized", false));
    const auto& idxAcc = coloredJson["accessors"][coloredPrim["indices"].get<size_t>()];
    EXPECT_EQ(idxAcc["componentType"].get<int>(), 5123);

    std::filesystem::remove_all(tempDir, ec);
}

TEST(AssetSourceLodPolicyTest, SourceAutoGenerateModelLodsDisablesGlobalFallback)
{
    const LODImportSettings saved = GetLODImportSettings();
    LODImportSettings enabled = saved;
    enabled.AutoGenerateOnImport = true;
    SetLODImportSettings(enabled);

    const auto rootBase = std::filesystem::temp_directory_path() / "lucia-lod-policy-test";
    const auto previewDir = rootBase / "preview";
    const auto defaultDir = rootBase / "default";
    std::error_code ec;
    std::filesystem::remove_all(rootBase, ec);
    std::filesystem::create_directories(previewDir, ec);
    std::filesystem::create_directories(defaultDir, ec);

    const auto previewGlb = previewDir / "oak.glb";
    const auto defaultGlb = defaultDir / "oak.glb";
    {
        std::ofstream f(previewGlb, std::ios::binary);
        f << "glb";
    }
    {
        std::ofstream f(defaultGlb, std::ios::binary);
        f << "glb";
    }

    AssetManager assets;
    ASSERT_TRUE(assets.Initialize());
    AssetSourceDesc previewSource{};
    previewSource.Alias = "test_preview_no_lods";
    previewSource.Root = previewDir;
    previewSource.DerivedIdentity = true;
    previewSource.RequiresScan = false;
    previewSource.RegisterFileWatcher = false;
    previewSource.TracksTombstones = false;
    previewSource.CooksDerivedArtifactsOnMiss = false;
    previewSource.AutoGenerateModelLods = false;
    ASSERT_TRUE(assets.RegisterSource(previewSource));

    AssetSourceDesc defaultSource{};
    defaultSource.Alias = "test_default_lods";
    defaultSource.Root = defaultDir;
    defaultSource.DerivedIdentity = true;
    defaultSource.RequiresScan = false;
    defaultSource.RegisterFileWatcher = false;
    defaultSource.TracksTombstones = false;
    ASSERT_TRUE(assets.RegisterSource(defaultSource));

    EXPECT_FALSE(ResolveLodSettings(&assets, previewGlb).Generate);
    EXPECT_TRUE(ResolveLodSettings(&assets, defaultGlb).Generate);

    assets.Shutdown();
    SetLODImportSettings(saved);
    std::filesystem::remove_all(rootBase, ec);
}

TEST(ProcThreeTreeMaterialsTest, FoliageRuntimeMaterialKeepsDistantLeavesWithoutSilhouetteDissolve)
{
    const MaterialDocument leafDoc = MakeFoliageRuntimeMaterialShape();
    const auto it = leafDoc.properties.find("silhouetteBranchBlend");
    ASSERT_NE(it, leafDoc.properties.end());
    ASSERT_TRUE(std::holds_alternative<float>(it->second));
    EXPECT_FLOAT_EQ(std::get<float>(it->second), 0.0f);
}

TEST(ProcThreeTreeNativeTest, GeometryOnlyPreviewSkipsTextureSynthesis)
{
    GenerationOptions geomOpts{};
    geomOpts.GenerateLODs = false;
    geomOpts.GenerateColliders = false;
    geomOpts.GenerateMaps = false;

    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"English Oak","seed":334,"resolution":256,"height":12})",
        geomOpts, asset, err)) << err;
    EXPECT_GT(asset.Wood.Vertices.size(), 0u);
    EXPECT_GT(asset.Foliage.Vertices.size(), 0u);
    EXPECT_FALSE(asset.BarkMaps.HasData());
    EXPECT_FALSE(asset.LeafMaps.HasData());
}

TEST(ProcThreeTreeNativeTest, AsyncBuildCoalescesRapidDragRequestsAndCompletesLatest)
{
    ProcThreeTreeService& service = ProcThreeTreeService::Get();
    const uint64_t worldId = 9001ull;
    const ECS::EntityHandle entity{42u, 1u};
    Components::ProcThreeTree comp{};

    uint64_t lastHash = 0;
    for (int i = 0; i < 6; ++i)
    {
        const std::string recipe =
            std::string(R"({"species":"English Oak","seed":)") + std::to_string(100 + i) + "}";
        lastHash = ComputeVariantHash(comp, recipe);
        service.EnqueueAsyncBuild(worldId, entity, lastHash, comp, recipe,
                                  /*interactivePreview=*/true, /*generateMaps=*/false);
    }

    std::vector<ProcThreeTreeService::AsyncBuildResult> completed;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::chrono::steady_clock::now() < deadline)
    {
        auto batch = service.TakeCompletedAsyncBuilds(worldId);
        completed.insert(completed.end(), batch.begin(), batch.end());
        bool sawLast = false;
        for (const auto& r : completed)
        {
            if (r.DesiredHash == lastHash && r.Succeeded)
                sawLast = true;
        }
        if (sawLast)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    bool sawLatest = false;
    for (const auto& r : completed)
    {
        if (r.DesiredHash == lastHash)
        {
            EXPECT_TRUE(r.Succeeded);
            EXPECT_TRUE(r.InteractivePreview);
            EXPECT_FALSE(r.GeneratedMaps);
            EXPECT_GT(r.Asset.Wood.Vertices.size(), 0u);
            sawLatest = true;
        }
    }
    EXPECT_TRUE(sawLatest);
    service.ReleasePreviewResources(worldId, entity);
    service.Shutdown();
}

TEST(ProcThreeTreeNativeTest, CherryBloomPreservesBrightBlossomAlbedoAndPetalGuard)
{
    GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = false;
    opts.GenerateMaps = true;

    GeneratedAsset asset{};
    std::string err;
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"Cherry Bloom","seed":984,"resolution":256,"detail":"balanced"})",
        opts, asset, err)) << err;

    EXPECT_EQ(asset.Backend, "native-cpp23");
    EXPECT_TRUE(asset.PbrFinished);
    EXPECT_GE(asset.MatParams.PetalUvMode, 0.5f);
    ASSERT_GT(asset.LeafMaps.Albedo.Mips.size(), 1u);
    EXPECT_EQ(asset.LeafMaps.Albedo.Mips.back().Width, 1u);
    EXPECT_EQ(asset.LeafMaps.Albedo.Mips.back().Height, 1u);

    const GeneratedMip& mip0 = asset.LeafMaps.Albedo.Mips[0];
    ASSERT_EQ(mip0.Width, 256u);
    ASSERT_EQ(mip0.Height, 256u);
    const uint32_t w = mip0.Width;
    const uint32_t h = mip0.Height;

    double topR = 0.0, topG = 0.0, topB = 0.0;
    size_t topCount = 0;
    for (uint32_t y = 0; y < h / 2u; ++y)
    {
        for (uint32_t x = 0; x < w; ++x)
        {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
            if (mip0.Data[i + 3u] >= 128u)
            {
                topR += mip0.Data[i + 0u];
                topG += mip0.Data[i + 1u];
                topB += mip0.Data[i + 2u];
                ++topCount;
            }
        }
    }
    ASSERT_GT(topCount, 0u);
    EXPECT_GT(topG / topCount, topR / topCount);
    EXPECT_GT(topG / topCount, topB / topCount);

    double botR = 0.0;
    uint8_t botMax = 0;
    uint8_t botMinR = 255;
    uint8_t botMaxR = 0;
    size_t botCount = 0;
    for (uint32_t y = h / 2u; y < h; ++y)
    {
        for (uint32_t x = 0; x < w; ++x)
        {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4u;
            if (mip0.Data[i + 3u] >= 128u)
            {
                const uint8_t r = mip0.Data[i + 0u];
                const uint8_t g = mip0.Data[i + 1u];
                const uint8_t b = mip0.Data[i + 2u];
                botR += r;
                botMax = std::max({botMax, r, g, b});
                botMinR = std::min(botMinR, r);
                botMaxR = std::max(botMaxR, r);
                ++botCount;
            }
        }
    }
    ASSERT_GT(botCount, 0u);
    EXPECT_GE(botMax, 235u);
    EXPECT_GE(botR / botCount, 195.0);
    EXPECT_GE(static_cast<int>(botMaxR) - static_cast<int>(botMinR), 40);

    const auto foliageDoc = MakeFoliageRuntimeMaterialShape();
    EXPECT_TRUE(foliageDoc.properties.contains("petalUvMode"));
}

TEST(ProcThreeTreeComponentTest, ImpostorSettingsRoundTripSceneSchema)
{
    RegisterProcThreeTreeSceneSchemas();
    ECS::World world;
    ECS::EntityHandle src = world.CreateEntity();

    Components::ProcThreeTree comp{};
    EXPECT_FALSE(comp.ImpostorEnabled);
    EXPECT_EQ(comp.ImpostorScreenHeightPercent, 0u);

    comp.ImpostorEnabled = true;
    comp.ImpostorScreenHeightPercent = 12u;
    world.AddComponentImmediate(src, comp);

    const auto* schema = Scene::SceneSchemaRegistry::Find("ProcThreeTree");
    ASSERT_NE(schema, nullptr);

    std::vector<std::string> lines;
    schema->Serialize(world, src, Scene::SceneWriteContext::WithoutWorld(), lines);

    bool sawEnabled = false;
    bool sawPercent = false;
    ECS::EntityHandle dst = world.CreateEntity();
    const Scene::SceneReadContext rctx{};
    std::string err;
    for (const std::string& line : lines)
    {
        const size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 3);
        const std::string prop = key.rfind("ProcThreeTree.", 0) == 0 ? key.substr(14) : key;
        if (prop == "impostorEnabled")
            sawEnabled = true;
        if (prop == "impostorScreenHeightPercent")
            sawPercent = true;
        ASSERT_TRUE(schema->ApplyProperty(world, dst, rctx, prop, val, &err)) << err;
    }
    EXPECT_TRUE(sawEnabled);
    EXPECT_TRUE(sawPercent);

    const auto* restored = world.GetComponent<Components::ProcThreeTree>(dst);
    ASSERT_NE(restored, nullptr);
    EXPECT_TRUE(restored->ImpostorEnabled);
    EXPECT_EQ(restored->ImpostorScreenHeightPercent, 12u);

    ASSERT_TRUE(schema->ApplyProperty(world, dst, rctx, "impostorScreenHeightPercent", "150", &err)) << err;
    restored = world.GetComponent<Components::ProcThreeTree>(dst);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->ImpostorScreenHeightPercent, 100u);
}

TEST(ProcThreeTreeNativeParity, FoliageWindUv1UsesCoherentComponentPhaseAndPinnedPetiole)
{
    for (const char* species : {"Cherry Bloom", "English Oak"})
    {
        SCOPED_TRACE(species);
        const std::string recipeJson =
            std::string("{\"species\":\"") + species + "\",\"seed\":334,\"detail\":\"balanced\"}";

        ProcThreeTree::GenerationOptions opts{};
        opts.GenerateLODs = false;
        opts.GenerateColliders = false;
        opts.GenerateMaps = false;
        ProcThreeTree::GeneratedAsset asset{};
        std::string fallback;
        std::string genErr;
        ASSERT_TRUE(ProcThreeTree::TryGenerateAssetNative(recipeJson, opts, asset, fallback, genErr))
            << fallback << " " << genErr;
        ASSERT_FALSE(asset.Foliage.Vertices.empty());
        ASSERT_EQ(asset.Foliage.TexCoords1.size(), asset.Foliage.Vertices.size() * 2u);

        // Every triangle's 3 vertices belong to the same connected component and MUST share the
        // exact same flutter phase (TexCoords1.y) so petals/leaves never tear or warp.
        for (size_t i = 0; i + 2u < asset.Foliage.Indices.size(); i += 3u)
        {
            const uint32_t i0 = asset.Foliage.Indices[i];
            const uint32_t i1 = asset.Foliage.Indices[i + 1u];
            const uint32_t i2 = asset.Foliage.Indices[i + 2u];
            const float p0 = asset.Foliage.TexCoords1[i0 * 2u + 1u];
            const float p1 = asset.Foliage.TexCoords1[i1 * 2u + 1u];
            const float p2 = asset.Foliage.TexCoords1[i2 * 2u + 1u];
            EXPECT_FLOAT_EQ(p0, p1);
            EXPECT_FLOAT_EQ(p1, p2);
        }

        // At least one vertex is pinned at the petiole base (weight == 0.0) and at least one tip
        // flutters (weight > 0.5).
        float minW = 1.0f;
        float maxW = 0.0f;
        for (size_t i = 0; i < asset.Foliage.Vertices.size(); ++i)
        {
            const float w = asset.Foliage.TexCoords1[i * 2u];
            EXPECT_GE(w, 0.0f);
            EXPECT_LE(w, 1.0f);
            minW = std::min(minW, w);
            maxW = std::max(maxW, w);
        }
        EXPECT_FLOAT_EQ(minW, 0.0f);
        EXPECT_GT(maxW, 0.5f);
    }
}

TEST(ProcThreeTreeNativeParity, RockBarkDepthZeroAndCoarseBarkAndScaleConiferFlags)
{
    ProcThreeTree::GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = false;
    opts.GenerateMaps = false;

    // Rocks skip bark parallax occlusion mapping completely (matching upstream tree.js:244).
    {
        ProcThreeTree::GeneratedAsset rock{};
        std::string fallback;
        std::string genErr;
        ASSERT_TRUE(ProcThreeTree::TryGenerateAssetNative(
            R"({"species":"River Basalt","seed":334,"detail":"balanced"})", opts, rock, fallback, genErr))
            << fallback << " " << genErr;
        EXPECT_TRUE(rock.MatParams.IsRock);
        EXPECT_FLOAT_EQ(rock.MatParams.BarkDepth, 0.0f);
    }

    // Coarse bark types from upstream designer.js:214 ("ironbark", "plate", "shaggy") get 0.022 * ridges.
    {
        ProcThreeTree::GeneratedAsset oak{};
        std::string fallback;
        std::string genErr;
        ASSERT_TRUE(ProcThreeTree::TryGenerateAssetNative(
            R"({"species":"English Oak","seed":334,"barkType":"ironbark","ridges":1,"detail":"balanced"})",
            opts, oak, fallback, genErr))
            << fallback << " " << genErr;
        EXPECT_NEAR(oak.MatParams.BarkDepth, 0.022f, 1e-4f);
    }

    // Scale-leaf conifers light both faces like needle conifers.
    {
        ProcThreeTree::GeneratedAsset conifer{};
        std::string fallback;
        std::string genErr;
        ASSERT_TRUE(ProcThreeTree::TryGenerateAssetNative(
            R"({"species":"English Oak","seed":334,"shape":"scale","detail":"balanced"})",
            opts, conifer, fallback, genErr))
            << fallback << " " << genErr;
        EXPECT_TRUE(conifer.MatParams.BothFaces);
    }
}

TEST(ProcThreeTreeNativeParity, GeometryHashInvariantAcrossWindAndMaterialDefaultsSynced)
{
    Components::ProcThreeTree a{};
    a.GenerateLODs = true;
    a.LodProfile = Components::ProcThreeTreeLodProfile::Balanced;
    a.WindEnabled = false;
    a.WindStrength = 0.0f;
    a.WindSpeed = 0.5f;
    a.WindFlutter = 0.1f;
    a.WindDirectionDeg = 0.0f;

    Components::ProcThreeTree b = a;
    b.WindEnabled = true;
    b.WindStrength = 2.5f;
    b.WindSpeed = 3.0f;
    b.WindFlutter = 1.5f;
    b.WindDirectionDeg = 135.0f;

    const std::string recipe = R"({"species":"English Oak","seed":334})";
    EXPECT_EQ(ComputeGeometryHash(a, recipe), ComputeGeometryHash(b, recipe));
    EXPECT_NE(ComputeVariantHash(a, recipe), ComputeVariantHash(b, recipe));

    Components::ProcThreeTree c = a;
    c.LodProfile = Components::ProcThreeTreeLodProfile::Mobile;
    EXPECT_NE(ComputeGeometryHash(a, recipe), ComputeGeometryHash(c, recipe));
    EXPECT_NE(ComputeGeometryHash(a, recipe),
              ComputeGeometryHash(a, R"({"species":"English Oak","seed":335})"));

    const MaterialDocument woodDoc = MakeWoodRuntimeMaterialShape();
    const MaterialDocument leafDoc = MakeFoliageRuntimeMaterialShape();
    ASSERT_TRUE(woodDoc.properties.contains("metallic"));
    ASSERT_TRUE(woodDoc.properties.contains("allowRootPin"));
    ASSERT_TRUE(leafDoc.properties.contains("allowRootPin"));
    EXPECT_FLOAT_EQ(std::get<float>(woodDoc.properties.at("metallic")), 1.0f);
    EXPECT_FLOAT_EQ(std::get<float>(woodDoc.properties.at("allowRootPin")), 0.0f);
    EXPECT_FLOAT_EQ(std::get<float>(leafDoc.properties.at("allowRootPin")), 0.0f);
}

TEST(ProcThreeTreeNativeParity, NativeInspectorBarkTypesValidAndJsBridgeParity)
{
    // Native inspector barkType dropdown must use valid upstream names ("plate", "ironbark"),
    // not nonexistent "plated" or "fissured".
    InspectorDescriptor desc{};
    std::string err;
    ASSERT_TRUE(GetNativeInspectorDescriptor(R"({"species":"English Oak","seed":334})", desc, err)) << err;
    bool foundDropdown = false;
    bool hasPlate = false;
    bool hasIronbark = false;
    bool hasPlated = false;
    bool hasFissured = false;
    for (const auto& tab : desc.Tabs)
    {
        for (const auto& sec : tab.Sections)
        {
            for (const auto& f : sec.Fields)
            {
                if (f.Key != "barkType")
                    continue;
                foundDropdown = true;
                for (const auto& opt : f.Options)
                {
                    if (opt.Value == "plate") hasPlate = true;
                    if (opt.Value == "ironbark") hasIronbark = true;
                    if (opt.Value == "plated") hasPlated = true;
                    if (opt.Value == "fissured") hasFissured = true;
                }
            }
        }
    }
    EXPECT_TRUE(foundDropdown);
    EXPECT_TRUE(hasPlate);
    EXPECT_TRUE(hasIronbark);
    EXPECT_FALSE(hasPlated);
    EXPECT_FALSE(hasFissured);

    // JS-studio path must zero BarkDepth on non-mineral rocks and emit PetalUvMode on blossoms.
    GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = false;
    opts.GenerateMaps = false;

    GeneratedAsset jsRock{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"River Basalt","seed":334,"vigour":1.0})", opts, jsRock, err)) << err;
    EXPECT_EQ(jsRock.Backend, "js-studio");
    EXPECT_TRUE(jsRock.MatParams.IsRock);
    EXPECT_FLOAT_EQ(jsRock.MatParams.BarkDepth, 0.0f);

    GeneratedAsset jsCherry{};
    ASSERT_TRUE(ProcThreeTreeRuntime::Get().GenerateAsset(
        R"({"species":"Cherry Bloom","seed":984,"vigour":1.0})", opts, jsCherry, err)) << err;
    EXPECT_EQ(jsCherry.Backend, "js-studio");
    EXPECT_GE(jsCherry.MatParams.PetalUvMode, 1.0f);
}
