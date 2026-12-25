#include <gtest/gtest.h>

#include "Engine/Rendering/HeightMaxSlabBuilder.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSsboLayout.h"
#include "AssetCore/GUID.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
using GameEngine::Engine::Renderer::BuildHeightMaxSlabFromBc4;
using GameEngine::Engine::Renderer::BuildHeightMaxSlabFromRgba32f;
using GameEngine::Engine::Renderer::BuildHeightMaxSlabFromRgba8;
using GameEngine::Engine::Renderer::HeightMaxSlabData;
using GameEngine::Engine::Renderer::kHeightMaxSlabDimension;
using GameEngine::Engine::Renderer::kHeightMaxSlabIndexOffset;
using GameEngine::Engine::Renderer::kMaterialEntryStride;
using GameEngine::Engine::Renderer::kVirtualMaterialBundleIdOffset;
} // namespace

TEST(HeightMaxSlabTests, Rgba8SpikeDilatesToroidallyAcrossAllBoundaries)
{
    constexpr uint32_t w = 64u;
    constexpr uint32_t h = 64u;
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u, 0u);
    // Corner spike at (0, 0) must dilate to (63, 63), (63, 0), (0, 63), (1, 1), etc.
    rgba[0] = 200u;

    const HeightMaxSlabData slab = BuildHeightMaxSlabFromRgba8(rgba.data(), w, h);
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const uint32_t nx = static_cast<uint32_t>((dx + 64) & 63);
            const uint32_t ny = static_cast<uint32_t>((dy + 64) & 63);
            EXPECT_EQ(slab[ny * kHeightMaxSlabDimension + nx], 200u) << "dx=" << dx << " dy=" << dy;
        }
    }
    EXPECT_EQ(slab[2u * kHeightMaxSlabDimension + 2u], 0u);
    EXPECT_EQ(slab[32u * kHeightMaxSlabDimension + 32u], 0u);
}

TEST(HeightMaxSlabTests, SmallAndInvalidInputsStayConservative)
{
    // 4x4 input must cover every cell of the 64x64 slab without leaving holes.
    std::vector<uint8_t> smallRgba(4u * 4u * 4u, 128u);
    const HeightMaxSlabData smallSlab = BuildHeightMaxSlabFromRgba8(smallRgba.data(), 4u, 4u);
    for (uint8_t v : smallSlab)
        EXPECT_EQ(v, 128u);

    // Invalid inputs fall back to all 255 (never skip empty space unsafely).
    const HeightMaxSlabData bad = BuildHeightMaxSlabFromRgba8(nullptr, 0u, 0u);
    for (uint8_t v : bad)
        EXPECT_EQ(v, 255u);
}

TEST(HeightMaxSlabTests, Rgba32fUsesCeilingQuantizationForConservativeness)
{
    constexpr uint32_t w = 64u;
    constexpr uint32_t h = 64u;
    std::vector<float> rgba(static_cast<size_t>(w) * h * 4u, 0.0f);
    // Just above 100/255 must round UP to 101 so the slab never under-estimates the surface.
    rgba[(10u * w + 10u) * 4u] = 100.01f / 255.0f;

    const HeightMaxSlabData slab = BuildHeightMaxSlabFromRgba32f(rgba.data(), w, h);
    EXPECT_EQ(slab[10u * kHeightMaxSlabDimension + 10u], 101u);
}

TEST(HeightMaxSlabTests, Bc4HandlesEightValueAndSixValueSpecialMaxModes)
{
    // 8-value block (e0 > e1): max is e0.
    std::array<uint8_t, 8> blk8{};
    blk8[0] = 180u;
    blk8[1] = 40u;
    const HeightMaxSlabData slab8 = BuildHeightMaxSlabFromBc4(blk8.data(), blk8.size(), 4u, 4u);
    EXPECT_EQ(slab8[0], 180u);

    // 6-value block (e0 <= e1) without index 7: max is e1.
    std::array<uint8_t, 8> blk6NoMax{};
    blk6NoMax[0] = 20u;
    blk6NoMax[1] = 120u;
    const HeightMaxSlabData slab6NoMax = BuildHeightMaxSlabFromBc4(blk6NoMax.data(), blk6NoMax.size(), 4u, 4u);
    EXPECT_EQ(slab6NoMax[0], 120u);

    // 6-value block (e0 <= e1) with index 7 (0b111) in texel 0: literal max is 255.
    std::array<uint8_t, 8> blk6Max{};
    blk6Max[0] = 20u;
    blk6Max[1] = 120u;
    blk6Max[2] = 0x07u;
    const HeightMaxSlabData slab6Max = BuildHeightMaxSlabFromBc4(blk6Max.data(), blk6Max.size(), 4u, 4u);
    EXPECT_EQ(slab6Max[0], 255u);
}

TEST(HeightMaxSlabTests, MaterialSsboLayoutFitsInsideExistingStrideAndDefaultsToWhite)
{
    EXPECT_EQ(kMaterialEntryStride % 16u, 0u);
    EXPECT_LE(kHeightMaxSlabIndexOffset + sizeof(uint32_t), kMaterialEntryStride);
    EXPECT_EQ(kMaterialEntryStride, ((kVirtualMaterialBundleIdOffset + sizeof(uint32_t) + 15u) & ~15u));

    GameEngine::Engine::Renderer::Material mat =
        GameEngine::Engine::Renderer::Material::TestFactory::Create(
            GameEngine::GUID::Generate(), "HeightMaxSlabTest", 0u);
    mat.InitBindlessDefaults(11u, 12u, 13u);
    EXPECT_EQ(mat.GetHeightMaxSlabIndex(), 11u);
    mat.SetHeightMaxSlabIndex(42u);
    EXPECT_EQ(mat.GetHeightMaxSlabIndex(), 42u);
}
