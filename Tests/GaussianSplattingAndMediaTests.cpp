#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatLodAndSort.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Mathematics/Angle.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Particles/ParticleMediaGrid.h"

#include <cmath>
#include <cstring>
#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

void AppendLeFloat(std::vector<uint8>& out, float32 v)
{
    const size_t pos = out.size();
    out.resize(pos + sizeof(float32));
    std::memcpy(out.data() + pos, &v, sizeof(float32));
}

TEST(GaussianSplattingAndMediaTests, LoadsBinaryAndAsciiPlyEvaluatesShAndRoundtripsSog)
{
    // ASCII 3DGS PLY with 2 splats and SH degree 1
    const char* asciiPly =
        "ply\n"
        "format ascii 1.0\n"
        "element vertex 2\n"
        "property float x\n"
        "property float y\n"
        "property float z\n"
        "property float opacity\n"
        "property float scale_0\n"
        "property float scale_1\n"
        "property float scale_2\n"
        "property float rot_0\n"
        "property float rot_1\n"
        "property float rot_2\n"
        "property float rot_3\n"
        "property float f_dc_0\n"
        "property float f_dc_1\n"
        "property float f_dc_2\n"
        "property float f_rest_0\n"
        "property float f_rest_1\n"
        "property float f_rest_2\n"
        "property float f_rest_3\n"
        "property float f_rest_4\n"
        "property float f_rest_5\n"
        "property float f_rest_6\n"
        "property float f_rest_7\n"
        "property float f_rest_8\n"
        "end_header\n"
        "0 0 2 0.0 -1.0 -1.0 -1.0 2.0 0.0 0.0 0.0 1.0 0.0 -0.5 0.5 0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0\n"
        "1 2 5 2.0  0.0  0.0  0.0 1.0 0.0 1.0 0.0 0.0 1.0  0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0\n";

    std::string err;
    const GaussianSplatting::SplatCloud asciiCloud =
        GaussianSplatting::LoadSplatCloudFromPly(std::span<const uint8>(
            reinterpret_cast<const uint8*>(asciiPly), std::strlen(asciiPly)), &err);
    ASSERT_EQ(asciiCloud.Size(), 2u) << err;
    EXPECT_EQ(asciiCloud.ShDegree, 1u);
    EXPECT_NEAR(asciiCloud.Splats[0].Opacity, 0.5f, 1.0e-3f);
    EXPECT_NEAR(asciiCloud.Splats[0].Scale.x, std::exp(-1.0f), 1.0e-4f);
    EXPECT_NEAR(asciiCloud.Splats[0].Rotation.GetGLM().w, 1.0f, 1.0e-4f);

    // SH band 1 view dependence along +Y changes red channel vs -Y
    const Mathematics::Vector3 colPosY = asciiCloud.EvaluateColor(0, {0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 colNegY = asciiCloud.EvaluateColor(0, {0.0f, -1.0f, 0.0f});
    EXPECT_LT(colPosY.x, colNegY.x);

    // SOG compression & roundtrip
    const std::vector<uint8> sogBytes = GaussianSplatting::SaveSplatCloudToSog(asciiCloud);
    ASSERT_GT(sogBytes.size(), 12u);
    const GaussianSplatting::SplatCloud decodedSog = GaussianSplatting::LoadSplatCloudFromSog(sogBytes, &err);
    ASSERT_EQ(decodedSog.Size(), 2u) << err;
    EXPECT_NEAR(decodedSog.Splats[1].Position.x, 1.0f, 1.0e-2f);
    EXPECT_NEAR(decodedSog.Splats[1].Position.z, 5.0f, 1.0e-2f);
    EXPECT_NEAR(decodedSog.Splats[0].Opacity, 0.5f, 0.02f);

    // Binary-LE PLY test
    const char* binHeader =
        "ply\n"
        "format binary_little_endian 1.0\n"
        "element vertex 1\n"
        "property float x\n"
        "property float y\n"
        "property float z\n"
        "property float opacity\n"
        "property float scale_0\n"
        "property float scale_1\n"
        "property float scale_2\n"
        "property float rot_0\n"
        "property float rot_1\n"
        "property float rot_2\n"
        "property float rot_3\n"
        "property float f_dc_0\n"
        "property float f_dc_1\n"
        "property float f_dc_2\n"
        "end_header\n";
    std::vector<uint8> binPly(binHeader, binHeader + std::strlen(binHeader));
    const float32 vals[] = {2.0f, -1.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.2f, 0.3f, 0.4f};
    for (float32 v : vals) AppendLeFloat(binPly, v);

    const GaussianSplatting::SplatCloud binCloud = GaussianSplatting::LoadSplatCloudFromPly(binPly, &err);
    ASSERT_EQ(binCloud.Size(), 1u) << err;
    EXPECT_NEAR(binCloud.Splats[0].Position.z, 3.0f, 1.0e-5f);
    EXPECT_GT(binCloud.Splats[0].Opacity, 0.7f);
}

TEST(GaussianSplattingAndMediaTests, LodClustersAndReverseZSortBackToFrontOrdersCorrectly)
{
    GaussianSplatting::SplatCloud cloud;
    for (int i = 0; i < 64; ++i)
    {
        GaussianSplatting::SplatGaussian g;
        g.Position = {
            static_cast<float32>(i % 4) * 0.08f,
            static_cast<float32>((i / 4) % 4) * 0.08f,
            2.0f + static_cast<float32>(i / 16) * 0.8f};
        g.Scale = {0.1f, 0.1f, 0.1f};
        g.Opacity = 0.8f;
        cloud.Splats.push_back(g);
    }
    cloud.RecomputeBounds();

    const GaussianSplatting::SplatLodChain lod = GaussianSplatting::BuildSplatLodChain(cloud, 4u, 0.25f);
    ASSERT_GE(lod.Levels.size(), 2u);
    EXPECT_EQ(lod.Levels[0].Size(), 64u);
    EXPECT_LT(lod.Levels.back().Size(), lod.Levels[0].Size());

    const Mathematics::Matrix4x4 view =
        Mathematics::MakeLookAtLH({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});
    const Mathematics::Matrix4x4 proj =
        Mathematics::MakePerspectiveLH_ZO_ReverseZ(Mathematics::ToRadians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);

    const std::vector<GaussianSplatting::ProjectedSplat2D> sorted =
        GaussianSplatting::SortSplatsBackToFront(cloud, {0.0f, 0.0f, 0.0f}, view, proj, 1280u, 720u, 0.1f);
    ASSERT_EQ(sorted.size(), 64u);
    for (size_t i = 1; i < sorted.size(); ++i)
    {
        EXPECT_LE(sorted[i - 1].DepthNdcReverseZ, sorted[i].DepthNdcReverseZ + 1.0e-6f);
        EXPECT_GE(sorted[i - 1].ViewDepth, sorted[i].ViewDepth - 1.0e-5f);
        EXPECT_GT(sorted[i].RadiusPx, 0.0f);
    }
}

TEST(GaussianSplattingAndMediaTests, SplatSurfaceBakerExtractsValidMeshFromGaussianCluster)
{
    GaussianSplatting::SplatCloud cloud;
    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            for (int z = -1; z <= 1; ++z)
            {
                GaussianSplatting::SplatGaussian g;
                g.Position = {x * 0.22f, y * 0.22f, z * 0.22f};
                g.Scale = {0.25f, 0.25f, 0.25f};
                g.Opacity = 0.9f;
                cloud.Splats.push_back(g);
            }
        }
    }
    cloud.RecomputeBounds();

    SplatSurfaceBakeParams bakeParams;
    bakeParams.VoxelSizeMeters = 0.12f;
    bakeParams.IsoDensity = 0.35f;
    bakeParams.MaxGridDim = 48u;

    const Mesh baked = BakeSplatSurfaceMesh(cloud, bakeParams);
    ASSERT_FALSE(baked.Vertices.empty());
    ASSERT_GE(baked.Indices.size(), 36u);
    EXPECT_LT(baked.MinBounds[0], -0.2f);
    EXPECT_GT(baked.MaxBounds[0],  0.2f);
}

