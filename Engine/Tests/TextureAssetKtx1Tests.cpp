// KTX1 loading: the committed fixtures of Engine/Tests/Fixtures/Ktx1 (generate_fixture.py), their formats
// and mip chains, the decode for a device without BC sampling, the choice of reader by the file's
// identifier, and the refusal of damaged and unsupported files. Headless: no GPU device.

#include <gtest/gtest.h>

#include "Assets/Ktx1Layout.h"
#include "Assets/TextureAsset.h"
#include "Assets/TextureCook.h"
#include "StagedTestPaths.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

std::vector<uint8> ReadFixture(const char* name)
{
    std::ifstream in(TestPaths::StagedRoot() / "Engine/Tests/Fixtures/Ktx1" / name, std::ios::binary);
    return std::vector<uint8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Writes `value` at `offset` in the byte order of a little-endian file.
void Poke(std::vector<uint8>& bytes, size_t offset, uint32 value)
{
    for (size_t index = 0; index < 4; ++index)
        bytes[offset + index] = static_cast<uint8>(value >> (8 * index));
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

std::string LayoutError(const std::vector<uint8>& bytes)
{
    std::string error;
    return ReadKtx1Layout(bytes, error) ? std::string("loads") : error;
}

// Restores the process-wide transcode target after each test. BC7 stands for a device with BC sampling.
class TextureAssetKtx1Test : public ::testing::Test
{
protected:
    void SetUp() override { m_Previous = TextureAsset::GetGpuTranscodeTarget(); }
    void TearDown() override { TextureAsset::SetGpuTranscodeTarget(m_Previous); }

private:
    TextureGpuTranscodeTarget m_Previous{};
};

TEST_F(TextureAssetKtx1Test, LoadsRgba8InBothByteOrders)
{
    for (const char* name : {"rgba8_8x4_mips.ktx", "rgba8_8x4_mips_big_endian.ktx"})
    {
        SCOPED_TRACE(name);
        TextureAsset rgba(GUID::Null(), name);
        ASSERT_TRUE(rgba.LoadFromData(ReadFixture(name)));
        EXPECT_EQ(rgba.GetFormat(), TextureFormat::RGBA8);
        EXPECT_EQ(rgba.GetChannels(), 4u);
        EXPECT_EQ(rgba.GetWidth(), 8u);
        EXPECT_EQ(rgba.GetHeight(), 4u);
        EXPECT_EQ(rgba.GetColorSpace(), TextureColorSpace::Linear);
        ExpectChain(rgba, {{0, 128, 8, 4}, {128, 32, 4, 2}, {160, 8, 2, 1}, {168, 4, 1, 1}});
        const uint8 firstLevel[] = {10, 20, 30, 255};
        const uint8 lastLevel[] = {13, 23, 33, 255};
        EXPECT_EQ(std::memcmp(rgba.GetPixelData() + 124, firstLevel, 4), 0);
        EXPECT_EQ(std::memcmp(rgba.GetPixelData() + 168, lastLevel, 4), 0);
    }
}

TEST_F(TextureAssetKtx1Test, LoadsBlockCompressedFilesWithTheirMipChains)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::BC7);

    TextureAsset bc1(GUID::Null(), "bc1.ktx");
    ASSERT_TRUE(bc1.LoadFromData(ReadFixture("bc1_16x16_mips.ktx")));
    EXPECT_EQ(bc1.GetFormat(), TextureFormat::BC1);
    EXPECT_EQ(bc1.GetWidth(), 16u);
    EXPECT_EQ(bc1.GetHeight(), 16u);
    EXPECT_EQ(bc1.GetColorSpace(), TextureColorSpace::Linear);
    ExpectChain(bc1, {{0, 128, 16, 16}, {128, 32, 8, 8}, {160, 8, 4, 4}, {168, 8, 2, 2}, {176, 8, 1, 1}});
    EXPECT_EQ(bc1.GetPixelData()[0], 0x00) << "the first block's color0 is 0xF800, little-endian";
    EXPECT_EQ(bc1.GetPixelData()[1], 0xF8);

    TextureAsset bc7(GUID::Null(), "bc7.ktx");
    ASSERT_TRUE(bc7.LoadFromData(ReadFixture("bc7_8x8_srgb_mips.ktx")));
    EXPECT_EQ(bc7.GetFormat(), TextureFormat::BC7);
    EXPECT_EQ(bc7.GetWidth(), 8u);
    EXPECT_EQ(bc7.GetHeight(), 8u);
    EXPECT_EQ(bc7.GetColorSpace(), TextureColorSpace::SRGB);
    ExpectChain(bc7, {{0, 64, 8, 8}, {64, 16, 4, 4}, {80, 16, 2, 2}, {96, 16, 1, 1}});
}

