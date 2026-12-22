#include "AssetCore/GUID.h"
#include "Assets/ExtendedImageDecoders.h"
#include "Assets/TextureAsset.h"
#include "Rendering/Environment/RoomEnvironment.h"
#include "Rendering/Materials/MaterialAlphaMode.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace GameEngine;

namespace
{

TEST(ImageCodecsAndMaterialsTests, ExrEncodeDecodeRoundtripsNoneRleZipHalfAndFloat)
{
    const uint32 w = 8;
    const uint32 h = 4;
    std::vector<float32> hdr(w * h * 4u, 0.0f);
    for (uint32 y = 0; y < h; ++y)
    {
        for (uint32 x = 0; x < w; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
            hdr[idx + 0] = 0.25f + static_cast<float32>(x) * 1.5f; // HDR > 1.0
            hdr[idx + 1] = 0.1f + static_cast<float32>(y) * 0.8f;
            hdr[idx + 2] = 0.5f + static_cast<float32>(x + y) * 0.2f;
            hdr[idx + 3] = 0.75f;
        }
    }

    for (const ExrCompression comp :
         {ExrCompression::None, ExrCompression::Rle, ExrCompression::Zips, ExrCompression::Zip})
    {
        for (const bool halfFloat : {false, true})
        {
            const std::vector<uint8> encoded = EncodeExrImage(w, h, hdr, comp, halfFloat);
            ASSERT_FALSE(encoded.empty());

            EXPECT_FALSE(DecodeExrImage(encoded, w * h - 1).Valid);
            const DecodedHdrImage decoded = DecodeExrImage(encoded, w * h);
            ASSERT_TRUE(decoded.Valid) << decoded.Error;
            EXPECT_EQ(decoded.Width, w);
            EXPECT_EQ(decoded.Height, h);
            EXPECT_EQ(decoded.Channels, 4u);
            ASSERT_EQ(decoded.Pixels.size(), hdr.size());

            const float32 tol = halfFloat ? 0.02f : 1.0e-6f;
            for (size_t i = 0; i < hdr.size(); ++i)
            {
                EXPECT_NEAR(decoded.Pixels[i], hdr[i], tol);
            }
        }
    }

    // TextureAsset::LoadFromData recognizes .exr directly
    const std::vector<uint8> exrBytes = EncodeExrImage(w, h, hdr, ExrCompression::Zips, false);
    TextureAsset tex(GUID::Generate(), "env_probe.exr");
    ASSERT_TRUE(tex.LoadFromData(exrBytes));
    EXPECT_EQ(tex.GetWidth(), w);
    EXPECT_EQ(tex.GetHeight(), h);
    EXPECT_EQ(tex.GetFormat(), TextureFormat::RGBA32F);
    EXPECT_EQ(tex.GetColorSpace(), TextureColorSpace::Linear);
}

TEST(ImageCodecsAndMaterialsTests, WebpLosslessRoundtripsRgbaWithAlphaAndRejectsMalformed)
{
    const uint32 w = 6;
    const uint32 h = 5;
    std::vector<uint8> rgba(w * h * 4u);
    for (uint32 y = 0; y < h; ++y)
    {
        for (uint32 x = 0; x < w; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
            rgba[idx + 0] = static_cast<uint8>((x * 40u) & 0xFFu);
            rgba[idx + 1] = static_cast<uint8>((y * 50u + 15u) & 0xFFu);
            rgba[idx + 2] = static_cast<uint8>(((x + y) * 25u) & 0xFFu);
            rgba[idx + 3] = static_cast<uint8>(100u + x * 25u);
        }
    }

    const std::vector<uint8> webpBytes = EncodeWebpLosslessImage(w, h, rgba);
    ASSERT_GT(webpBytes.size(), 24u);

    EXPECT_FALSE(DecodeWebpImage(webpBytes, w * h - 1).Valid);
    const DecodedLdrImage decoded = DecodeWebpImage(webpBytes, w * h);
    ASSERT_TRUE(decoded.Valid) << decoded.Error;
    EXPECT_EQ(decoded.Width, w);
    EXPECT_EQ(decoded.Height, h);
    EXPECT_EQ(decoded.Channels, 4u);
    ASSERT_EQ(decoded.Pixels.size(), rgba.size());
    EXPECT_EQ(decoded.Pixels, rgba);

    // TextureAsset::LoadFromData recognizes .webp natively
    TextureAsset tex(GUID::Generate(), "sprite.webp");
    ASSERT_TRUE(tex.LoadFromData(webpBytes));
    EXPECT_EQ(tex.GetWidth(), w);
    EXPECT_EQ(tex.GetHeight(), h);
    EXPECT_EQ(tex.GetFormat(), TextureFormat::RGBA8);

    // Malformed / lossy VP8 chunk gives explicit diagnostic error without crashing
    const std::vector<uint8> lossyFake = {'R','I','F','F', 12,0,0,0, 'W','E','B','P', 'V','P','8',' ', 4,0,0,0, 0,0,0,0};
    const DecodedLdrImage bad = DecodeWebpImage(lossyFake);
    EXPECT_FALSE(bad.Valid);
    EXPECT_NE(bad.Error.find("VP8"), std::string::npos);
}

TEST(ImageCodecsAndMaterialsTests, RoomEnvironmentGeneratesHdrCubemapAndEquirectangular)
{
    Rendering::RoomEnvironmentDesc desc;
    desc.CubemapFaceSize = 16u;
    desc.EquirectWidth = 64u;
    desc.EquirectHeight = 32u;
    desc.StudioExposure = 1.0f;

    const Rendering::RoomEnvironmentCubemap cube = Rendering::GenerateRoomEnvironmentCubemap(desc);
    EXPECT_EQ(cube.FaceSize, 16u);
    float32 peak = 0.0f;
    float32 minLum = 1.0e9f;
    for (uint32 face = 0; face < 6u; ++face)
    {
        ASSERT_EQ(cube.Faces[face].size(), 16u * 16u * 4u);
        for (size_t i = 0; i < cube.Faces[face].size(); i += 4u)
        {
            const float32 r = cube.Faces[face][i + 0];
            const float32 g = cube.Faces[face][i + 1];
            const float32 b = cube.Faces[face][i + 2];
            ASSERT_TRUE(std::isfinite(r) && std::isfinite(g) && std::isfinite(b));
            EXPECT_GE(r, 0.0f);
            EXPECT_GE(g, 0.0f);
            EXPECT_GE(b, 0.0f);
            const float32 lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            peak = std::max(peak, lum);
            minLum = std::min(minLum, lum);
        }
    }
    EXPECT_GT(peak, 5.0f);
    EXPECT_LT(minLum, 0.5f);

    const Rendering::RoomEnvironmentEquirect eq = Rendering::GenerateRoomEnvironmentEquirect(desc);
    EXPECT_EQ(eq.Width, 64u);
    EXPECT_EQ(eq.Height, 32u);
    ASSERT_EQ(eq.Pixels.size(), 64u * 32u * 4u);
}

TEST(ImageCodecsAndMaterialsTests, AlphaHashAndNewSurfaceShadersExist)
{
    EXPECT_EQ(MaterialAlphaModeFromString("AlphaHash"), MaterialAlphaMode::AlphaHash);
    EXPECT_STREQ(MaterialAlphaModeToString(MaterialAlphaMode::AlphaHash), "AlphaHash");

    const std::filesystem::path shaderRoot =
        std::filesystem::path(GE_REPO_SOURCE_DIR) / "Engine" / "Modules" / "Rendering" / "Shaders";
    const char* expectedShaders[] = {
        "Includes/alpha_hash.glsl",
        "Surfaces/shadow_catcher.glsl",
        "Surfaces/matcap.glsl",
        "Surfaces/toon.glsl",
        "Surfaces/line_dashed.glsl",
        "VertexModifiers/height_displacement.glsl",
    };
    for (const char* rel : expectedShaders)
    {
        const std::filesystem::path full = shaderRoot / rel;
        EXPECT_TRUE(std::filesystem::exists(full)) << "Missing shader: " << full.string();
    }
}

namespace
{

void WriteLe32Local(std::vector<uint8>& dst, size_t offset, uint32 v)
{
    dst[offset + 0] = static_cast<uint8>(v & 0xFFu);
    dst[offset + 1] = static_cast<uint8>((v >> 8u) & 0xFFu);
    dst[offset + 2] = static_cast<uint8>((v >> 16u) & 0xFFu);
    dst[offset + 3] = static_cast<uint8>((v >> 24u) & 0xFFu);
}

void WriteLe64Local(std::vector<uint8>& dst, size_t offset, uint64 v)
{
    WriteLe32Local(dst, offset, static_cast<uint32>(v & 0xFFFFFFFFull));
    WriteLe32Local(dst, offset + 4u, static_cast<uint32>(v >> 32u));
}

size_t FindExrOffsetTable(const std::vector<uint8>& exr)
{
    size_t pos = 8u; // magic (4) + version/flags (4)
    while (pos < exr.size())
    {
        if (exr[pos] == 0u)
        {
            return pos + 1u;
        }
        while (pos < exr.size() && exr[pos] != 0u) ++pos; // attr name
        ++pos;
        while (pos < exr.size() && exr[pos] != 0u) ++pos; // attr type
        ++pos;
        const uint32 size = static_cast<uint32>(exr[pos]) |
                            (static_cast<uint32>(exr[pos + 1]) << 8u) |
                            (static_cast<uint32>(exr[pos + 2]) << 16u) |
                            (static_cast<uint32>(exr[pos + 3]) << 24u);
        pos += 4u + size;
    }
    return exr.size();
}

struct LsbBitWriterLocal
{
    std::vector<uint8> Bytes;
    uint64 Buf = 0;
    int Count = 0;

