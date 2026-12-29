#include "SceneView/Moss/MossDistribution.h"
#include "SceneView/Moss/NativeMossBaker.h"

#include "Image/Decode.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <set>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
uint32_t ReadU32LE(const uint8_t* p) noexcept
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t ReadU32BE(const uint8_t* p) noexcept
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint32_t PngCrc32(const uint8_t* data, size_t len) noexcept
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

void VerifyValidPngChunks(const uint8_t* data, size_t len)
{
    static constexpr std::array<uint8_t, 8> kSig{137, 80, 78, 71, 13, 10, 26, 10};
    ASSERT_GE(len, 8u + 12u);
    ASSERT_EQ(std::memcmp(data, kSig.data(), kSig.size()), 0);
    size_t offset = 8;
    bool sawIhdr = false, sawIdat = false, sawIend = false;
    while (offset + 12 <= len)
    {
        const uint32_t chunkLen = ReadU32BE(data + offset);
        ASSERT_LE(offset + 12 + chunkLen, len);
        const uint32_t actualCrc = PngCrc32(data + offset + 4, 4 + chunkLen);
        const uint32_t storedCrc = ReadU32BE(data + offset + 8 + chunkLen);
        EXPECT_EQ(actualCrc, storedCrc);
        if (std::memcmp(data + offset + 4, "IHDR", 4) == 0)
            sawIhdr = true;
        else if (std::memcmp(data + offset + 4, "IDAT", 4) == 0)
            sawIdat = true;
        else if (std::memcmp(data + offset + 4, "IEND", 4) == 0)
            sawIend = true;
        offset += 12 + chunkLen;
    }
    EXPECT_EQ(offset, len);
    EXPECT_TRUE(sawIhdr);
    EXPECT_TRUE(sawIdat);
    EXPECT_TRUE(sawIend);
}

struct ParsedGlb
{
    nlohmann::json Doc;
    std::vector<uint8_t> Bin;
    std::array<Image::Image8, 3> Images;
};

ParsedGlb LoadAndValidateGlb(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    EXPECT_TRUE(in.good()) << "Failed to open GLB: " << path;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_GE(bytes.size(), 28u);
    EXPECT_EQ(std::memcmp(bytes.data(), "glTF", 4), 0);
    EXPECT_EQ(ReadU32LE(bytes.data() + 4), 2u);
    EXPECT_EQ(ReadU32LE(bytes.data() + 8), bytes.size());

    const uint32_t jsonLen = ReadU32LE(bytes.data() + 12);
    EXPECT_EQ(std::memcmp(bytes.data() + 16, "JSON", 4), 0);
    const size_t jsonEnd = 20 + jsonLen;
    EXPECT_LE(jsonEnd + 8, bytes.size());
    EXPECT_EQ(std::memcmp(bytes.data() + jsonEnd + 4, "BIN\0", 4), 0);
    const uint32_t binLen = ReadU32LE(bytes.data() + jsonEnd);
    EXPECT_EQ(jsonEnd + 8 + binLen, bytes.size());

    ParsedGlb parsed;
    parsed.Doc = nlohmann::json::parse(bytes.begin() + 20, bytes.begin() + jsonEnd);
    parsed.Bin.assign(bytes.begin() + jsonEnd + 8, bytes.end());

    const auto& images = parsed.Doc.at("images");
    EXPECT_EQ(images.size(), 3u);
    for (size_t i = 0; i < 3; ++i)
    {
        const auto& view = parsed.Doc.at("bufferViews").at(images.at(i).at("bufferView").get<size_t>());
        const size_t start = view.at("byteOffset").get<size_t>();
        const size_t len = view.at("byteLength").get<size_t>();
        EXPECT_LE(start + len, parsed.Bin.size());
        VerifyValidPngChunks(parsed.Bin.data() + start, len);
        parsed.Images[i] =
            Image::Decode8({parsed.Bin.data() + start, len}, "test-moss-glb", Image::DecodeChannels::Rgba);
        EXPECT_TRUE(parsed.Images[i].Valid);
    }
    return parsed;
}