// A device without BC sampling gets each level decoded to RGBA8.
TEST_F(TextureAssetKtx1Test, DecodesBlocksForADeviceWithoutBcSampling)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::ASTC4x4);
    TextureAsset bc7(GUID::Null(), "decoded.ktx");
    ASSERT_TRUE(bc7.LoadFromData(ReadFixture("bc7_8x8_srgb_mips.ktx")));
    EXPECT_EQ(bc7.GetFormat(), TextureFormat::RGBA8);
    EXPECT_EQ(bc7.GetColorSpace(), TextureColorSpace::SRGB);
    ExpectChain(bc7, {{0, 256, 8, 8}, {256, 64, 4, 4}, {320, 16, 2, 2}, {336, 4, 1, 1}});
    const uint8 blockColor[] = {255, 1, 129, 255};
    EXPECT_EQ(std::memcmp(bc7.GetPixelData(), blockColor, 4), 0);
    EXPECT_EQ(std::memcmp(bc7.GetPixelData() + 336, blockColor, 4), 0);
}

// The identifier chooses the reader: KTX1 data in a .ktx2 file and KTX2 data in a .ktx file both load.
TEST_F(TextureAssetKtx1Test, ChoosesTheReaderByTheFileIdentifier)
{
    TextureAsset ktx1(GUID::Null(), "rgba8.ktx2");
    ASSERT_TRUE(ktx1.LoadFromData(ReadFixture("rgba8_8x4_mips.ktx")));
    EXPECT_EQ(ktx1.GetWidth(), 8u);

    std::vector<uint8> tga(18, 0);
    tga[2] = 2;  // uncompressed true color
    tga[12] = 4; // width
    tga[14] = 2; // height
    tga[16] = 32;
    tga[17] = 0x28;
    tga.resize(tga.size() + 4 * 2 * 4, 255);
    std::vector<uint8> ktx2;
    std::string error;
    ASSERT_TRUE(CookTexture(tga.data(), tga.size(), "wide.tga", ".tga", TextureCookInputs{},
                            TextureCookOutput::Uncompressed, ktx2, error))
        << error;
    TextureAsset ktx(GUID::Null(), "wide.ktx");
    ASSERT_TRUE(ktx.LoadFromData(ktx2));
    EXPECT_EQ(ktx.GetWidth(), 4u);
    EXPECT_EQ(ktx.GetHeight(), 2u);
}

// A format that does not load, or a texture that is not a single 2D texture, is refused with the cause and the fix.
TEST_F(TextureAssetKtx1Test, RefusesUnsupportedFormatsAndShapesWithTheirFix)
{
    const std::vector<uint8> bc1 = ReadFixture("bc1_16x16_mips.ktx");
    struct Refusal
    {
        size_t Offset;
        uint32 Value;
        const char* Message;
    };
    const Refusal refusals[] = {
        {28, 0x83F2, "KTX1 glInternalFormat 0x83f2 is BC2 (DXT3), which does not load; save it as BC3 (DXT5) or BC7"},
        {28, 0x8DBC, "KTX1 glInternalFormat 0x8dbc is signed BC4, which does not load; save it as unsigned BC4"},
        {28, 0x9278,
         "KTX1 glInternalFormat 0x9278 is ETC2 or EAC, which the engine cannot decode for a device that does not "
         "sample it; save it as a KTX2 file with Basis Universal, which transcodes to ASTC or ETC2 where the device "
         "needs it, or as BC7"},
        {28, 0x93B0,
         "KTX1 glInternalFormat 0x93b0 is ASTC, which the engine cannot decode for a device that does not sample it; "
         "save it as a KTX2 file with Basis Universal, which transcodes to ASTC or ETC2 where the device needs it, or "
         "as BC7"},
        {28, 0x8051,
         "KTX1 glInternalFormat 0x8051 is not supported; save it as RGBA8, SRGB8_ALPHA8, BC1, BC3, BC4, BC5, BC6H "
         "(unsigned) or BC7, or as a KTX2 file"},
        {52, 6,
         "only a single 2D texture loads; this KTX1 file has height 16, depth 0, 0 array element(s) and 6 face(s) (a "
         "cube map)"},
        {48, 2, "only a single 2D texture loads; this KTX1 file has height 16, depth 0, 2 array element(s) and 1 face(s)"},
        {44, 4, "only a single 2D texture loads; this KTX1 file has height 16, depth 4, 0 array element(s) and 1 face(s)"},
    };
    for (const Refusal& refusal : refusals)
    {
        std::vector<uint8> bytes = bc1;
        Poke(bytes, refusal.Offset, refusal.Value);
        EXPECT_EQ(LayoutError(bytes), refusal.Message);
        TextureAsset asset(GUID::Null(), "refused.ktx");
        EXPECT_FALSE(asset.LoadFromData(bytes)) << refusal.Message;
    }
}