TEST(GaussianSplattingAndMediaTests, ParticleMediaGridRaymarchesBeerLambertTransmittance)
{
    Rendering::ParticleMediaParams params;
    params.BoundsMin = {-4.0f, -4.0f, 2.0f};
    params.BoundsMax = { 4.0f,  4.0f, 10.0f};
    params.ResX = params.ResY = params.ResZ = 16u;
    params.ExtinctionCoeff = 1.5f;
    params.ScatteringAlbedo = 0.85f;
    params.RaymarchSteps = 32u;

    Rendering::ParticleMediaGrid grid(params);
    grid.SplatParticle({0.0f, 0.0f, 6.0f}, 2.2f, 1.8f, {0.9f, 0.85f, 0.8f});
    EXPECT_GT(grid.SampleDensity({0.0f, 0.0f, 6.0f}), 1.0f);

    // Ray through particle cloud attenuates transmittance and gathers forward scattering.
    const Rendering::ParticleMediaRaymarchResult throughCloud =
        grid.RaymarchMedia({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f,
                           {0.3f, 0.9f, 0.2f}, {3.0f, 3.0f, 2.8f});
    EXPECT_GT(throughCloud.Transmittance, 0.0f);
    EXPECT_LT(throughCloud.Transmittance, 0.9f);
    EXPECT_GT(throughCloud.InScatteredRadiance.x, 0.01f);

    // Ray missing cloud completely has full transmittance = 1.0 and zero scattering.
    const Rendering::ParticleMediaRaymarchResult missCloud =
        grid.RaymarchMedia({10.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 20.0f,
                           {0.3f, 0.9f, 0.2f}, {3.0f, 3.0f, 2.8f});
    EXPECT_NEAR(missCloud.Transmittance, 1.0f, 1.0e-5f);
    EXPECT_NEAR(missCloud.InScatteredRadiance.Length(), 0.0f, 1.0e-5f);
}

TEST(GaussianSplattingAndMediaTests, OccupancyGridPicksNearestClusterAndExtractsCompactBoxes)
{
    GaussianSplatting::SplatCloud cloud;
    auto addSplat = [&](const Mathematics::Vector3& pos, const Mathematics::Vector3& shDc, float32 opacity = 0.9f)
    {
        GaussianSplatting::SplatGaussian g;
        g.Position = pos;
        g.Scale = {0.1f, 0.1f, 0.1f};
        g.Opacity = opacity;
        g.ShDc = shDc;
        cloud.Splats.push_back(g);
    };

    // Near contiguous bar (4 adjacent voxels along X) at z = 2.0
    for (int i = 0; i < 4; ++i)
        addSplat({0.1f + i * 0.25f, 0.6f, 2.05f}, {1.0f, -1.0f, -1.0f});

    // Far cluster behind it at z = 6.0
    addSplat({0.1f, 0.6f, 6.05f}, {-1.0f, -1.0f, 1.0f});
    // Low-opacity splat should be filtered out
    addSplat({0.1f, 0.6f, 0.55f}, {0.0f, 0.0f, 0.0f}, 0.01f);
    cloud.RecomputeBounds();

    const GaussianSplatting::SplatOccupancyGrid grid =
        GaussianSplatting::SplatOccupancyGrid::Build(cloud, 0.25f, 0.05f);
    EXPECT_EQ(grid.Cells.size(), 5u);

    float32 hitDist = 0.0f;
    const std::optional<uint32> hit =
        grid.PickCell(Mathematics::Ray3D{{0.12f, 0.62f, 0.0f}, {0.0f, 0.0f, 1.0f}}, &hitDist);
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(grid.Cells[*hit].Cell.Z, 8);
    EXPECT_NEAR(hitDist, 2.0f, 0.05f);

    const std::optional<uint32> miss =
        grid.PickCell(Mathematics::Ray3D{{5.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 1.0f}});
    EXPECT_FALSE(miss.has_value());

    const std::vector<Mathematics::AABB> boxes = grid.ExtractCollisionBoxes(64u);
    ASSERT_EQ(boxes.size(), 2u) << "four contiguous X voxels should merge into one box";
    EXPECT_NEAR(boxes[0].max.x - boxes[0].min.x, 1.0f, 1.0e-4f);
}

TEST(GaussianSplattingAndMediaTests, GrowConnectedRegionIsolatesObjectFromGroundAndColorNeighbors)
{
    GaussianSplatting::SplatCloud cloud;
    auto addSplat = [&](const Mathematics::Vector3& pos, const Mathematics::Vector3& shDc)
    {
        GaussianSplatting::SplatGaussian g;
        g.Position = pos;
        g.Scale = {0.1f, 0.1f, 0.1f};
        g.Opacity = 0.95f;
        g.ShDc = shDc;
        cloud.Splats.push_back(g);
    };

    // Ground plane (y = 0.05) in muted brown/grey
    for (int x = -1; x <= 2; ++x)
        addSplat({x * 0.25f + 0.1f, 0.05f, 0.1f}, {0.0f, 0.0f, 0.0f});

    // Vertical green pillar rising directly above (x = 0)
    const size_t pillarStart = cloud.Splats.size();
    for (int y = 1; y <= 3; ++y)
        addSplat({0.1f, y * 0.25f + 0.05f, 0.1f}, {-1.2f, 1.4f, -1.2f});

    // Touching red box at (x = 1, y = 1) should be rejected by color stopping
    addSplat({0.35f, 0.30f, 0.1f}, {1.6f, -1.4f, -1.4f});
    cloud.RecomputeBounds();

    const GaussianSplatting::SplatOccupancyGrid grid =
        GaussianSplatting::SplatOccupancyGrid::Build(cloud, 0.25f, 0.05f);
    const std::optional<uint32> seed =
        grid.PickCell(Mathematics::Ray3D{{0.12f, 0.55f, -1.0f}, {0.0f, 0.0f, 1.0f}});
    ASSERT_TRUE(seed.has_value());

    GaussianSplatting::SplatRegionGrowParams params;
    params.StopAtGroundPlane = true;
    params.GroundY = 0.0f;
    params.GroundMarginMeters = 0.25f;
    params.MaxColorDistance = 0.35f;

    const GaussianSplatting::SplatRegionSelection sel =
        GaussianSplatting::GrowConnectedRegion(grid, *seed, params);
    EXPECT_EQ(sel.CellIndices.size(), 3u);
    EXPECT_EQ(sel.SplatIndices.size(), 3u);
    for (uint32 idx : sel.SplatIndices)
    {
        EXPECT_GE(idx, pillarStart);
        EXPECT_LT(idx, pillarStart + 3u);
    }
    EXPECT_NEAR(sel.Pivot.y, 0.25f, 1.0e-4f);
}

TEST(GaussianSplattingAndMediaTests, RegionTableTransformsHidesAndDuplicatesRegions)
{
    GaussianSplatting::SplatCloud cloud;
    auto addSplat = [&](const Mathematics::Vector3& pos)
    {
        GaussianSplatting::SplatGaussian g;
        g.Position = pos;
        g.Scale = {0.2f, 0.3f, 0.4f};
        g.Opacity = 0.8f;
        cloud.Splats.push_back(g);
    };

    // Background splat (index 0) and two object splats (indices 1, 2)
    addSplat({-5.0f, 0.0f, 0.0f});
    addSplat({1.0f, 0.0f, 0.0f});
    addSplat({2.0f, 0.0f, 0.0f});
    cloud.RecomputeBounds();

    GaussianSplatting::SplatRegionSelection sel;
    sel.SplatIndices = {1u, 2u};
    sel.Pivot = {1.0f, 0.0f, 0.0f};

    GaussianSplatting::SplatRegionTable table;
    const uint32 regId = table.CreateRegionFromSelection(cloud, sel);
    EXPECT_EQ(regId, 1u);

    // Rotate +90 deg around Y about Pivot (1, 0, 0), non-uniform scale X by 2, translate by (3, 1, 0)
    GaussianSplatting::SplatRegionTransform xform;
    xform.Pivot = {1.0f, 0.0f, 0.0f};
    xform.Translation = {3.0f, 1.0f, 0.0f};
    xform.Scale = {2.0f, 1.0f, 1.0f};
    xform.Rotation = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, Mathematics::ToRadians(90.0f));
    xform.OpacityScale = 0.5f;
    table.SetRegionTransform(regId, xform);

    // Duplicate region at offset (0, 0, 5)
    const uint32 dupId = table.DuplicateRegion(cloud, regId, {0.0f, 0.0f, 5.0f});
    EXPECT_EQ(dupId, 2u);
    EXPECT_EQ(cloud.Size(), 5u);

    const GaussianSplatting::SplatCloud baked = table.BakeTransformedCloud(cloud);
    ASSERT_EQ(baked.Size(), 5u);
    // Background untouched
    EXPECT_NEAR(baked.Splats[0].Position.x, -5.0f, 1.0e-4f);
    // Splat 2 started at +1 along X from pivot; scaled to +2, rotated +90 deg around Y -> (0, 0, -2),
    // shifted to pivot+translation (4, 1, 0) => (4, 1, -2)
    EXPECT_NEAR(baked.Splats[2].Position.x, 4.0f, 1.0e-4f);
    EXPECT_NEAR(baked.Splats[2].Position.y, 1.0f, 1.0e-4f);
    EXPECT_NEAR(baked.Splats[2].Position.z, -2.0f, 1.0e-4f);
    EXPECT_NEAR(baked.Splats[2].Scale.x, 0.4f, 1.0e-4f);
    EXPECT_NEAR(baked.Splats[2].Opacity, 0.4f, 1.0e-4f);
    // Duplicate offset by +5 Z
    EXPECT_NEAR(baked.Splats[4].Position.z, 3.0f, 1.0e-4f);

    // Hiding region 1 drops its 2 splats during bake
    table.SetRegionVisible(regId, false);
    const GaussianSplatting::SplatCloud hiddenBake = table.BakeTransformedCloud(cloud);
    EXPECT_EQ(hiddenBake.Size(), 3u);
}

TEST(GaussianSplattingAndMediaTests, SaveAndLoadSplatRegionTableRoundTrip)
{
    GaussianSplatting::SplatRegionTable original;
    original.SplatRegionIds = {0u, 1u, 1u, 2u, 0u};

    GaussianSplatting::SplatRegionTransform r1;
    r1.Translation = {1.5f, -2.0f, 3.25f};
    r1.Rotation = Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, Mathematics::ToRadians(45.0f));
    r1.Scale = {1.2f, 0.8f, 2.0f};
    r1.Pivot = {0.5f, 1.0f, -0.5f};
    r1.OpacityScale = 0.65f;
    r1.Visible = false;
    original.Regions.push_back(r1);

    GaussianSplatting::SplatRegionTransform r2;
    r2.Translation = {-4.0f, 0.0f, 2.0f};
    r2.Visible = true;
    original.Regions.push_back(r2);

    const std::vector<uint8> bytes = GaussianSplatting::SaveSplatRegionTable(original);
    ASSERT_GT(bytes.size(), 16u);

    GaussianSplatting::SplatRegionTable loaded;
    std::string err;
    ASSERT_TRUE(GaussianSplatting::LoadSplatRegionTable(bytes, loaded, &err)) << err;
    ASSERT_EQ(loaded.Regions.size(), 3u);
    ASSERT_EQ(loaded.SplatRegionIds, original.SplatRegionIds);
    EXPECT_NEAR(loaded.Regions[1].Translation.x, 1.5f, 1.0e-5f);
    EXPECT_NEAR(loaded.Regions[1].Translation.y, -2.0f, 1.0e-5f);
    EXPECT_NEAR(loaded.Regions[1].Scale.z, 2.0f, 1.0e-5f);
    EXPECT_NEAR(loaded.Regions[1].Pivot.y, 1.0f, 1.0e-5f);
    EXPECT_NEAR(loaded.Regions[1].OpacityScale, 0.65f, 1.0e-5f);
    EXPECT_FALSE(loaded.Regions[1].Visible);
    EXPECT_TRUE(loaded.Regions[2].Visible);

    // Reject malformed header
    std::vector<uint8> bad = bytes;
    bad[0] = 'X';
    EXPECT_FALSE(GaussianSplatting::LoadSplatRegionTable(bad, loaded, &err));
}