struct TempDirGuard
{
    std::filesystem::path Path;
    explicit TempDirGuard(const char* name)
        : Path(std::filesystem::temp_directory_path() / (std::string(name) + "-" + GUID::Generate().ToString()))
    {
        std::filesystem::create_directories(Path);
    }
    ~TempDirGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(Path, ec);
    }
};

NativeMossHostMesh MakeUnitQuadHost(const GUID& guid, std::vector<float>& positions, std::vector<uint32_t>& indices)
{
    positions = {
        -1.0f, 0.0f, -1.0f,
        -1.0f, 0.0f,  1.0f,
         1.0f, 0.0f,  1.0f,
         1.0f, 0.0f, -1.0f,
    };
    indices = {0, 1, 2, 0, 2, 3};
    NativeMossHostMesh host{};
    host.MeshGuid = guid;
    host.GeometryRevision = 1;
    host.Positions = positions;
    host.Indices = indices;
    return host;
}

NativeMossStamp MakeStamp(float x, float y, float z, size_t preset, float density = 1.0f, bool mossOnly = false)
{
    NativeMossStamp s{};
    s.Position = Mathematics::Vector3(x, y, z);
    s.Basis = Mathematics::Matrix3x3(glm::mat3(0.5f, 0.0f, 0.0f, 0.0f, 0.0875f, 0.0f, 0.0f, 0.0f, 0.5f));
    s.Opacity = 0.95f;
    s.Preset = preset;
    s.Density = density;
    s.MossOnly = mossOnly;
    s.Bake = true;
    return s;
}
} // namespace

TEST(MossDistribution, GrowthFavorsUpwardSurfaces)
{
    for (unsigned seed = 1; seed <= 4; ++seed)
    {
        const float top = MossCoverage(1, 0, 0, 0, seed);
        const float wall = MossCoverage(0, 0, 0, 0, seed);
        EXPECT_GT(top, wall);
        EXPECT_GT(wall, MossCoverage(-1, 0, 0, 0, seed));
        EXPECT_LE(top, 1.0f);
        EXPECT_GE(wall, 0.0f);
    }
}

TEST(MossDistribution, SeededVariationIsRepeatableAndSpatiallyContinuous)
{
    const float top = MossCoverage(1, 2, 3, 4, 1);
    EXPECT_FLOAT_EQ(top, MossCoverage(1, 2, 3, 4, 1));
    EXPECT_NE(top, MossCoverage(1, 2, 3, 4, 2));
    EXPECT_NEAR(top, MossCoverage(1, 2.001f, 3, 4, 1), 0.001f);
}

TEST(MossDistribution, DensityScalesAutoPlacementSamplesAndSpacingMonotonically)
{
    EXPECT_FLOAT_EQ(ClampMossDensity(0.0f), kMossBrushMinDensity);
    EXPECT_FLOAT_EQ(ClampMossDensity(10.0f), kMossBrushMaxDensity);
    EXPECT_FLOAT_EQ(ClampMossDensity(1.0f), kMossBrushDefaultDensity);

    const int lowSamples = MossAutoSampleCount(0.4f);
    const int defaultSamples = MossAutoSampleCount(1.0f);
    const int highSamples = MossAutoSampleCount(2.0f);
    EXPECT_EQ(defaultSamples, 30);
    EXPECT_GT(lowSamples, 0);
    EXPECT_LT(lowSamples, defaultSamples);
    EXPECT_LT(defaultSamples, highSamples);

    const float lowSpacing = MossAutoPatchSpacing(0.25f, 0.4f);
    const float defaultSpacing = MossAutoPatchSpacing(0.25f, 1.0f);
    const float highSpacing = MossAutoPatchSpacing(0.25f, 2.0f);
    EXPECT_FLOAT_EQ(defaultSpacing, 0.125f);
    EXPECT_GT(lowSpacing, defaultSpacing);
    EXPECT_GT(defaultSpacing, highSpacing);
}

