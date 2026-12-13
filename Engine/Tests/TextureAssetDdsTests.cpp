// DDS loading: the committed fixtures of Engine/Tests/Fixtures/Dds (generate_fixture.py), their formats
// and mip chains, the decode for a device without BC sampling, and the refusal of damaged files.
// Headless: no GPU device.

#include <gtest/gtest.h>

#include "Assets/DdsLayout.h"
#include "Assets/TextureAsset.h"
#include "StagedTestPaths.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

using namespace GameEngine;

namespace
{

std::filesystem::path FixturePath(const char* name)
{
    return TestPaths::StagedRoot() / "Engine/Tests/Fixtures/Dds" / name;
}

std::vector<uint8> ReadFixture(const char* name)
{
    std::ifstream in(FixturePath(name), std::ios::binary);
    return std::vector<uint8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void ExpectChain(const TextureAsset& asset, const std::vector<TextureMipDesc>& expected)
{
    const auto& chain = asset.GetMipChain();
    ASSERT_EQ(chain.size(), expected.size());
    EXPECT_EQ(asset.GetMipmapLevels(), expected.size());
    EXPECT_EQ(asset.HasMipmaps(), expected.size() > 1);
    for (size_t level = 0; level < chain.size(); ++level)
    {
        EXPECT_EQ(chain[level].Offset, expected[level].Offset) << "level " << level;
        EXPECT_EQ(chain[level].Size, expected[level].Size) << "level " << level;
        EXPECT_EQ(chain[level].Width, expected[level].Width) << "level " << level;
        EXPECT_EQ(chain[level].Height, expected[level].Height) << "level " << level;
    }
    EXPECT_EQ(asset.GetDataSize(), chain.back().Offset + chain.back().Size);
}

// Restores the process-wide transcode target after each test. BC7 stands for a device with BC sampling.
class TextureAssetDdsTest : public ::testing::Test
{
protected:
    void SetUp() override { m_Previous = TextureAsset::GetGpuTranscodeTarget(); }
    void TearDown() override { TextureAsset::SetGpuTranscodeTarget(m_Previous); }

private:
    TextureGpuTranscodeTarget m_Previous{};
};

TEST_F(TextureAssetDdsTest, LoadsBlockCompressedFilesWithTheirMipChains)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::BC7);

    TextureAsset bc1(GUID::Null(), FixturePath("bc1_16x16_mips.dds"));
    ASSERT_TRUE(bc1.Load());
    EXPECT_EQ(bc1.GetFormat(), TextureFormat::BC1);
    EXPECT_EQ(bc1.GetWidth(), 16u);
    EXPECT_EQ(bc1.GetHeight(), 16u);
    EXPECT_EQ(bc1.GetColorSpace(), TextureColorSpace::Linear);
    ExpectChain(bc1, {{0, 128, 16, 16}, {128, 32, 8, 8}, {160, 8, 4, 4}, {168, 8, 2, 2}, {176, 8, 1, 1}});
    EXPECT_EQ(bc1.GetPixelData()[0], 0x00) << "the first block's color0 is 0xF800, little-endian";
    EXPECT_EQ(bc1.GetPixelData()[1], 0xF8);

    TextureAsset bc7(GUID::Null(), FixturePath("bc7_8x8_srgb_mips.dds"));
    ASSERT_TRUE(bc7.Load());
    EXPECT_EQ(bc7.GetFormat(), TextureFormat::BC7);
    EXPECT_EQ(bc7.GetWidth(), 8u);
    EXPECT_EQ(bc7.GetHeight(), 8u);
    EXPECT_EQ(bc7.GetColorSpace(), TextureColorSpace::SRGB);
    ExpectChain(bc7, {{0, 64, 8, 8}, {64, 16, 4, 4}, {80, 16, 2, 2}, {96, 16, 1, 1}});