    void WriteBits(uint32 value, int nBits)
    {
        Buf |= (static_cast<uint64>(value) << Count);
        Count += nBits;
        while (Count >= 8)
        {
            Bytes.push_back(static_cast<uint8>(Buf & 0xFFu));
            Buf >>= 8;
            Count -= 8;
        }
    }

    void Flush()
    {
        if (Count > 0)
        {
            Bytes.push_back(static_cast<uint8>(Buf & 0xFFu));
            Buf = 0;
            Count = 0;
        }
    }
};

} // namespace

TEST(ImageCodecsAndMaterialsTests, ExrRejectsOverflowOffsetOutOfRangeYAndShortUncompressedChunk)
{
    const uint32 w = 4;
    const uint32 h = 2;
    const std::vector<float32> hdr(w * h * 4u, 0.5f);
    const std::vector<uint8> base = EncodeExrImage(w, h, hdr, ExrCompression::None, false);
    ASSERT_FALSE(base.empty());
    ASSERT_TRUE(DecodeExrImage(base).Valid);

    const size_t tablePos = FindExrOffsetTable(base);
    ASSERT_LT(tablePos + 8u, base.size());
    const uint64 block0Off = static_cast<uint64>(base[tablePos]) |
                             (static_cast<uint64>(base[tablePos + 1]) << 8u) |
                             (static_cast<uint64>(base[tablePos + 2]) << 16u) |
                             (static_cast<uint64>(base[tablePos + 3]) << 24u) |
                             (static_cast<uint64>(base[tablePos + 4]) << 32u) |
                             (static_cast<uint64>(base[tablePos + 5]) << 40u) |
                             (static_cast<uint64>(base[tablePos + 6]) << 48u) |
                             (static_cast<uint64>(base[tablePos + 7]) << 56u);

    {
        std::vector<uint8> bad = base;
        WriteLe64Local(bad, tablePos, UINT64_MAX - 3ull);
        EXPECT_FALSE(DecodeExrImage(bad).Valid);
    }
    {
        std::vector<uint8> bad = base;
        WriteLe32Local(bad, static_cast<size_t>(block0Off), static_cast<uint32>(h + 10u));
        EXPECT_FALSE(DecodeExrImage(bad).Valid);
    }
    {
        std::vector<uint8> bad = base;
        WriteLe32Local(bad, static_cast<size_t>(block0Off), static_cast<uint32>(-5));
        EXPECT_FALSE(DecodeExrImage(bad).Valid);
    }
    {
        std::vector<uint8> bad = base;
        WriteLe32Local(bad, static_cast<size_t>(block0Off) + 4u, 4u);
        EXPECT_FALSE(DecodeExrImage(bad).Valid);
    }
}

TEST(ImageCodecsAndMaterialsTests, WebpRejectsVp8xVp8lDimensionMismatchAndPreservesSimpleTwoSymbolOrder)
{
    // 1. VP8X canvas 4x4 wrapping a 2x2 VP8L bitstream must be rejected.
    {
        const std::vector<uint8> rgba(2u * 2u * 4u, 128u);
        const std::vector<uint8> valid = EncodeWebpLosslessImage(2u, 2u, rgba);
        ASSERT_GT(valid.size(), 12u);
        const std::vector<uint8> vp8lChunk(valid.begin() + 12, valid.end());

        std::vector<uint8> bad;
        auto pushTag = [&](const char t[4]) { bad.insert(bad.end(), t, t + 4); };
        auto pushLe32 = [&](uint32 v) {
            bad.push_back(static_cast<uint8>(v & 0xFFu));
            bad.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
            bad.push_back(static_cast<uint8>((v >> 16u) & 0xFFu));
            bad.push_back(static_cast<uint8>((v >> 24u) & 0xFFu));
        };
        pushTag("RIFF");
        pushLe32(static_cast<uint32>(4u + 18u + vp8lChunk.size()));
        pushTag("WEBP");
        pushTag("VP8X");
        pushLe32(10u);
        bad.push_back(0x10u); // alpha flag
        bad.push_back(0u);
        bad.push_back(0u);
        bad.push_back(0u);
        // canvas width - 1 = 3 (24-bit LE)
        bad.push_back(3u);
        bad.push_back(0u);
        bad.push_back(0u);
        // canvas height - 1 = 3 (24-bit LE)
        bad.push_back(3u);
        bad.push_back(0u);
        bad.push_back(0u);
        bad.insert(bad.end(), vp8lChunk.begin(), vp8lChunk.end());

        EXPECT_FALSE(DecodeWebpImage(bad).Valid);
    }

    // 2. VP8L simple 2-symbol Huffman code with sym0=200 > sym1=50 (RFC 9649 §4.2.2).
    {
        LsbBitWriterLocal bw;
        bw.WriteBits(0x2Fu, 8); // VP8L signature
        bw.WriteBits(1u, 14);   // width - 1 = 1 -> width 2
        bw.WriteBits(0u, 14);   // height - 1 = 0 -> height 1
        bw.WriteBits(0u, 1);    // alpha_is_used
        bw.WriteBits(0u, 3);    // version = 0
        bw.WriteBits(0u, 1);    // no transforms
        bw.WriteBits(0u, 1);    // no color cache
        bw.WriteBits(0u, 1);    // no meta Huffman codes

        // Green tree: simple code, 2 symbols, first is 8 bits: sym0=200 (code 0), sym1=50 (code 1).
        bw.WriteBits(1u, 1);
        bw.WriteBits(1u, 1);
        bw.WriteBits(1u, 1);
        bw.WriteBits(200u, 8);
        bw.WriteBits(50u, 8);

        // Red = 10, Blue = 20, Alpha = 255, Distance = 0 (each simple 1-symbol 8-bit).
        for (const uint32 sym : {10u, 20u, 255u, 0u})
        {
            bw.WriteBits(1u, 1);
            bw.WriteBits(0u, 1);
            bw.WriteBits(1u, 1);
            bw.WriteBits(sym, 8);
        }

        // Pixel 0: green code 0 -> 200; Pixel 1: green code 1 -> 50.
        bw.WriteBits(0u, 1);
        bw.WriteBits(1u, 1);
        bw.Flush();

        const std::vector<uint8>& vp8lPayload = bw.Bytes;
        const bool pad = (vp8lPayload.size() & 1u) != 0u;
        std::vector<uint8> webp;
        auto pushTag = [&](const char t[4]) { webp.insert(webp.end(), t, t + 4); };
        auto pushLe32 = [&](uint32 v) {
            webp.push_back(static_cast<uint8>(v & 0xFFu));
            webp.push_back(static_cast<uint8>((v >> 8u) & 0xFFu));
            webp.push_back(static_cast<uint8>((v >> 16u) & 0xFFu));
            webp.push_back(static_cast<uint8>((v >> 24u) & 0xFFu));
        };
        pushTag("RIFF");
        pushLe32(static_cast<uint32>(4u + 8u + vp8lPayload.size() + (pad ? 1u : 0u)));
        pushTag("WEBP");
        pushTag("VP8L");
        pushLe32(static_cast<uint32>(vp8lPayload.size()));
        webp.insert(webp.end(), vp8lPayload.begin(), vp8lPayload.end());
        if (pad) webp.push_back(0u);

        const DecodedLdrImage img = DecodeWebpImage(webp);
        ASSERT_TRUE(img.Valid) << img.Error;
        ASSERT_EQ(img.Width, 2u);
        ASSERT_EQ(img.Height, 1u);
        ASSERT_EQ(img.Pixels.size(), 8u);
        EXPECT_EQ(img.Pixels[1], 200u);
        EXPECT_EQ(img.Pixels[5], 50u);
    }
}

} // namespace
