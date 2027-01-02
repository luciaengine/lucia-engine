#include <gtest/gtest.h>

#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "KonstruktCatalog.h"
#include "KonstruktComponent.h"
#include "KonstruktExtractionSystem.h"
#include "KonstruktMeshBuilder.h"
#include "KonstruktSceneSchema.h"
#include "KonstruktTerrainFit.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/FlatSet.h"

#include <cmath>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::KonstruktJs;

namespace
{

void ExpectValidMesh(const KonstruktCpuMesh& built, const char* context)
{
    ASSERT_NE(built.CpuMesh, nullptr) << context;
    EXPECT_FALSE(built.CpuMesh->Vertices.empty()) << context;
    EXPECT_FALSE(built.CpuMesh->Indices.empty()) << context;
    EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u) << context;
    EXPECT_GT(built.PartCount, 0u) << context;
    EXPECT_NE(built.Revision, 0u) << context;

    const std::size_t vertCount = built.CpuMesh->Vertices.size();
    for (const Vertex& v : built.CpuMesh->Vertices)
    {
        EXPECT_TRUE(std::isfinite(v.Position[0]) && std::isfinite(v.Position[1]) && std::isfinite(v.Position[2])) << context;
        EXPECT_TRUE(std::isfinite(v.Normal[0]) && std::isfinite(v.Normal[1]) && std::isfinite(v.Normal[2])) << context;
        EXPECT_TRUE(std::isfinite(v.TexCoords[0]) && std::isfinite(v.TexCoords[1])) << context;
    }
    for (uint32_t idx : built.CpuMesh->Indices)
    {
        EXPECT_LT(static_cast<std::size_t>(idx), vertCount) << context;
    }

    EXPECT_GT(built.LocalBounds.halfExtents.x, 0.0f) << context;
    EXPECT_GT(built.LocalBounds.halfExtents.y, 0.0f) << context;
    EXPECT_GT(built.LocalBounds.halfExtents.z, 0.0f) << context;
}

} // namespace

TEST(KonstruktJsCatalog, MatchesAll108UpstreamEntriesAndUniqueKeys)
{
    const auto catalog = GetStructureCatalog();
    EXPECT_EQ(GetPresetCount(), 108u);
    EXPECT_EQ(catalog.size(), 108u);

    FlatSet<std::string> keys;
    for (std::size_t i = 0u; i < catalog.size(); ++i)
    {
        const StructurePreset& p = catalog[i];
        EXPECT_EQ(static_cast<std::size_t>(p.Kind), i);
        EXPECT_TRUE(keys.Insert(p.Key)) << "Duplicate preset key: " << p.Key;
        EXPECT_GT(p.DefaultLength, 0.0f);
        EXPECT_GT(p.DefaultWidth, 0.0f);
        EXPECT_GT(p.DefaultHeight, 0.0f);
        EXPECT_GT(p.DefaultBay, 0.0f);
        EXPECT_EQ(FindPresetByKey(p.Key), &p);
    }

    EXPECT_GE(CountPresetsInFamily(StructureFamily::Fence), 15u);
    EXPECT_GE(CountPresetsInFamily(StructureFamily::Bridge), 6u);
    EXPECT_GE(CountPresetsInFamily(StructureFamily::Timber), 10u);
    EXPECT_GE(CountPresetsInFamily(StructureFamily::Pool), 3u);
    EXPECT_GE(CountPresetsInFamily(StructureFamily::Playground), 6u);
    EXPECT_EQ(FindPresetByKey("nonexistent-structure"), nullptr);
}

TEST(KonstruktJsTerrainFit, BridgeLiftsAboveWaterFreeboardAndTracksBanks)
{
    const std::vector<PathPoint> path = {
        {-4.0f, 0.0f}, {-2.0f, 0.0f}, {0.0f, 0.0f}, {2.0f, 0.0f}, {4.0f, 0.0f}
    };
    TerrainFitOptions opts{};
    opts.IsBridge = true;
    opts.DeckRise = 0.2f;
    opts.Freeboard = 0.45f;
    opts.DeckThickness = 0.16f;
    opts.GroundAt = [](float x, float /*z*/) {
        return (std::fabs(x) < 2.5f) ? -1.2f : (0.15f + 0.05f * x);
    };
    opts.WaterAt = [](float x, float /*z*/, float& outWaterY) {
        if (std::fabs(x) < 2.5f)
        {
            outWaterY = 0.35f;
            return true;
        }
        return false;
    };

    const TerrainFitResult fit = SolveTerrainFit(path, opts);
    EXPECT_NEAR(fit.TotalLength, 8.0f, 1e-4f);
    EXPECT_GT(fit.Lift, 0.0f);
    ASSERT_EQ(fit.Stations.size(), path.size());
    for (const TerrainStation& s : fit.Stations)
    {
        if (s.HasWater)
            EXPECT_GE(s.ClearanceAboveWater, opts.Freeboard + opts.DeckThickness - 1e-4f);
        EXPECT_GE(s.FootingDepth, 0.18f);
    }
}

