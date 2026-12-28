#include <gtest/gtest.h>

#include "CBTTerrain/TerrainHoleMask.h"
#include "GlslShim.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
using GameEngine::CBTTerrain::CBTHoleMaskParams;
using GameEngine::CBTTerrain::TerrainHoleMask;
using GameEngine::CBTTerrain::TerrainHoleMaskDesc;
using GameEngine::Mathematics::WorldPosition;

namespace Shader
{
using GameEngine::GlslShim::clamp;
using GameEngine::GlslShim::uint;
using GameEngine::GlslShim::vec2;
#include "CBTHoleMaskExtracted.h"
} // namespace Shader

TerrainHoleMask MakeTestMask(WorldPosition origin = {0.0, 0.0, 0.0}, double size = 64.0, uint32_t res = 64u)
{
    TerrainHoleMaskDesc desc{};
    desc.WorldOrigin = origin;
    desc.SizeX = size;
    desc.SizeZ = size;
    desc.Width = res;
    desc.Height = res;
    TerrainHoleMask mask;
    EXPECT_TRUE(mask.Initialize(desc));
    mask.ClearDirtyRegion();
    return mask;
}
} // namespace

TEST(TerrainHoleMask, RejectsInvalidDescriptor)
{
    TerrainHoleMask mask;
    EXPECT_FALSE(mask.Initialize({}));
    EXPECT_FALSE(mask.Initialize({.WorldOrigin = {0.0, 0.0, 0.0}, .SizeX = -10.0, .SizeZ = 10.0, .Width = 8u, .Height = 8u}));
    EXPECT_FALSE(mask.Initialize({.WorldOrigin = {0.0, 0.0, 0.0}, .SizeX = 10.0, .SizeZ = 10.0, .Width = 0u, .Height = 8u}));
    EXPECT_FALSE(mask.Initialize({.WorldOrigin = {0.0, 0.0, 0.0}, .SizeX = 10.0, .SizeZ = 10.0, .Width = 16384u, .Height = 8u}));
    EXPECT_FALSE(mask.IsInitialized());
}

TEST(TerrainHoleMask, RectStampAndDirtyBoundsAndRepair)
{
    TerrainHoleMask mask = MakeTestMask();
    EXPECT_FALSE(mask.HasDirtyRegion());
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(20.0, 24.0));

    ASSERT_TRUE(mask.StampRect({16.0, 0.0, 20.0}, {24.0, 0.0, 28.0}, true));
    EXPECT_TRUE(mask.HasAnyCutout());
    EXPECT_TRUE(mask.HasDirtyRegion());

    const auto& dirty = mask.GetDirtyRegion();
    EXPECT_EQ(dirty.MinX, 16u);
    EXPECT_EQ(dirty.MaxX, 23u);
    EXPECT_EQ(dirty.MinZ, 20u);
    EXPECT_EQ(dirty.MaxZ, 27u);
    EXPECT_EQ(dirty.Width(), 8u);
    EXPECT_EQ(dirty.Height(), 8u);

    const auto uvBounds = mask.GetDirtyUvBounds();
    EXPECT_NEAR(uvBounds.X, 16.0f / 64.0f, 1e-5f);
    EXPECT_NEAR(uvBounds.Y, 20.0f / 64.0f, 1e-5f);
    EXPECT_NEAR(uvBounds.Right(), 24.0f / 64.0f, 1e-5f);
    EXPECT_NEAR(uvBounds.Bottom(), 28.0f / 64.0f, 1e-5f);

    EXPECT_TRUE(mask.IsHoleAtWorldXZ(20.0, 24.0));
    EXPECT_TRUE(mask.IsHoleAtWorldXZ(WorldPosition{16.5, 12.0, 20.5}));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(14.0, 24.0));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(-5.0, 24.0));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(100.0, 24.0));

    // Re-stamping the exact same rect changes no texels and leaves dirty region empty.
    mask.ClearDirtyRegion();
    EXPECT_FALSE(mask.StampRect({16.0, 0.0, 20.0}, {24.0, 0.0, 28.0}, true));
    EXPECT_FALSE(mask.HasDirtyRegion());

    // Repairing the cutout restores solid ground and tracks dirty bounds again.
    EXPECT_TRUE(mask.StampRect({16.0, 0.0, 20.0}, {24.0, 0.0, 28.0}, false));
    EXPECT_FALSE(mask.HasAnyCutout());
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(20.0, 24.0));
    EXPECT_EQ(mask.GetDirtyRegion().Width(), 8u);
    EXPECT_EQ(mask.GetDirtyRegion().Height(), 8u);
}