TEST(GaussianSplattingAndMediaTests, EntityRegionTableStoreSetsGetsAndClears)
{
    using Engine::Renderer::GaussianSplatExtractionSystem;
    constexpr uint64 kWorldId = 9001u;
    constexpr uint64 kEntityBits = 42u;

    GaussianSplatExtractionSystem::ClearEntityRegionTable(kWorldId, kEntityBits);
    EXPECT_EQ(GaussianSplatExtractionSystem::GetEntityRegionTable(kWorldId, kEntityBits), nullptr);

    auto table = std::make_shared<GaussianSplatting::SplatRegionTable>();
    table->SplatRegionIds = {0u, 1u};
    table->Regions.push_back(GaussianSplatting::SplatRegionTransform{});
    auto cloud = std::make_shared<GaussianSplatting::SplatCloud>();
    cloud->Splats.resize(2u);

    GaussianSplatExtractionSystem::SetEntityCloudOverride(kWorldId, kEntityBits, cloud, table);
    EXPECT_EQ(GaussianSplatExtractionSystem::GetEntityRegionTable(kWorldId, kEntityBits), table);
    EXPECT_EQ(GaussianSplatExtractionSystem::GetEntityCloudOverride(kWorldId, kEntityBits), cloud);

    GaussianSplatExtractionSystem::ClearEntityRegionTable(kWorldId, kEntityBits);
    EXPECT_EQ(GaussianSplatExtractionSystem::GetEntityRegionTable(kWorldId, kEntityBits), nullptr);
    EXPECT_EQ(GaussianSplatExtractionSystem::GetEntityCloudOverride(kWorldId, kEntityBits), nullptr);
}