    TextureAsset bc3(GUID::Null(), FixturePath("bc3_16x16_mips.dds"));
    ASSERT_TRUE(bc3.Load());
    EXPECT_EQ(bc3.GetFormat(), TextureFormat::BC3);
    EXPECT_EQ(bc3.GetChannels(), 4u);
    EXPECT_EQ(bc3.GetWidth(), 16u);
    EXPECT_EQ(bc3.GetHeight(), 16u);
    EXPECT_EQ(bc3.GetColorSpace(), TextureColorSpace::Linear);
    ExpectChain(bc3, {{0, 256, 16, 16}, {256, 64, 8, 8}, {320, 16, 4, 4}, {336, 16, 2, 2}, {352, 16, 1, 1}});
    const uint8 firstAlphaBlock[] = {252, 0};
    EXPECT_EQ(std::memcmp(bc3.GetPixelData(), firstAlphaBlock, 2), 0) << "level 0 starts with the alpha endpoints";
}

// The DX10 header names BC3 by DXGI 77 (BC3_UNORM) and 78 (BC3_UNORM_SRGB). BC3 and BC7 blocks are both 16 bytes,
// so the BC7 fixture with its DXGI format changed is a valid BC3 file.
TEST_F(TextureAssetDdsTest, LoadsDxgiBc3InBothColorSpaces)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::BC7);
    const std::vector<uint8> bc7 = ReadFixture("bc7_8x8_srgb_mips.dds");
    for (const auto& [dxgiFormat, colorSpace] : {std::pair{77u, TextureColorSpace::Linear}, std::pair{78u, TextureColorSpace::SRGB}})
    {
        std::vector<uint8> bytes = bc7;
        std::memcpy(bytes.data() + 128, &dxgiFormat, sizeof(dxgiFormat));
        TextureAsset bc3(GUID::Null(), "bc3.dds");
        ASSERT_TRUE(bc3.LoadFromData(bytes)) << "DXGI " << dxgiFormat;
        EXPECT_EQ(bc3.GetFormat(), TextureFormat::BC3) << "DXGI " << dxgiFormat;
        EXPECT_EQ(bc3.GetColorSpace(), colorSpace) << "DXGI " << dxgiFormat;
        ExpectChain(bc3, {{0, 64, 8, 8}, {64, 16, 4, 4}, {80, 16, 2, 2}, {96, 16, 1, 1}});
    }
}

TEST_F(TextureAssetDdsTest, LoadsUncompressedFilesAsRgba8)
{
    TextureAsset rgba(GUID::Null(), FixturePath("rgba8_8x4_mips.dds"));
    ASSERT_TRUE(rgba.Load());
    EXPECT_EQ(rgba.GetFormat(), TextureFormat::RGBA8);
    EXPECT_EQ(rgba.GetChannels(), 4u);
    EXPECT_EQ(rgba.GetWidth(), 8u);
    EXPECT_EQ(rgba.GetHeight(), 4u);
    ExpectChain(rgba, {{0, 128, 8, 4}, {128, 32, 4, 2}, {160, 8, 2, 1}, {168, 4, 1, 1}});
    const uint8 lastLevel[] = {13, 23, 33, 255};
    EXPECT_EQ(std::memcmp(rgba.GetPixelData() + 168, lastLevel, 4), 0);

    TextureAsset bgra(GUID::Null(), FixturePath("bgra8_legacy_2x2.dds"));
    ASSERT_TRUE(bgra.Load());
    EXPECT_EQ(bgra.GetFormat(), TextureFormat::RGBA8);
    ExpectChain(bgra, {{0, 16, 2, 2}});
    const uint8 rgbaTexel[] = {10, 20, 30, 40};
    for (uint64 texel = 0; texel < 4; ++texel)
        EXPECT_EQ(std::memcmp(bgra.GetPixelData() + texel * 4, rgbaTexel, 4), 0) << "texel " << texel;
}

