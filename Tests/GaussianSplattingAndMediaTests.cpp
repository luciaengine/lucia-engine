#include "Engine/GaussianSplatting/SplatSurfaceBaker.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatLodAndSort.h"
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

} // namespace
