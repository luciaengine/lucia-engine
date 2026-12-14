// The Dimensions column of the Assets panel list view: the size of DDS, KTX1 and KTX2 files, read from
// their headers, and no size for a file whose header is cut short.

#include <gtest/gtest.h>

#include "Assets/AssetsDataProviders.h"
#include "Assets/TextureCook.h"
#include "StagedTestPaths.h"

#include "../TestTempDir.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{
namespace fs = std::filesystem;

// An uncompressed RGBA8 TGA of `width` x `height` texels.
std::vector<uint8> UncompressedTga(uint32 width, uint32 height)
{
    std::vector<uint8> tga(18, 0);
    tga[2] = 2; // uncompressed true color
    tga[12] = static_cast<uint8>(width & 0xff);
    tga[13] = static_cast<uint8>(width >> 8);
    tga[14] = static_cast<uint8>(height & 0xff);
    tga[15] = static_cast<uint8>(height >> 8);
    tga[16] = 32;
    tga[17] = 0x28;
    tga.resize(tga.size() + static_cast<size_t>(width) * height * 4, 255);
    return tga;
}

void WriteFile(const fs::path& path, const std::vector<uint8>& bytes)
{
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<uint8> ReadFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// The Dimensions column text of `file` after a listing of its folder: "-" when the row has no size.
std::string DimensionsOf(const fs::path& file)
{
    AssetsGridDataProvider provider;
    provider.LoadDirectory(file.parent_path());
    int width = 0;
    int height = 0;
    if (!provider.TryGetImageDimensions(provider.FindIdForPath(file), width, height))
        return "-";
    return std::to_string(width) + " x " + std::to_string(height);
}

class AssetsListDimensionsTest : public ::testing::Test
{
protected:
    TestUtils::ScopedTempDir m_Dir{TestUtils::MakeUniqueTempDirectory("assets-list-dimensions")};
};

TEST_F(AssetsListDimensionsTest, ShowsTheSizeOfDdsFiles)
{
    const fs::path fixtures = TestPaths::StagedRoot() / "Engine/Tests/Fixtures/Dds";
    const std::vector<std::pair<const char*, const char*>> expected{
        {"bc1_16x16_mips.dds", "16 x 16"},   {"bc3_16x16_mips.dds", "16 x 16"},
        {"bc7_8x8_srgb_mips.dds", "8 x 8"},  {"rgba8_8x4_mips.dds", "8 x 4"},
        {"bgra8_legacy_2x2.dds", "2 x 2"},
    };
    for (const auto& [name, dimensions] : expected)
    {
        const fs::path copy = m_Dir.Path() / name;
        fs::copy_file(fixtures / name, copy);
        EXPECT_EQ(DimensionsOf(copy), dimensions) << name;
    }
}

TEST_F(AssetsListDimensionsTest, ShowsTheSizeOfKtx1Files)
{
    const fs::path fixtures = TestPaths::StagedRoot() / "Engine/Tests/Fixtures/Ktx1";
    const std::vector<std::pair<const char*, const char*>> expected{
        {"rgba8_8x4_mips.ktx", "8 x 4"},
        {"rgba8_8x4_mips_big_endian.ktx", "8 x 4"},
        {"bc1_16x16_mips.ktx", "16 x 16"},
        {"bc7_8x8_srgb_mips.ktx", "8 x 8"},
    };
    for (const auto& [name, dimensions] : expected)
    {
        const fs::path copy = m_Dir.Path() / name;
        fs::copy_file(fixtures / name, copy);
        EXPECT_EQ(DimensionsOf(copy), dimensions) << name;
    }
}

TEST_F(AssetsListDimensionsTest, ShowsTheSizeOfKtx2Files)
{
    const std::vector<uint8> tga = UncompressedTga(16, 8);
    std::vector<uint8> container;
    std::string error;
    ASSERT_TRUE(CookTexture(tga.data(), tga.size(), "wide.tga", ".tga", TextureCookInputs{},
                            TextureCookOutput::Uncompressed, container, error))
        << error;
    WriteFile(m_Dir.Path() / "wide.ktx2", container);
    WriteFile(m_Dir.Path() / "wide.ktx", container);

    EXPECT_EQ(DimensionsOf(m_Dir.Path() / "wide.ktx2"), "16 x 8");
    EXPECT_EQ(DimensionsOf(m_Dir.Path() / "wide.ktx"), "16 x 8");
}

TEST_F(AssetsListDimensionsTest, ShowsNoSizeForATruncatedHeader)
{
    std::vector<uint8> dds = ReadFile(TestPaths::StagedRoot() / "Engine/Tests/Fixtures/Dds/bc7_8x8_srgb_mips.dds");
    // Ends inside the DX10 extension, which follows the 128-byte header.
    dds.resize(130);
    WriteFile(m_Dir.Path() / "cut.dds", dds);

    const std::vector<uint8> tga = UncompressedTga(16, 8);
    std::vector<uint8> ktx2;
    std::string error;
    ASSERT_TRUE(CookTexture(tga.data(), tga.size(), "cut.tga", ".tga", TextureCookInputs{},
                            TextureCookOutput::Uncompressed, ktx2, error))
        << error;
    ktx2.resize(40);
    WriteFile(m_Dir.Path() / "cut.ktx2", ktx2);

    // Ends before the base height of the 64-byte KTX1 header.
    std::vector<uint8> ktx1 = ReadFile(TestPaths::StagedRoot() / "Engine/Tests/Fixtures/Ktx1/rgba8_8x4_mips.ktx");
    ktx1.resize(40);
    WriteFile(m_Dir.Path() / "cut.ktx", ktx1);

    EXPECT_EQ(DimensionsOf(m_Dir.Path() / "cut.dds"), "-");
    EXPECT_EQ(DimensionsOf(m_Dir.Path() / "cut.ktx2"), "-");
    EXPECT_EQ(DimensionsOf(m_Dir.Path() / "cut.ktx"), "-");
}

} // namespace