TEST_F(TextureAssetKtx1Test, RefusesTruncatedAndCorruptFiles)
{
    TextureAsset::SetGpuTranscodeTarget(TextureGpuTranscodeTarget::BC7);
    const std::vector<uint8> bc1 = ReadFixture("bc1_16x16_mips.ktx");
    const std::vector<uint8> rgba = ReadFixture("rgba8_8x4_mips.ktx");
    ASSERT_EQ(bc1.size(), 268u);
    ASSERT_EQ(rgba.size(), 280u);

    const auto loads = [](const std::vector<uint8>& bytes)
    {
        TextureAsset asset(GUID::Null(), "damaged.ktx");
        return asset.LoadFromData(bytes);
    };
    for (const std::vector<uint8>* file : {&bc1, &rgba})
    {
        for (size_t size = 1; size < file->size(); ++size)
        {
            const std::vector<uint8> cut(file->begin(), file->begin() + static_cast<std::ptrdiff_t>(size));
            EXPECT_NE(LayoutError(cut), "loads") << size << " bytes";
            EXPECT_FALSE(loads(cut)) << size << " bytes";
        }
    }
    EXPECT_EQ(LayoutError({bc1.begin(), bc1.end() - 1}),
              "truncated KTX1 file: level 4 needs 8 bytes, the file has 7 left");

    // A field of the file, by its byte offset, a value the loader refuses and the message.
    struct Damage
    {
        const std::vector<uint8>* File;
        size_t Offset;
        uint32 Value;
        const char* Message;
    };
    const Damage damages[] = {
        {&bc1, 0, 0x5854424b, "not a KTX1 file: the file does not start with the KTX 11 identifier"},
        {&bc1, 12, 0x04030205, "corrupt KTX1 header: endianness field 0x04030205, expected 0x04030201 or 0x01020304"},
        {&bc1, 16, 0x1401, "corrupt KTX1 header: glInternalFormat 0x83f0 with glType 0x1401, glTypeSize 1 and glFormat 0x0"},
        {&bc1, 36, 0, "KTX1 size of width 0 and height 16 is out of range; each side must be 1 to 16384"},
        {&bc1, 36, 16385, "KTX1 size of width 16385 and height 16 is out of range; each side must be 1 to 16384"},
        {&bc1, 56, 6, "KTX1 mip count 6 is larger than the 5 levels of a 16x16 texture"},
        {&bc1, 56, 0xffffffffu, "KTX1 mip count 4294967295 is larger than the 5 levels of a 16x16 texture"},
        {&bc1, 60, 0xfffffff0u,
         "truncated KTX1 file: its key/value data needs 4294967280 bytes, the file has 204 after the header"},
        {&bc1, 64, 0xffffffffu,
         "corrupt KTX1 file: level 0 has an image size of 4294967295 bytes, a 16x16 level of its format has 128"},
        {&rgba, 60, 0xfffffff0u,
         "truncated KTX1 file: its key/value data needs 4294967280 bytes, the file has 216 after the header"},
    };
    for (const Damage& damage : damages)
    {
        std::vector<uint8> bytes = *damage.File;
        Poke(bytes, damage.Offset, damage.Value);
        EXPECT_EQ(LayoutError(bytes), damage.Message);
        EXPECT_FALSE(loads(bytes)) << damage.Message;
    }

    // Every byte of the header and the first image size set to 0xff, one at a time: the load may succeed or fail,
    // and must not crash.
    for (size_t offset = 0; offset < kKtx1HeaderBytes + 4; ++offset)
    {
        std::vector<uint8> bytes = bc1;
        bytes[offset] = 0xff;
        (void)loads(bytes);
    }
}

} // namespace
