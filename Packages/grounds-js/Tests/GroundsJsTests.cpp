#include "GroundsJsCatalog.h"
#include "GroundsJsComponent.h"
#include "GroundsJsDeformation.h"
#include "GroundsJsMeshBuilder.h"
#include "GroundsJsSceneSchema.h"
#include "GroundsJsTypes.h"

#include "Assets/ModelAsset.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/FlatSet.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace GameEngine::GroundsJs
{
namespace
{

bool IsFinite(float v)
{
    return std::isfinite(v);
}

TEST(GroundsJsCatalogTests, ContainsAll58SurfacesWithValidMetadata)
{
    EXPECT_EQ(GetGroundSurfaceCount(), 58u);
    EXPECT_EQ(kGroundSurfaceCount, 58u);

    FlatSet<std::string> names;
    for (std::size_t i = 0; i < GetGroundSurfaceCount(); ++i)
    {
        const GroundSurfaceDescriptor& desc = GetGroundSurface(i);
        ASSERT_NE(desc.Name, nullptr);
        ASSERT_NE(desc.Title, nullptr);
        EXPECT_TRUE(std::string(desc.Name).size() > 0u);
        EXPECT_TRUE(std::string(desc.Title).size() > 0u);
        EXPECT_TRUE(names.Insert(std::string(desc.Name))) << "Duplicate surface: " << desc.Name;
        EXPECT_GE(desc.Roughness, 0.0f);
        EXPECT_LE(desc.Roughness, 1.0f);
        EXPECT_GE(desc.Metallic, 0.0f);
        EXPECT_LE(desc.Metallic, 1.0f);
        for (float c : desc.BaseColorLinear)
        {
            EXPECT_GE(c, 0.0f);
            EXPECT_LE(c, 1.0f);
        }
        EXPECT_EQ(FindGroundSurfaceByName(desc.Name), &desc);
    }

    EXPECT_EQ(FindGroundSurfaceByName("nonExistentSurface"), nullptr);
    EXPECT_NE(FindGroundSurfaceByName("snow"), nullptr);
    EXPECT_NE(FindGroundSurfaceByName("cartTrack"), nullptr);
    EXPECT_NE(FindGroundSurfaceByName("crackedClay"), nullptr);
    EXPECT_NE(FindGroundSurfaceByName("romanMosaic"), nullptr);
}

TEST(GroundsJsCatalogTests, SoilParametersMatchUpstreamDefaults)
{
    const SoilParameters snow = GetSoilParameters(ReactiveMaterial::Snow);
    EXPECT_FLOAT_EQ(snow.Depth, 0.46f);
    EXPECT_FLOAT_EQ(snow.Repose, 3.25f);

    const SoilParameters mud = GetSoilParameters(ReactiveMaterial::Mud);
    EXPECT_FLOAT_EQ(mud.Depth, 0.155f);
    EXPECT_FLOAT_EQ(mud.Wet, 0.91f);

    const SoilParameters sand = GetSoilParameters(ReactiveMaterial::Sand);
    EXPECT_FLOAT_EQ(sand.Depth, 0.124f);
    EXPECT_FLOAT_EQ(sand.Repose, 0.61f);

    const SoilParameters wetSand = GetSoilParameters(ReactiveMaterial::WetSand);
    EXPECT_FLOAT_EQ(wetSand.Depth, 0.074f);
    EXPECT_FLOAT_EQ(wetSand.Grip, 0.78f);
}

TEST(GroundsJsDeformationTests, FootprintStampSinksRaisesRimAndRefillsWithSnowfall)
{
    GroundsDeformationConfig cfg{};
    cfg.Material = ReactiveMaterial::Snow;
    cfg.Size = 8.0f;
    cfg.Resolution = 96;
    cfg.Relief = 0.0f;
    cfg.Seed = 815u;

    GroundsDeformationField field(cfg);
    const GroundSample before = field.SurfaceAt(0.0f, 0.0f);
    EXPECT_FLOAT_EQ(before.Height, 0.0f);
    EXPECT_FLOAT_EQ(before.SinkDepth, 0.0f);

    StampMark foot{};
    foot.X = 0.0f;
    foot.Z = 0.0f;
    foot.DirX = 0.0f;
    foot.DirZ = -1.0f;
    foot.Kind = StampKind::Foot;
    foot.Side = 1.0f;
    foot.Pressure = 0.95f;
    EXPECT_TRUE(field.Stamp(foot));

    const GroundSample inside = field.SurfaceAt(0.0f, 0.0f);
    EXPECT_GT(inside.SinkDepth, 0.05f);
    EXPECT_GT(inside.Compaction, 0.3f);
    EXPECT_LT(inside.Cover, 1.0f);
    EXPECT_TRUE(IsFinite(inside.Normal[0]) && IsFinite(inside.Normal[1]) && IsFinite(inside.Normal[2]));

    float maxRise = 0.0f;
    for (int i = -10; i <= 10; ++i)
    {
        for (int j = -10; j <= 10; ++j)
            maxRise = std::max(maxRise, field.At(static_cast<float>(i) * 0.04f, static_cast<float>(j) * 0.04f));
    }
    EXPECT_GT(maxRise, 0.001f);

    field.SetWeather(0.05f, 0.2f);
    const int32_t steps = field.Step(2.0f);
    EXPECT_EQ(steps, 120);

    const GroundSample afterRefill = field.SurfaceAt(0.0f, 0.0f);
    EXPECT_LT(afterRefill.SinkDepth, inside.SinkDepth);

    field.Clear();
    EXPECT_FLOAT_EQ(field.SurfaceAt(0.0f, 0.0f).SinkDepth, 0.0f);
    EXPECT_EQ(field.GetStats().ActiveCells, 0u);
}

TEST(GroundsJsDeformationTests, MudSeepagePoolsWithoutRaisingSupportHeight)
{
    GroundsDeformationConfig cfg{};
    cfg.Material = ReactiveMaterial::Mud;
    cfg.Size = 8.0f;
    cfg.Resolution = 96;
    cfg.Relief = 0.0f;
    cfg.Seed = 42u;

    GroundsDeformationField mud(cfg);
    StampMark boot{};
    boot.Kind = StampKind::Foot;
    boot.Pressure = 1.0f;
    EXPECT_TRUE(mud.Stamp(boot));

    const GroundSample immediate = mud.SurfaceAt(0.0f, 0.0f);
    mud.Step(2.0f);
    const GroundSample settled = mud.SurfaceAt(0.0f, 0.0f);

    EXPECT_GT(settled.WaterDepth, immediate.WaterDepth);
    EXPECT_LE(settled.WaterDepth, 0.0361f);
    EXPECT_FLOAT_EQ(settled.Height, immediate.Height);
}

TEST(GroundsJsDeformationTests, SweptTyreRutAndHistoryPreservationAcrossMove)
{
    GroundsDeformationConfig cfg{};
    cfg.Material = ReactiveMaterial::Sand;
    cfg.Size = 8.0f;
    cfg.Resolution = 96;
    cfg.Relief = 0.0f;
    cfg.Seed = 17u;

    GroundsDeformationField sand(cfg);
    StampMark rut{};
    rut.FromX = 0.0f;
    rut.FromZ = 1.5f;
    rut.X = 0.0f;
    rut.Z = -1.5f;
    rut.HasSweep = true;
    rut.DirX = 0.0f;
    rut.DirZ = -1.0f;
    rut.Kind = StampKind::Tyre;
    rut.Pressure = 0.9f;
    rut.Travel = 3.0f;
    EXPECT_TRUE(sand.Stamp(rut));

    for (float z : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f})
        EXPECT_GT(sand.SurfaceAt(0.0f, z).SinkDepth, 0.02f);

    const float beforeMove = sand.SurfaceAt(0.0f, 0.0f).SinkDepth;
    EXPECT_TRUE(sand.Move(2.5f, 0.0f));
    EXPECT_TRUE(sand.Move(0.0f, 0.0f));
    const float afterReturn = sand.SurfaceAt(0.0f, 0.0f).SinkDepth;
    EXPECT_GT(afterReturn, beforeMove * 0.95f);
}

TEST(GroundsJsDeformationTests, SlopeRelaxationMovesSandConservatively)
{
    GroundsDeformationConfig cfg{};
    cfg.Material = ReactiveMaterial::Sand;
    cfg.Size = 6.0f;
    cfg.Resolution = 96;
    cfg.Relief = 0.0f;

    GroundsDeformationField sand(cfg);
    StampMark deep{};
    deep.Kind = StampKind::Body;
    deep.Pressure = 1.0f;
    deep.Impact = 1.0f;
    EXPECT_TRUE(sand.Stamp(deep));

    const uint64_t revBefore = sand.GetStats().Revision;
    sand.Step(0.5f);
    EXPECT_GT(sand.GetStats().Revision, revBefore);
    EXPECT_TRUE(IsFinite(sand.At(0.0f, 0.0f)));
}

TEST(GroundsJsMeshBuilderTests, BuildsValidMeshWithFootprintsAndWetnessResponse)
{
    Components::GroundsSurface dry = MakeGroundsSurfaceComponent(GroundSurfaceId::Snow);
    dry.Resolution = 48;
    dry.Quality = static_cast<uint8_t>(QualityTier::Low);
    dry.Wetness = 0.0f;
    dry.PreviewFootprints = false;
    dry.PreviewRuts = false;

    const GroundsSurfaceCpuMesh flatMesh = BuildGroundsSurfaceMesh(dry);
    ASSERT_NE(flatMesh.CpuMesh, nullptr);
    EXPECT_FALSE(flatMesh.CpuMesh->Vertices.empty());
    EXPECT_FALSE(flatMesh.CpuMesh->Indices.empty());
    EXPECT_EQ(flatMesh.CpuMesh->Indices.size() % 3u, 0u);
    EXPECT_GT(flatMesh.LocalBounds.halfExtents.x, 0.0f);
    EXPECT_GT(flatMesh.LocalBounds.halfExtents.z, 0.0f);

    for (const Vertex& v : flatMesh.CpuMesh->Vertices)
    {
        EXPECT_TRUE(IsFinite(v.Position[0]) && IsFinite(v.Position[1]) && IsFinite(v.Position[2]));
        const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
        EXPECT_NEAR(nLen, 1.0f, 1e-2f);
    }

    Components::GroundsSurface wetStamped = dry;
    wetStamped.Wetness = 0.9f;
    wetStamped.PreviewFootprints = true;
    wetStamped.PreviewRuts = true;
    const GroundsSurfaceCpuMesh stampedMesh = BuildGroundsSurfaceMesh(wetStamped);

    EXPECT_NE(flatMesh.Revision, stampedMesh.Revision);
    EXPECT_LT(stampedMesh.BaseColor.x, flatMesh.BaseColor.x);
    EXPECT_LT(stampedMesh.Roughness, flatMesh.Roughness);
    EXPECT_LT(stampedMesh.LocalBounds.center.y - stampedMesh.LocalBounds.halfExtents.y,
              flatMesh.LocalBounds.center.y - flatMesh.LocalBounds.halfExtents.y);
}

TEST(GroundsJsSceneSchemaTests, SanitizesAndRoundTripsComponent)
{
    Components::GroundsSurface comp{};
    comp.Surface = 250u;
    comp.Reactive = 99u;
    comp.Quality = 5u;
    comp.SizeX = 500.0f;
    comp.SizeZ = -4.0f;
    comp.Wetness = 4.0f;
    comp.Wind = -2.0f;
    SanitizeGroundsSurfaceComponent(comp);
    EXPECT_EQ(comp.Surface, static_cast<uint8_t>(GroundSurfaceId::Snow));
    EXPECT_EQ(comp.Reactive, static_cast<uint8_t>(ReactiveMaterial::Snow));
    EXPECT_EQ(comp.Quality, static_cast<uint8_t>(QualityTier::Medium));
    EXPECT_LE(comp.SizeX, 64.0f);
    EXPECT_GE(comp.SizeZ, 1.0f);
    EXPECT_LE(comp.Wetness, 1.0f);
    EXPECT_GE(comp.Wind, 0.0f);

    RegisterGroundsJsSceneSchemas();
    EXPECT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("GroundsSurface"));
}

} // namespace
} // namespace GameEngine::GroundsJs
