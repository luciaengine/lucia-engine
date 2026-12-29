#include "GeoloFormationBuilder.h"
#include "GeoloGeology.h"
#include "GeoloJsComponent.h"
#include "GeoloJsMeshBuilder.h"
#include "GeoloJsTypes.h"
#include "GeoloNoise.h"
#include "GeoloStoneBuilder.h"

#include <gtest/gtest.h>

#include "Assets/ModelAsset.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

TEST(GeoloNoiseTest, SeededStreamIsDeterministicAndBounded)
{
    SeededStream a(42u, "cliff", "fractures");
    SeededStream b(42u, "cliff", "fractures");
    SeededStream c(43u, "cliff", "fractures");

    bool differsFromOtherSeed = false;
    for (int i = 0; i < 64; ++i)
    {
        const float va = a.Next();
        const float vb = b.Next();
        const float vc = c.Next();
        EXPECT_FLOAT_EQ(va, vb);
        EXPECT_GE(va, 0.0f);
        EXPECT_LT(va, 1.0f);
        if (std::fabs(va - vc) > 1e-6f)
            differsFromOtherSeed = true;
    }
    EXPECT_TRUE(differsFromOtherSeed);
}

TEST(GeoloNoiseTest, WorleyAndFbmProperties)
{
    const RockNoise noise(1337);
    for (int i = -5; i <= 5; ++i)
    {
        const float x = static_cast<float>(i) * 0.73f;
        const float y = static_cast<float>(i) * 0.41f;
        const float z = static_cast<float>(-i) * 0.59f;
        const float f = noise.Fbm3(x, y, z, 4);
        EXPECT_TRUE(std::isfinite(f));
        EXPECT_GE(f, -1.0f);
        EXPECT_LE(f, 1.0f);

        const WorleySample w2 = noise.Worley2(x, z);
        EXPECT_GE(w2.F1, 0.0f);
        EXPECT_GE(w2.F2, w2.F1);

        const WorleySample w3 = noise.Worley3(x, y, z);
        EXPECT_GE(w3.F1, 0.0f);
        EXPECT_GE(w3.F2, w3.F1);
    }
}

TEST(GeoloGeologyTest, MarchingTetrahedraExtractsClosedSphere)
{
    ScalarGrid3D grid{};
    grid.Nx = 14;
    grid.Ny = 14;
    grid.Nz = 14;
    grid.Cell = 0.2f;
    grid.OriginX = -1.3f;
    grid.OriginY = -1.3f;
    grid.OriginZ = -1.3f;
    grid.Values.resize(static_cast<std::size_t>(grid.Nx) * grid.Ny * grid.Nz);

    std::size_t idx = 0u;
    for (int32_t z = 0; z < grid.Nz; ++z)
    {
        const float wz = grid.OriginZ + static_cast<float>(z) * grid.Cell;
        for (int32_t y = 0; y < grid.Ny; ++y)
        {
            const float wy = grid.OriginY + static_cast<float>(y) * grid.Cell;
            for (int32_t x = 0; x < grid.Nx; ++x)
            {
                const float wx = grid.OriginX + static_cast<float>(x) * grid.Cell;
                grid.Values[idx++] = std::hypot(wx, wy, wz) - 0.8f;
            }
        }
    }

    GeoloMeshData mesh = ExtractMarchingTetrahedra(grid, Lithology::Granite);
    FinishGeoloMesh(mesh, Lithology::Granite, 1.0f, true);
    EXPECT_TRUE(mesh.IsValid());
    EXPECT_EQ(mesh.Audit.BoundaryEdges, 0u);
    EXPECT_EQ(mesh.Audit.NonManifoldEdges, 0u);
    EXPECT_EQ(mesh.Audit.WindingConflicts, 0u);
    EXPECT_GT(mesh.Audit.SignedVolume, 1.5);
}

TEST(GeoloStoneTest, AllStoneKindsAreDeterministicAndWatertight)
{
    for (uint8_t k = 0u; k < static_cast<uint8_t>(StoneKind::Count); ++k)
    {
        StoneBuildParams p{};
        p.Seed = 2026u;
        p.Id = "test-stone";
        p.Kind = static_cast<StoneKind>(k);
        p.Rock = (p.Kind == StoneKind::Drum) ? Lithology::Basalt : Lithology::Sandstone;
        p.Lod = LodTier::Near;
        p.Weathering = 0.4f;
        p.Transport = (p.Kind == StoneKind::Pebble) ? 0.8f : 0.1f;

        const GeoloMeshData a = BuildGeoloStone(p);
        const GeoloMeshData b = BuildGeoloStone(p);
        ASSERT_TRUE(a.IsValid()) << StoneKindLabel(p.Kind);
        EXPECT_EQ(a.Positions, b.Positions) << StoneKindLabel(p.Kind);
        EXPECT_EQ(a.Indices, b.Indices) << StoneKindLabel(p.Kind);
        EXPECT_EQ(a.Audit.BoundaryEdges, 0u) << StoneKindLabel(p.Kind);
        EXPECT_EQ(a.Audit.WindingConflicts, 0u) << StoneKindLabel(p.Kind);
        EXPECT_GT(a.Audit.SignedVolume, 0.0) << StoneKindLabel(p.Kind);

        p.Lod = LodTier::Far;
        const GeoloMeshData far = BuildGeoloStone(p);
        EXPECT_LE(far.TriangleCount(), a.TriangleCount()) << StoneKindLabel(p.Kind);
    }
}