TEST(TerrainHoleMask, CircleStampAtLargeWorldCoordinates)
{
    const WorldPosition origin{10'000'000.0, 0.0, -25'000'000.0};
    TerrainHoleMask mask = MakeTestMask(origin, 128.0, 128u);

    const WorldPosition center{origin.X + 64.5, 42.0, origin.Z + 80.5};
    ASSERT_TRUE(mask.StampCircle(center, 8.0, true));

    EXPECT_TRUE(mask.IsHoleAtWorldXZ(center.X, center.Z));
    EXPECT_TRUE(mask.IsHoleAtWorldXZ(center.X + 6.0, center.Z));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(center.X + 9.5, center.Z));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(center.X + 6.5, center.Z + 6.5)); // distance ~9.19 > 8

    const auto& dirty = mask.GetDirtyRegion();
    EXPECT_FALSE(dirty.IsEmpty());
    EXPECT_LE(dirty.Width(), 18u);
    EXPECT_LE(dirty.Height(), 18u);

    const CBTHoleMaskParams params = mask.BuildShaderParams(true);
    EXPECT_EQ(params.Enabled, 1u);
    EXPECT_EQ(params.Width, 128u);
    EXPECT_EQ(params.Height, 128u);
    EXPECT_FLOAT_EQ(params.Threshold, 0.5f);
}

TEST(TerrainHoleMask, CapsulePortalStampCarvesTunnelOpening)
{
    TerrainHoleMask mask = MakeTestMask({0.0, 0.0, 0.0}, 64.0, 64u);
    const WorldPosition start{10.5, 2.0, 32.5};
    const WorldPosition end{30.5, -6.0, 32.5};
    ASSERT_TRUE(mask.StampCapsulePortal(start, end, 4.0, true));

    // Midpoint and rounded end-caps are cut out.
    EXPECT_TRUE(mask.IsHoleAtWorldXZ(20.5, 32.5));
    EXPECT_TRUE(mask.IsHoleAtWorldXZ(20.5, 35.5));
    EXPECT_TRUE(mask.IsHoleAtWorldXZ(7.5, 32.5));
    EXPECT_TRUE(mask.IsHoleAtWorldXZ(33.5, 32.5));

    // Outside capsule radius and beyond end-cap remains solid.
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(20.5, 37.5));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(5.5, 32.5));
    EXPECT_FALSE(mask.IsHoleAtWorldXZ(35.5, 32.5));

    const auto& dirty = mask.GetDirtyRegion();
    EXPECT_GE(dirty.MinX, 6u);
    EXPECT_LE(dirty.MaxX, 34u);
    EXPECT_GE(dirty.MinZ, 28u);
    EXPECT_LE(dirty.MaxZ, 36u);
}

TEST(TerrainHoleMask, ExtractedShaderDiscardMatchesCpuQuery)
{
    TerrainHoleMask mask = MakeTestMask({0.0, 0.0, 0.0}, 64.0, 64u);
    ASSERT_TRUE(mask.StampCircle({32.5, 0.0, 32.5}, 10.0, true));

    for (float v : {-0.1f, 0.05f, 0.5f, 0.95f, 1.1f})
    {
        for (float u : {-0.1f, 0.05f, 0.5f, 0.95f, 1.1f})
        {
            const double wx = static_cast<double>(u) * 64.0;
            const double wz = static_cast<double>(v) * 64.0;
            const float sample = mask.SampleNormalizedAtUV(u, v);
            const bool cpuHole = mask.IsHoleAtWorldXZ(wx, wz);
            const bool gpuHole = Shader::CBT_HoleMaskShouldDiscardAtUV(
                Shader::vec2(u, v), sample, mask.GetThreshold(), 1u);
            EXPECT_EQ(gpuHole, cpuHole) << "uv=(" << u << ", " << v << ")";
            EXPECT_FALSE(Shader::CBT_HoleMaskShouldDiscardAtUV(
                Shader::vec2(u, v), sample, mask.GetThreshold(), 0u));
        }
    }
}

TEST(TerrainHoleMask, SurfaceShaderOptInGuardsZeroBindingsWhenDisabled)
{
#if defined(CBT_SHADER_SOURCE_DIR)
    const std::filesystem::path surfacePath = std::filesystem::path(CBT_SHADER_SOURCE_DIR) / "cbt_surface.glsl";
    const std::filesystem::path helperPath = std::filesystem::path(CBT_SHADER_SOURCE_DIR) / "cbt_hole_mask.glsl";
    std::ifstream surfaceFile(surfacePath);
    std::ifstream helperFile(helperPath);
    ASSERT_TRUE(surfaceFile.is_open());
    ASSERT_TRUE(helperFile.is_open());
    std::stringstream surfaceStream;
    std::stringstream helperStream;
    surfaceStream << surfaceFile.rdbuf();
    helperStream << helperFile.rdbuf();
    const std::string surfaceSrc = surfaceStream.str();
    const std::string helperSrc = helperStream.str();

    EXPECT_NE(surfaceSrc.find("#ifdef GE_CBT_HOLE_MASK"), std::string::npos);
    EXPECT_NE(surfaceSrc.find("#include \"cbt_hole_mask.glsl\""), std::string::npos);
    EXPECT_NE(surfaceSrc.find("CBT_SampleHoleMaskDiscard(sIn.uv0)"), std::string::npos);
    EXPECT_NE(helperSrc.find("layout(set = 2, binding = 38)"), std::string::npos);
    EXPECT_NE(helperSrc.find("layout(std140, set = 2, binding = 39)"), std::string::npos);
#endif
}