TEST(GaussianSplattingAndMediaTests, DemoSplatSceneBuildsAndIsolatesWatchtowerFromGround)
{
    const GaussianSplatting::SplatCloud demo = GaussianSplatting::BuildDemoSplatScene();
    ASSERT_GT(demo.Size(), 2000u);

    const GaussianSplatting::SplatOccupancyGrid grid =
        GaussianSplatting::SplatOccupancyGrid::Build(demo, 0.25f, 0.05f);
    const std::optional<uint32> seed =
        grid.PickCell(Mathematics::Ray3D{{-1.6f, 1.8f, -6.0f}, {0.0f, 0.0f, 1.0f}});
    ASSERT_TRUE(seed.has_value());

    GaussianSplatting::SplatRegionGrowParams params;
    params.StopAtGroundPlane = true;
    params.GroundY = 0.0f;
    params.GroundMarginMeters = 0.20f;
    params.MaxColorDistance = 0.35f;

    const GaussianSplatting::SplatRegionSelection sel =
        GaussianSplatting::GrowConnectedRegion(grid, *seed, params);
    EXPECT_GT(sel.SplatIndices.size(), 100u);
    EXPECT_LT(sel.SplatIndices.size(), 800u) << "tower selection should not swallow ground or trees";
    EXPECT_NEAR(sel.Pivot.x, -1.6f, 0.35f);
    EXPECT_NEAR(sel.Pivot.z, 0.0f, 0.35f);
    EXPECT_GT(sel.Bounds.min.y, 0.1f);
}