TEST(MossDistribution, NativeBakerProducesNeutralAtlasesNonMipTuftsAndClampedColors)
{
    TempDirGuard dir("lucia-native-moss-atlas");
    std::vector<float> positions;
    std::vector<uint32_t> indices;
    const auto host = MakeUnitQuadHost(GUID::Generate(), positions, indices);

    // Golden lichen (preset 3 -> species 4, 88 tuft tris) leaves unused cells in both tuft and coat atlases.
    const std::array<NativeMossStamp, 1> stamps{MakeStamp(0.0f, 0.0f, 0.0f, 3, 1.0f, false)};
    std::vector<NativeMossBakeResult> results;
    std::string error;
    ASSERT_TRUE(NativeMossBaker::Bake(host, stamps, dir.Path, results, &error)) << error;
    ASSERT_EQ(results.size(), 1u);
    ASSERT_FALSE(results[0].ModelFile.empty());
    ASSERT_FALSE(results[0].Tufts.empty());

    // Validate every tuft InstanceColor is finite and clamped in [0, 1].
    std::set<std::string> tuftModels;
    for (const auto& t : results[0].Tufts)
    {
        tuftModels.insert(t.ModelFile);
        for (float c : {t.Color.r, t.Color.g, t.Color.b})
        {
            EXPECT_TRUE(std::isfinite(c));
            EXPECT_GE(c, 0.0f);
            EXPECT_LE(c, 1.0f);
        }
    }
    EXPECT_EQ(tuftModels.size(), 1u);

    // Validate coat GLB: BLEND alpha, mipmapped sampler (9987), neutral unused normal/roughness/alpha.
    const auto coat = LoadAndValidateGlb(dir.Path / results[0].ModelFile);
    EXPECT_EQ(coat.Doc.at("materials").at(0).at("alphaMode").get<std::string>(), "BLEND");
    EXPECT_EQ(coat.Doc.at("samplers").at(0).at("minFilter").get<int>(), 9987);
    const uint32_t coatTriCount = coat.Doc.at("accessors").at(0).at("count").get<uint32_t>() / 3;
    const uint32_t coatW = coat.Images[0].Width;
    const uint32_t coatH = coat.Images[0].Height;
    const uint32_t coatCols = coatW / 32;
    const uint32_t coatCells = (coatH / 32) * coatCols;
    size_t unusedCoatPixels = 0;
    for (uint32_t cell = coatTriCount; cell < coatCells; ++cell)
    {
        const uint32_t ox = (cell % coatCols) * 32;
        const uint32_t oy = (cell / coatCols) * 32;
        for (uint32_t y = 0; y < 32; ++y)
            for (uint32_t x = 0; x < 32; ++x)
            {
                const size_t j = 4 * (static_cast<size_t>(oy + y) * coatW + ox + x);
                EXPECT_EQ(coat.Images[0].Pixels[j + 3], 0u);
                EXPECT_EQ(coat.Images[1].Pixels[j + 0], 128u);
                EXPECT_EQ(coat.Images[1].Pixels[j + 1], 128u);
                EXPECT_EQ(coat.Images[1].Pixels[j + 2], 255u);
                EXPECT_EQ(coat.Images[1].Pixels[j + 3], 255u);
                EXPECT_GE(coat.Images[2].Pixels[j + 1], 200u);
                EXPECT_EQ(coat.Images[2].Pixels[j + 2], 0u);
                ++unusedCoatPixels;
            }
    }
    EXPECT_GT(unusedCoatPixels, 0u);

    // Validate tuft GLB: OPAQUE alpha, LINEAR non-mip sampler (9729), neutral unused cells.
    const auto tuft = LoadAndValidateGlb(dir.Path / *tuftModels.begin());
    EXPECT_EQ(tuft.Doc.at("materials").at(0).at("alphaMode").get<std::string>(), "OPAQUE");
    EXPECT_EQ(tuft.Doc.at("samplers").at(0).at("minFilter").get<int>(), 9729);
    const uint32_t tuftTriCount = tuft.Doc.at("accessors").at(0).at("count").get<uint32_t>() / 3;
    const uint32_t tuftW = tuft.Images[0].Width;
    const uint32_t tuftH = tuft.Images[0].Height;
    const uint32_t tuftCols = tuftW / 4;
    const uint32_t tuftCells = (tuftH / 4) * tuftCols;
    size_t unusedTuftPixels = 0;
    for (uint32_t cell = tuftTriCount; cell < tuftCells; ++cell)
    {
        const uint32_t ox = (cell % tuftCols) * 4;
        const uint32_t oy = (cell / tuftCols) * 4;
        for (uint32_t y = 0; y < 4; ++y)
            for (uint32_t x = 0; x < 4; ++x)
            {
                const size_t j = 4 * (static_cast<size_t>(oy + y) * tuftW + ox + x);
                EXPECT_EQ(tuft.Images[0].Pixels[j + 3], 255u);
                EXPECT_EQ(tuft.Images[1].Pixels[j + 0], 128u);
                EXPECT_EQ(tuft.Images[1].Pixels[j + 1], 128u);
                EXPECT_EQ(tuft.Images[1].Pixels[j + 2], 255u);
                EXPECT_EQ(tuft.Images[1].Pixels[j + 3], 255u);
                EXPECT_GE(tuft.Images[2].Pixels[j + 1], 200u);
                EXPECT_EQ(tuft.Images[2].Pixels[j + 2], 0u);
                ++unusedTuftPixels;
            }
    }
    EXPECT_GT(unusedTuftPixels, 0u);
}