// A device without BC sampling gets each level decoded to RGBA8.
TEST_F(TextureAssetDdsTest, DecodesBlocksForADeviceWithoutBcSampling)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::ASTC4x4);
    TextureAsset bc7(GUID::Null(), "decoded.dds");
    ASSERT_TRUE(bc7.LoadFromData(ReadFixture("bc7_8x8_srgb_mips.dds")));
    EXPECT_EQ(bc7.GetFormat(), TextureFormat::RGBA8);
    EXPECT_EQ(bc7.GetColorSpace(), TextureColorSpace::SRGB);
    ExpectChain(bc7, {{0, 256, 8, 8}, {256, 64, 4, 4}, {320, 16, 2, 2}, {336, 4, 1, 1}});
    const uint8 blockColor[] = {255, 1, 129, 255};
    EXPECT_EQ(std::memcmp(bc7.GetPixelData(), blockColor, 4), 0);
    EXPECT_EQ(std::memcmp(bc7.GetPixelData() + 336, blockColor, 4), 0);
}

#if defined(GE_HAVE_DIRECTXTEX)
// BC3 decodes to RGBA8 with straight alpha. The fixture's codes decode exactly (generate_fixture.py), so each texel
// is compared byte for byte: column x of a block sets the color, x + y the alpha step, and level n the alpha1 of 7n.
TEST_F(TextureAssetDdsTest, DecodesBc3ColorAndAlphaForADeviceWithoutBcSampling)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::ASTC4x4);
    TextureAsset bc3(GUID::Null(), "decoded.dds");
    ASSERT_TRUE(bc3.LoadFromData(ReadFixture("bc3_16x16_mips.dds")));
    EXPECT_EQ(bc3.GetFormat(), TextureFormat::RGBA8);
    EXPECT_EQ(bc3.GetChannels(), 4u);
    ExpectChain(bc3, {{0, 1024, 16, 16}, {1024, 256, 8, 8}, {1280, 64, 4, 4}, {1344, 16, 2, 2}, {1360, 4, 1, 1}});

    struct Texel
    {
        uint32 Level;
        uint32 X;
        uint32 Y;
        uint8 Rgba[4];
    };
    const Texel texels[] = {
        {0, 0, 0, {255, 0, 0, 252}},  {0, 3, 3, {0, 0, 255, 36}},  {0, 1, 2, {170, 0, 85, 144}},
        {0, 5, 6, {170, 0, 85, 144}}, {0, 15, 12, {0, 0, 255, 144}}, {0, 2, 0, {85, 0, 170, 180}},
        {2, 2, 1, {85, 0, 170, 150}}, {2, 3, 2, {0, 0, 255, 82}},   {3, 1, 1, {170, 0, 85, 186}},
        {4, 0, 0, {255, 0, 0, 252}},
    };
    const auto& chain = bc3.GetMipChain();
    for (const Texel& texel : texels)
    {
        const TextureMipDesc& mip = chain[texel.Level];
        const uint8* rgba = bc3.GetPixelData() + mip.Offset + (static_cast<uint64>(texel.Y) * mip.Width + texel.X) * 4;
        EXPECT_EQ(std::memcmp(rgba, texel.Rgba, 4), 0)
            << "level " << texel.Level << " texel (" << texel.X << ", " << texel.Y << ") is (" << int(rgba[0]) << ", "
            << int(rgba[1]) << ", " << int(rgba[2]) << ", " << int(rgba[3]) << ")";
    }
}
#endif