TEST(GaussianSplattingAndMediaTests, SortSplatsUsesYDownEwaJacobianAndBoundsRadius)
{
    GaussianSplatting::SplatCloud cloud;
    // 1. Anisotropic splat tilted +45 deg around +Z (elongated along +X/+Y in world -> +X/-Y in Y-down pixels)
    GaussianSplatting::SplatGaussian tilted;
    tilted.Position = {0.0f, 0.0f, 5.0f};
    tilted.Scale = {0.8f, 0.15f, 0.15f};
    tilted.Rotation = Mathematics::Quaternion::FromAxisAngle({0.0f, 0.0f, 1.0f}, Mathematics::ToRadians(45.0f));
    tilted.Opacity = 0.9f;
    cloud.Splats.push_back(tilted);

    // 2. Huge splat right in front of the camera -> RadiusPx must be clamped to max viewport dimension
    GaussianSplatting::SplatGaussian huge;
    huge.Position = {0.0f, 0.0f, 1.5f};
    huge.Scale = {20.0f, 20.0f, 1.0f};
    huge.Rotation = Mathematics::Quaternion::Identity();
    huge.Opacity = 0.9f;
    cloud.Splats.push_back(huge);

    // 3. Far off-screen splat -> must be culled by frustum bounds
    GaussianSplatting::SplatGaussian offscreen;
    offscreen.Position = {10.0f, 0.0f, 0.5f};
    offscreen.Scale = {0.5f, 0.5f, 0.5f};
    offscreen.Rotation = Mathematics::Quaternion::Identity();
    offscreen.Opacity = 0.9f;
    cloud.Splats.push_back(offscreen);
    cloud.RecomputeBounds();

    const Mathematics::Matrix4x4 view = Mathematics::Matrix4x4::LookAt({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f});
    const Mathematics::Matrix4x4 proj = Mathematics::Matrix4x4::PerspectiveReverseZ(Mathematics::ToRadians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    constexpr uint32 kW = 1280u;
    constexpr uint32 kH = 720u;

    const auto sorted = GaussianSplatting::SortSplatsBackToFront(cloud, {0.0f, 0.0f, 0.0f}, view, proj, kW, kH, 0.1f);
    ASSERT_EQ(sorted.size(), 2u);

    // Reverse-Z back-to-front: tilted (z=5) sorts before huge (z=1.5)
    EXPECT_EQ(sorted[0].SourceIndex, 0u);
    EXPECT_GT(sorted[0].ConicInvCov2D.y, 0.0f)
        << "Y-down EWA Jacobian must produce positive off-diagonal conic for +45 deg XY splat";

    EXPECT_EQ(sorted[1].SourceIndex, 1u);
    EXPECT_LE(sorted[1].RadiusPx, static_cast<float32>(std::max(kW, kH)));
}

TEST(GaussianSplattingAndMediaTests, DemoSplatSceneProducesElevatedShadowProxyBoxesAcrossDuplicate)
{
    auto elevatedVolume = [](const GaussianSplatting::SplatCloud& cloud) -> float32
    {
        const GaussianSplatting::SplatOccupancyGrid grid =
            GaussianSplatting::SplatOccupancyGrid::Build(cloud, 0.25f, 0.05f);
        float32 vol = 0.0f;
        for (const Mathematics::AABB& b : grid.ExtractCollisionBoxes(48u))
        {
            if (b.max.y <= 0.24f)
                continue;
            const float32 minY = std::max(b.min.y, 0.0f);
            vol += (b.max.x - b.min.x) * (b.max.y - minY) * (b.max.z - b.min.z);
        }
        return vol;
    };

    GaussianSplatting::SplatCloud demo = GaussianSplatting::BuildDemoSplatScene();
    const float32 baseVol = elevatedVolume(demo);
    EXPECT_GT(baseVol, 1.0f);

    const GaussianSplatting::SplatOccupancyGrid grid =
        GaussianSplatting::SplatOccupancyGrid::Build(demo, 0.25f, 0.05f);
    const std::optional<uint32> seed =
        grid.PickCell(Mathematics::Ray3D{{-1.6f, 1.8f, -6.0f}, {0.0f, 0.0f, 1.0f}});
    ASSERT_TRUE(seed.has_value());
    const GaussianSplatting::SplatRegionSelection sel =
        GaussianSplatting::GrowConnectedRegion(grid, *seed);
    GaussianSplatting::SplatRegionTable table;
    const uint32 rid = table.CreateRegionFromSelection(demo, sel);
    table.DuplicateRegion(demo, rid, {-3.5f, 0.0f, 0.0f});

    const float32 dupVol = elevatedVolume(table.BakeTransformedCloud(demo));
    EXPECT_GT(dupVol, baseVol * 1.25f);
}

} // namespace
