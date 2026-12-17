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

} // namespace