// BC2 and the premultiplied-alpha FourCC codes do not load. The message names the format and the fix.
TEST_F(TextureAssetDdsTest, RefusesBc2AndPremultipliedAlphaWithTheirFix)
{
    const std::vector<uint8> bc3 = ReadFixture("bc3_16x16_mips.dds");
    const std::vector<uint8> bc7 = ReadFixture("bc7_8x8_srgb_mips.dds");
    struct Refusal
    {
        const std::vector<uint8>* File;
        size_t Offset;
        uint32 Value;
        const char* Message;
    };
    const Refusal refusals[] = {
        {&bc3, 84, 0x32545844u,
         "FourCC 'DXT2' is BC2 with premultiplied alpha, which does not load; save it as BC3 (DXT5) or BC7 with "
         "straight alpha"},
        {&bc3, 84, 0x33545844u, "FourCC 'DXT3' is BC2, which does not load; save it as BC3 (DXT5) or BC7"},
        {&bc3, 84, 0x34545844u,
         "FourCC 'DXT4' is BC3 with premultiplied alpha, which does not load; save it as BC3 (DXT5) or BC7 with "
         "straight alpha"},
        {&bc7, 128, 74, "DXGI format 74 is BC2, which does not load; save it as BC3 (DXT5) or BC7"},
        {&bc7, 128, 75, "DXGI format 75 is BC2, which does not load; save it as BC3 (DXT5) or BC7"},
    };
    for (const Refusal& refusal : refusals)
    {
        std::vector<uint8> bytes = *refusal.File;
        std::memcpy(bytes.data() + refusal.Offset, &refusal.Value, sizeof(refusal.Value));
        std::string error;
        EXPECT_FALSE(ReadDdsLayout(bytes, error).has_value()) << refusal.Message;
        EXPECT_EQ(error, refusal.Message);
    }
}

TEST_F(TextureAssetDdsTest, RefusesTruncatedCorruptAndUnsupportedFiles)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::BC7);
    const std::vector<uint8> bc1 = ReadFixture("bc1_16x16_mips.dds");
    const std::vector<uint8> bc7 = ReadFixture("bc7_8x8_srgb_mips.dds");
    ASSERT_EQ(bc1.size(), 312u);
    ASSERT_EQ(bc7.size(), 260u);

    const auto loads = [](const std::vector<uint8>& bytes)
    {
        TextureAsset asset(GUID::Null(), "damaged.dds");
        return asset.LoadFromData(bytes);
    };
    for (size_t size = 1; size < bc1.size(); ++size)
        EXPECT_FALSE(loads({bc1.begin(), bc1.begin() + static_cast<std::ptrdiff_t>(size)})) << size << " bytes";
    for (size_t size = 1; size < bc7.size(); ++size)
        EXPECT_FALSE(loads({bc7.begin(), bc7.begin() + static_cast<std::ptrdiff_t>(size)})) << size << " bytes";

    // A field of the header, by its byte offset in the file, and a value the loader refuses.
    struct Damage
    {
        const char* What;
        const std::vector<uint8>* File;
        size_t Offset;
        uint32 Value;
    };
    const Damage damages[] = {
        {"magic", &bc1, 0, 0x20534443u},
        {"header size", &bc1, 4, 0},
        {"zero height", &bc1, 12, 0},
        {"zero width", &bc1, 16, 0},
        {"width past the largest side", &bc1, 16, 16385},
        {"height of 2^31", &bc1, 12, 0x80000000u},
        {"mip count past the full chain", &bc1, 28, 6},
        {"mip count of 2^32 - 1", &bc1, 28, 0xffffffffu},
        {"pixel format size", &bc1, 76, 0},
        {"FourCC DXT3", &bc1, 84, 0x33545844u},
        {"cube map", &bc1, 112, 0x200},
        {"volume", &bc1, 112, 0x200000},
        {"DXGI BC2_UNORM", &bc7, 128, 74},
        {"DXGI format past the table", &bc7, 128, 0xffffffffu},
        {"1D resource", &bc7, 132, 2},
        {"cube flag", &bc7, 136, 0x4},
        {"array of two", &bc7, 140, 2},
        {"array of zero", &bc7, 140, 0},
    };
    for (const Damage& damage : damages)
    {
        std::vector<uint8> bytes = *damage.File;
        std::memcpy(bytes.data() + damage.Offset, &damage.Value, sizeof(damage.Value));
        EXPECT_FALSE(loads(bytes)) << damage.What;
    }

    // Every header byte set to 0xff, one at a time: the load may succeed or fail, and must not crash.
    for (size_t offset = 0; offset < 148; ++offset)
    {
        std::vector<uint8> bytes = bc7;
        bytes[offset] = 0xff;
        (void)loads(bytes);
    }
}

} // namespace