TEST(MossDistribution, NativeBakerHandlesMultiStampMossOnlyDensityAndDeterminism)
{
    TempDirGuard dir("lucia-native-moss-multi");
    std::vector<float> positions;
    std::vector<uint32_t> indices;
    const auto host = MakeUnitQuadHost(GUID::Generate(), positions, indices);

    const std::array<NativeMossStamp, 3> stamps{{
        MakeStamp(-0.4f, 0.0f, 0.0f, 0, 0.5f, false), // Cushion, low density, coat + tufts
        MakeStamp(0.4f, 0.0f, 0.0f, 1, 1.8f, false),  // Feather, high density, coat + tufts
        MakeStamp(0.0f, 0.0f, 0.4f, 4, 1.0f, true),   // Silver lichen, mossOnly
    }};

    std::vector<NativeMossBakeResult> firstRun;
    std::string error;
    ASSERT_TRUE(NativeMossBaker::Bake(host, stamps, dir.Path, firstRun, &error)) << error;
    ASSERT_EQ(firstRun.size(), 3u);

    EXPECT_FALSE(firstRun[0].ModelFile.empty());
    EXPECT_FALSE(firstRun[1].ModelFile.empty());
    EXPECT_TRUE(firstRun[2].ModelFile.empty()); // mossOnly emits no coat GLB.
    EXPECT_FALSE(firstRun[0].Tufts.empty());
    EXPECT_FALSE(firstRun[1].Tufts.empty());
    EXPECT_FALSE(firstRun[2].Tufts.empty());
    EXPECT_LT(firstRun[0].Tufts.size(), firstRun[1].Tufts.size());

    // Verify mossOnly tufts sit on the bare host plane (y ≈ 0).
    for (const auto& t : firstRun[2].Tufts)
    {
        const float worldY = t.Position.y * stamps[2].Basis[1][1];
        EXPECT_LT(std::abs(worldY), 0.005f);
    }

    // Re-running with cached SurfaceNet and PreviousModelFile must produce identical deterministic hashes.
    auto cachedStamps = stamps;
    cachedStamps[0].PreviousModelFile = firstRun[0].ModelFile;
    cachedStamps[1].PreviousModelFile = firstRun[1].ModelFile;
    std::vector<NativeMossBakeResult> secondRun;
    ASSERT_TRUE(NativeMossBaker::Bake(host, cachedStamps, dir.Path, secondRun, &error)) << error;
    ASSERT_EQ(secondRun.size(), 3u);
    EXPECT_EQ(secondRun[0].ModelFile, firstRun[0].ModelFile);
    EXPECT_EQ(secondRun[1].ModelFile, firstRun[1].ModelFile);
    EXPECT_TRUE(secondRun[2].ModelFile.empty());
    EXPECT_EQ(secondRun[0].Tufts.size(), firstRun[0].Tufts.size());
    EXPECT_EQ(secondRun[1].Tufts.size(), firstRun[1].Tufts.size());
    EXPECT_EQ(secondRun[2].Tufts.size(), firstRun[2].Tufts.size());
}
} // namespace GameEngine::Editor
