#include "Sprite2D/PixelArt/AsepriteImporter.h"
#include "Sprite2D/PixelArt/PaletteAsset.h"
#include "Sprite2D/PixelArt/PixelArtLint.h"
#include "Sprite2D/PixelArt/PixelSnap.h"

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Sprite2D::PixelArt;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::Vector4;

namespace
{

void AppendU16(std::vector<uint8>& b, uint16 v)
{
    b.push_back(static_cast<uint8>(v & 0xFF));
    b.push_back(static_cast<uint8>((v >> 8) & 0xFF));
}

void AppendU32(std::vector<uint8>& b, uint32 v)
{
    b.push_back(static_cast<uint8>(v & 0xFF));
    b.push_back(static_cast<uint8>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8>((v >> 24) & 0xFF));
}

void AppendString(std::vector<uint8>& b, const std::string& s)
{
    AppendU16(b, static_cast<uint16>(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}

} // namespace

TEST(PixelArtTests, PixelSnapRoundsWithConsistentBias)
{
    EXPECT_FLOAT_EQ(SnapPixel(10.5f), 11.0f);
    EXPECT_FLOAT_EQ(SnapPixel(10.4f), 10.0f);
    EXPECT_FLOAT_EQ(SnapWorldCoord(1.03f, 16), 1.0f);

    SnapGrid grid{320.0f, 180.0f, -1.0f, 0.0f, 0.0f};
    const Vector4 clip(0.01f, 0.01f, 0.5f, 1.0f);
    const Vector4 snapped = SnapClip(clip, grid);
    const Vector2 px = ClipToPixels(snapped, grid);
    EXPECT_FLOAT_EQ(px.x, std::floor(px.x + 0.001f));
    EXPECT_FLOAT_EQ(px.y, std::floor(px.y + 0.001f));
}

TEST(PixelArtTests, PaletteParsingDitherAndLintFix)
{
    PaletteAsset pal{};
    ASSERT_TRUE(PaletteAsset::ParseGpl("GIMP Palette\nName: Mono\n#\n0 0 0\n255 255 255\n", pal));
    EXPECT_EQ(pal.Name, "Mono");
    ASSERT_EQ(pal.Colors.size(), 2u);

    PaletteAsset lospec{};
    ASSERT_TRUE(PaletteAsset::ParseLospecJson(R"({"name":"Two","colors":["000000","ffffff"]})", lospec));
    EXPECT_TRUE(ValidatePaletteSwap(pal, lospec));

    // 2x2 image with one off-palette pixel, one orphan, one semi-transparent alpha.
    std::vector<uint8> pixels(4 * 4, 0);
    pixels[0] = 120; pixels[1] = 120; pixels[2] = 120; pixels[3] = 200; // (0,0)

    PixelArtLintOptions opts{};
    opts.Palette = &pal;
    auto issues = LintPixelArt(pixels, 2, 2, opts);
    EXPECT_EQ(issues.size(), 3u);

    const size_t fixed = FixPixelArt(pixels, 2, 2, opts);
    EXPECT_EQ(fixed, 2u);
    EXPECT_EQ(pixels[3], 255u);
    EXPECT_TRUE(pal.ContainsColor(PaletteColor{pixels[0], pixels[1], pixels[2], pixels[3]}));
}

TEST(AsepriteImporterTests, ParsesMinimalRawRgbaDocument)
{
    std::vector<uint8> file(128, 0);
    // Magic + 1 frame + 2x2 + 32bpp
    file[4] = 0xE0; file[5] = 0xA5;
    file[6] = 1; file[7] = 0;
    file[8] = 2; file[9] = 0;
    file[10] = 2; file[11] = 0;
    file[12] = 32; file[13] = 0;

    // Layer chunk (0x2004)
    std::vector<uint8> layerChunk;
    AppendU16(layerChunk, 1); // visible
    AppendU16(layerChunk, 0); // normal
    AppendU16(layerChunk, 0); // child level
    AppendU16(layerChunk, 0); // default w
    AppendU16(layerChunk, 0); // default h
    AppendU16(layerChunk, 0); // blend normal
    layerChunk.push_back(255); // opacity
    layerChunk.push_back(0); layerChunk.push_back(0); layerChunk.push_back(0);
    AppendString(layerChunk, "Base");

    // Raw cel chunk (0x2005, type 0)
    std::vector<uint8> celChunk;
    AppendU16(celChunk, 0); // layer 0
    AppendU16(celChunk, 0); // x
    AppendU16(celChunk, 0); // y
    celChunk.push_back(255); // opacity
    AppendU16(celChunk, 0); // raw image cel
    celChunk.resize(16, 0);
    AppendU16(celChunk, 2); // w
    AppendU16(celChunk, 2); // h
    for (int i = 0; i < 4; ++i)
    {
        celChunk.push_back(255);
        celChunk.push_back(0);
        celChunk.push_back(128);
        celChunk.push_back(255);
    }

    const uint32 frameSize = 16 + static_cast<uint32>(6 + layerChunk.size()) + static_cast<uint32>(6 + celChunk.size());
    AppendU32(file, frameSize);
    AppendU16(file, 0xF1FAu);
    AppendU16(file, 2);
    AppendU16(file, 125); // 125 ms
    AppendU16(file, 0);
    AppendU32(file, 2);

    AppendU32(file, static_cast<uint32>(6 + layerChunk.size()));
    AppendU16(file, 0x2004u);
    file.insert(file.end(), layerChunk.begin(), layerChunk.end());

    AppendU32(file, static_cast<uint32>(6 + celChunk.size()));
    AppendU16(file, 0x2005u);
    file.insert(file.end(), celChunk.begin(), celChunk.end());

    const uint32 totalSize = static_cast<uint32>(file.size());
    std::memcpy(file.data(), &totalSize, 4);

    AseDocument doc{};
    std::string err;
    ASSERT_TRUE(ParseAseprite(file, doc, &err)) << err;
    EXPECT_EQ(doc.Width, 2);
    EXPECT_EQ(doc.Height, 2);
    ASSERT_EQ(doc.Layers.size(), 1u);
    EXPECT_EQ(doc.Layers[0].Name, "Base");
    ASSERT_EQ(doc.Frames.size(), 1u);
    EXPECT_EQ(doc.Frames[0].DurationMs, 125);
    EXPECT_EQ(doc.Frames[0].CompositedRgba[0], 255u);
    EXPECT_EQ(doc.Frames[0].CompositedRgba[2], 128u);
}