TEST(GeoloStoneTest, GravelClusterAndPeriodicTile)
{
    GravelClusterParams gp{};
    gp.Seed = 11u;
    gp.Rock = Lithology::Limestone;
    gp.Count = 18;
    gp.Spread = 1.8f;
    gp.Transport = 0.6f;

    const GeoloMeshData cluster = BuildGeoloGravelCluster(gp);
    EXPECT_TRUE(cluster.IsValid());
    EXPECT_EQ(cluster.Audit.BoundaryEdges, 0u);
    EXPECT_GT(cluster.Audit.SignedVolume, 0.0);

    const GravelTileData tile = GenerateGravelTile(5u, Lithology::Sandstone, 32u, 1.0f, {0.04f, 0.06f});
    EXPECT_EQ(tile.Albedo.size(), 32u * 32u * 4u);
    EXPECT_EQ(tile.Normals.size(), 32u * 32u * 4u);
}

TEST(GeoloFormationTest, BasaltColumnWidthScalesWithCooling)
{
    EXPECT_GT(BasaltColumnWidth(0.0f), BasaltColumnWidth(0.5f));
    EXPECT_GT(BasaltColumnWidth(0.5f), BasaltColumnWidth(1.0f));
    EXPECT_NEAR(BasaltColumnWidth(0.0f), 0.6f, 1e-4f);
    EXPECT_NEAR(BasaltColumnWidth(1.0f), 0.3f, 1e-4f);
}

TEST(GeoloFormationTest, AllModesBuildValidClosedMeshes)
{
    for (uint8_t m = 0u; m < static_cast<uint8_t>(GeoloMode::Count); ++m)
    {
        FormationBuildParams p{};
        p.Mode = static_cast<GeoloMode>(m);
        p.Variant = 0u;
        p.Rock = (p.Mode == GeoloMode::Basalt) ? Lithology::Basalt
               : (p.Mode == GeoloMode::Tsingy ? Lithology::Karst
               : (p.Mode == GeoloMode::Tufa ? Lithology::Tufa : Lithology::Sandstone));
        p.Lod = LodTier::Far;
        p.Seed = 42u;
        p.GravelCount = 12;

        const GeoloMeshData mesh = BuildGeoloGeometry(p);
        ASSERT_TRUE(mesh.IsValid()) << GeoloModeLabel(p.Mode);
        EXPECT_EQ(mesh.Normals.size(), mesh.Positions.size()) << GeoloModeLabel(p.Mode);
        EXPECT_EQ(mesh.Colors.size(), mesh.Positions.size()) << GeoloModeLabel(p.Mode);
        EXPECT_EQ(mesh.Audit.BoundaryEdges, 0u) << GeoloModeLabel(p.Mode);
        EXPECT_EQ(mesh.Audit.WindingConflicts, 0u) << GeoloModeLabel(p.Mode);
        EXPECT_GT(mesh.Audit.SignedVolume, 0.0) << GeoloModeLabel(p.Mode);
    }
}

TEST(GeoloFormationTest, SurfaceTileGeneratorProducesValidMaps)
{
    for (uint8_t s = 0u; s < static_cast<uint8_t>(SurfaceType::Count); ++s)
    {
        const SurfaceTileData tile = GenerateSurfaceTile(static_cast<SurfaceType>(s), 32u, 421);
        EXPECT_EQ(tile.Albedo.size(), 32u * 32u * 4u);
        EXPECT_EQ(tile.NormalRoughness.size(), 32u * 32u * 4u);
        EXPECT_GT(tile.HeightRangeMeters[1], tile.HeightRangeMeters[0]);
    }
}

TEST(GeoloComponentTest, SanitizeAndHashAndMeshBuilder)
{
    Components::GeoloFormation comp{};
    comp.Mode = 250u;
    comp.Variant = 99u;
    comp.Rock = 200u;
    comp.Lod = 99u;
    comp.Process = std::numeric_limits<float>::quiet_NaN();
    comp.Weathering = 5.0f;
    comp.Transport = -2.0f;
    comp.ScaleX = -1.0f;
    comp.GravelCount = 9999;
    comp.Sanitize();

    EXPECT_LT(comp.Mode, static_cast<uint8_t>(GeoloMode::Count));
    EXPECT_LT(comp.Variant, VariantCountForMode(static_cast<GeoloMode>(comp.Mode)));
    EXPECT_LT(comp.Rock, static_cast<uint8_t>(Lithology::Count));
    EXPECT_LT(comp.Lod, static_cast<uint8_t>(LodTier::Count));
    EXPECT_GE(comp.Process, 0.0f);
    EXPECT_LE(comp.Process, 1.0f);
    EXPECT_FLOAT_EQ(comp.Weathering, 1.0f);
    EXPECT_FLOAT_EQ(comp.Transport, 0.0f);
    EXPECT_GE(comp.ScaleX, 0.1f);
    EXPECT_LE(comp.GravelCount, 160);

    comp.Mode = static_cast<uint8_t>(GeoloMode::Basalt);
    comp.Lod = static_cast<uint8_t>(LodTier::Far);
    const uint64_t h1 = HashGeoloFormation(comp);
    comp.Process = 0.85f;
    const uint64_t h2 = HashGeoloFormation(comp);
    EXPECT_NE(h1, h2);

    const GeoloCpuMeshOutput out = BuildGeoloFormationMesh(comp);
    ASSERT_NE(out.CpuMesh, nullptr);
    EXPECT_FALSE(out.CpuMesh->Vertices.empty());
    EXPECT_FALSE(out.CpuMesh->Indices.empty());
    EXPECT_EQ(out.Revision, h2);
}

} // namespace
} // namespace GameEngine::GeoloJs