TEST(KonstruktJsTerrainFit, FenceFollowsGroundSlopeWithZeroLift)
{
    const std::vector<PathPoint> path = {{0.0f, 0.0f}, {3.0f, 0.0f}, {6.0f, 0.0f}};
    TerrainFitOptions opts{};
    opts.IsBridge = false;
    opts.GroundAt = [](float x, float /*z*/) { return 0.12f * x; };
    const TerrainFitResult fit = SolveTerrainFit(path, opts);
    EXPECT_FLOAT_EQ(fit.Lift, 0.0f);
    ASSERT_EQ(fit.Stations.size(), 3u);
    EXPECT_NEAR(fit.Stations[0].DeckY, 0.0f, 1e-5f);
    EXPECT_NEAR(fit.Stations[1].DeckY, 0.36f, 1e-5f);
    EXPECT_NEAR(fit.Stations[2].DeckY, 0.72f, 1e-5f);
}

TEST(KonstruktJsMeshBuilder, All108KindsBuildValidMeshes)
{
    for (const StructurePreset& preset : GetStructureCatalog())
    {
        const Components::KonstruktStructure comp = MakeKonstruktComponent(preset.Kind, 42u);
        const KonstruktCpuMesh built = BuildKonstruktStructure(comp);
        ExpectValidMesh(built, preset.Key);
    }
}

TEST(KonstruktJsMeshBuilder, DetailAndGateAndSlopeAffectMeshAndHash)
{
    Components::KonstruktStructure fence = MakeKonstruktComponent(StructureKind::Picket, 11u);
    fence.HasGate = false;
    fence.Detail = 0u;
    const KonstruktCpuMesh fullNoGate = BuildKonstruktStructure(fence);

    fence.HasGate = true;
    const KonstruktCpuMesh fullWithGate = BuildKonstruktStructure(fence);
    EXPECT_NE(fullNoGate.Revision, fullWithGate.Revision);
    EXPECT_NE(fullNoGate.CpuMesh->Indices.size(), fullWithGate.CpuMesh->Indices.size());

    fence.Detail = 1u;
    const KonstruktCpuMesh lowDetail = BuildKonstruktStructure(fence);
    EXPECT_NE(fullWithGate.Revision, lowDetail.Revision);
    EXPECT_LT(lowDetail.CpuMesh->Vertices.size(), fullWithGate.CpuMesh->Vertices.size());

    Components::KonstruktStructure bridge = MakeKonstruktComponent(StructureKind::ArchBridge, 5u);
    bridge.WaterLevel = 0.25f;
    const KonstruktCpuMesh bridgeBuilt = BuildKonstruktStructure(bridge);
    EXPECT_GT(bridgeBuilt.ComputedLift, 0.0f);
    ExpectValidMesh(bridgeBuilt, "archBridge-over-water");
}

TEST(KonstruktJsSchema, RoundTripsAndSanitizesComponent)
{
    RegisterKonstruktSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("KonstruktStructure");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::KonstruktStructure authored = MakeKonstruktComponent(StructureKind::SuspensionBridge, 99u);
    authored.Length = 12.5f;
    authored.HasGate = false;
    authored.WaterLevel = -0.15f;
    world.AddComponentImmediate(entity, authored);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle target = world.CreateEntity();
    Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(std::string("KonstruktStructure.").size(),
                                             eq - std::string("KonstruktStructure.").size());
        const std::string val = line.substr(eq + 3u);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, target, readCtx, prop, val, &err)) << prop << ": " << err;
    }

    const auto* loaded = world.GetComponent<Components::KonstruktStructure>(target);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Kind, static_cast<uint8_t>(StructureKind::SuspensionBridge));
    EXPECT_EQ(loaded->Seed, 99u);
    EXPECT_NEAR(loaded->Length, 12.5f, 1e-4f);
    EXPECT_NEAR(loaded->WaterLevel, -0.15f, 1e-4f);
}

TEST(KonstruktJsExtraction, PopulatesLocalBoundsAndMeshServiceHeadless)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});
    world.AddComponentImmediate(entity, MakeKonstruktComponent(StructureKind::Pergola, 7u));

    KonstruktExtractionSystem system(nullptr);
    system.Update(world, 1.0f / 60.0f);
    world.ProcessCommands();

    const auto* bounds = world.GetComponent<Components::LocalBounds>(entity);
    ASSERT_NE(bounds, nullptr);
    EXPECT_GT(bounds->Box.halfExtents.x, 0.0f);
    EXPECT_NE(Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
                  kKonstruktProviderId, world.GetWorldId(), entity),
              0u);

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
        kKonstruktProviderId, world.GetWorldId(), entity, nullptr);
}
