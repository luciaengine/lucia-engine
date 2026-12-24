#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Sprite2D/SpriteAtlasPacker.h"
#include "Sprite2D/SpriteFrames.h"
#include "Sprite2D/SpriteSheetSlicer.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Sprite2D;

namespace
{

Image::Image8 MakeBlankRgba(uint32_t width, uint32_t height)
{
    Image::Image8 img;
    img.Width = width;
    img.Height = height;
    img.Channels = 4;
    img.Pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);
    img.Valid = true;
    return img;
}

void FillRectRgba(Image::Image8& img, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b,
                  uint8_t a)
{
    for (uint32_t y = y0; y < y0 + h; ++y)
    {
        for (uint32_t x = x0; x < x0 + w; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(img.Width) + static_cast<size_t>(x)) * 4u;
            img.Pixels[idx + 0] = r;
            img.Pixels[idx + 1] = g;
            img.Pixels[idx + 2] = b;
            img.Pixels[idx + 3] = a;
        }
    }
}

std::array<uint8_t, 4> PixelAt(const Image::Image8& img, uint32_t x, uint32_t y)
{
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(img.Width) + static_cast<size_t>(x)) * 4u;
    return {img.Pixels[idx + 0], img.Pixels[idx + 1], img.Pixels[idx + 2], img.Pixels[idx + 3]};
}

} // namespace

TEST(SpriteFramesAuthoring, MutableApiAndSaveToFileRoundTrip)
{
    SpriteFrames frames(GUID::Generate(), std::filesystem::path("test://author.spriteframes"));
    SpriteFrameAnimation idle;
    idle.Name = "Idle";
    idle.Loop = true;
    SpriteFrame f0;
    f0.Name = "idle_0";
    f0.TextureGuid = GUID("11111111-1111-1111-1111-111111111111");
    f0.DurationSeconds = 0.2f;
    idle.Frames.push_back(f0);
    SpriteFrame f1 = f0;
    f1.Name = "idle_1";
    idle.Frames.push_back(f1);

    frames.AddOrReplaceAnimation(idle);
    ASSERT_TRUE(frames.SetFramePivot("Idle", 0, 0.5f, 0.0f));
    ASSERT_TRUE(frames.SetFrameDuration("Idle", 1, 0.35f));
    EXPECT_FALSE(frames.SetFramePivot("Idle", 5, 0.5f, 0.5f));
    EXPECT_FALSE(frames.SetFrameDuration("Missing", 0, 0.1f));

    // Replacing preserves one entry and updates fields.
    SpriteFrameAnimation replacement = idle;
    replacement.Loop = false;
    frames.AddOrReplaceAnimation(replacement);
    ASSERT_EQ(frames.Animations().size(), 1u);
    EXPECT_FALSE(frames.FindAnimation("Idle")->Loop);
    ASSERT_TRUE(frames.SetFramePivot("Idle", 0, 0.25f, 0.0f));
    ASSERT_TRUE(frames.SetFramePivot("Idle", 1, 0.75f, 0.5f));
    ASSERT_TRUE(frames.ClearFramePivot("Idle", 1));

    const auto tmpFile = std::filesystem::temp_directory_path() / "lucia_sprite_frames_author_test" /
                         "hero.spriteframes";
    ASSERT_TRUE(frames.SaveToFile(tmpFile));

    SpriteFrames loaded(GUID::Generate(), tmpFile);
    ASSERT_TRUE(loaded.Load());
    const auto* anim = loaded.FindAnimation("Idle");
    ASSERT_NE(anim, nullptr);
    EXPECT_FALSE(anim->Loop);
    ASSERT_EQ(anim->Frames.size(), 2u);
    EXPECT_TRUE(anim->Frames[0].HasPivot);
    EXPECT_FLOAT_EQ(anim->Frames[0].PivotX, 0.25f);
    EXPECT_FLOAT_EQ(anim->Frames[0].PivotY, 0.0f);
    EXPECT_FALSE(anim->Frames[1].HasPivot);

    EXPECT_TRUE(loaded.RemoveAnimation("Idle"));
    EXPECT_FALSE(loaded.RemoveAnimation("Idle"));
    EXPECT_TRUE(loaded.Animations().empty());

    std::error_code ec;
    std::filesystem::remove_all(tmpFile.parent_path(), ec);
}

TEST(SpriteSheetSlicer, GridSliceRespectsMarginSpacingAndEmptyCells)
{
    // 2 columns x 1 row of 8x8 cells, margin 2, spacing 4 -> width = 2 + 8 + 4 + 8 + 2 = 24, height = 2 + 8 + 2 = 12.
    GridSliceOptions opts;
    opts.CellWidthPx = 8;
    opts.CellHeightPx = 8;
    opts.MarginPx = 2;
    opts.SpacingPx = 4;
    const auto geomRects = SliceSpriteSheetGrid(24, 12, opts);
    ASSERT_EQ(geomRects.size(), 2u);
    EXPECT_EQ(geomRects[0].X, 2u);
    EXPECT_EQ(geomRects[0].Y, 2u);
    EXPECT_EQ(geomRects[1].X, 14u);
    EXPECT_EQ(geomRects[1].Y, 2u);
    EXPECT_FLOAT_EQ(geomRects[0].U0, 2.0f / 24.0f);
    EXPECT_FLOAT_EQ(geomRects[0].U1, 10.0f / 24.0f);
    EXPECT_FLOAT_EQ(geomRects[0].V0, 2.0f / 12.0f);
    EXPECT_FLOAT_EQ(geomRects[0].V1, 10.0f / 12.0f);

    // Leave cell 1 transparent, put opaque block inside cell 0 with bottom padding of 2 px.
    Image::Image8 sheet = MakeBlankRgba(24, 12);
    // Cell 0 covers x=[2..9], y=[2..9]. Opaque covers x=[4..7] (left trim 2, w=4), y=[3..7] (top trim 1, h=5).
    FillRectRgba(sheet, 4, 3, 4, 5, 255, 80, 40, 255);
    opts.SkipFullyTransparent = true;
    opts.TrimOpaqueBounds = true;
    opts.DefaultPivotX = 0.5f;
    opts.DefaultPivotY = 0.0f; // feet anchor at bottom of 8x8 cell (anchorPxY = 8)
    const auto trimmed = SliceSpriteSheetGrid(sheet, opts);
    ASSERT_EQ(trimmed.size(), 1u);
    EXPECT_EQ(trimmed[0].X, 4u);
    EXPECT_EQ(trimmed[0].Y, 3u);
    EXPECT_EQ(trimmed[0].Width, 4u);
    EXPECT_EQ(trimmed[0].Height, 5u);
    EXPECT_EQ(trimmed[0].TrimLeft, 2u);
    EXPECT_EQ(trimmed[0].TrimTop, 1u);
    EXPECT_TRUE(trimmed[0].HasPivot);
    // anchorPxX = 4, (4 - 2) / 4 = 0.5; anchorPxY = 8, 1 - (8 - 1) / 5 = -0.4.
    EXPECT_FLOAT_EQ(trimmed[0].PivotX, 0.5f);
    EXPECT_FLOAT_EQ(trimmed[0].PivotY, -0.4f);

    const GUID atlasGuid("22222222-2222-2222-2222-222222222222");
    const SpriteFrameAnimation anim = BuildSpriteFrameAnimation("Walk", true, atlasGuid, trimmed, 0.125f, "walk_");
    ASSERT_EQ(anim.Frames.size(), 1u);
    EXPECT_EQ(anim.Frames[0].Name, "walk_0");
    EXPECT_FLOAT_EQ(anim.Frames[0].DurationSeconds, 0.125f);
    EXPECT_TRUE(anim.Frames[0].HasPivot);
}

TEST(SpriteSheetSlicer, AutoSliceFindsIslandsMergesAndSortsReadingOrder)
{
    Image::Image8 sheet = MakeBlankRgba(64, 48);
    // Row band 1: right island and left island (plus 1x1 noise speck).
    FillRectRgba(sheet, 40, 4, 8, 10, 255, 0, 0, 255);
    FillRectRgba(sheet, 6, 6, 10, 8, 0, 255, 0, 255);
    FillRectRgba(sheet, 28, 8, 1, 1, 255, 255, 255, 255); // filtered out by MinWidthPx=2
    // Row band 2: two close parts that merge when MergeDistancePx=2.
    FillRectRgba(sheet, 10, 26, 6, 6, 0, 0, 255, 255);
    FillRectRgba(sheet, 18, 26, 6, 6, 0, 0, 255, 255);
    // Diagonal pixel attached to (10,26) proves 8-connectivity.
    FillRectRgba(sheet, 9, 25, 1, 1, 0, 0, 255, 255);

    AutoSliceOptions opts;
    opts.MinWidthPx = 2;
    opts.MinHeightPx = 2;
    opts.MergeDistancePx = 2;
    const auto rects = SliceSpriteSheetAuto(sheet, opts);
    ASSERT_EQ(rects.size(), 3u);
    // Reading order: row 1 left (6,6), row 1 right (40,4), row 2 merged (9,25..23,31).
    EXPECT_EQ(rects[0].X, 6u);
    EXPECT_EQ(rects[0].Y, 6u);
    EXPECT_EQ(rects[1].X, 40u);
    EXPECT_EQ(rects[1].Y, 4u);
    EXPECT_EQ(rects[2].X, 9u);
    EXPECT_EQ(rects[2].Y, 25u);
    EXPECT_EQ(rects[2].Width, 15u);
    EXPECT_EQ(rects[2].Height, 7u);
}

TEST(SpriteAtlasPacker, PacksSixteenSpritesWithoutOverlapAndExtrudesEdgesAndCorners)
{
    std::vector<AtlasPackInput> inputs;
    for (uint32_t i = 0; i < 16; ++i)
    {
        AtlasPackInput in;
        in.Name = "sprite_" + std::to_string(i);
        const uint32_t w = 10 + (i % 5) * 7;
        const uint32_t h = 8 + (i % 4) * 9;
        in.Image = MakeBlankRgba(w, h);
        // Leave 1 px transparent border around sprite 0 to exercise trimming + pivot compensation.
        const uint32_t pad = (i == 0) ? 1u : 0u;
        FillRectRgba(in.Image, pad, pad, w - 2 * pad, h - 2 * pad, static_cast<uint8_t>(20 + i * 12),
                     static_cast<uint8_t>(180 - i * 8), static_cast<uint8_t>(50 + i * 10), 255);
        in.PivotX = 0.5f;
        in.PivotY = 0.0f;
        in.DurationSeconds = 0.05f + 0.01f * static_cast<float32>(i);
        inputs.push_back(std::move(in));
    }

    AtlasPackOptions opts;
    opts.MaxWidth = 512;
    opts.MaxHeight = 512;
    opts.PaddingPx = 2;
    opts.ExtrudePx = 1;
    opts.PowerOfTwo = true;
    opts.TrimTransparent = true;

    const AtlasPackResult packed = PackSpriteAtlas(inputs, opts);
    ASSERT_TRUE(packed.Success) << packed.Error;
    ASSERT_TRUE(packed.AtlasImage.Valid);
    EXPECT_EQ(packed.Entries.size(), inputs.size());
    EXPECT_GT(packed.Occupancy, 0.0f);
    EXPECT_LE(packed.AtlasImage.Width, opts.MaxWidth);
    EXPECT_LE(packed.AtlasImage.Height, opts.MaxHeight);

    // Input order is preserved, sprite 0 was trimmed by 1 px on all sides.
    EXPECT_EQ(packed.Entries[0].Name, "sprite_0");
    EXPECT_EQ(packed.Entries[0].TrimLeft, 1u);
    EXPECT_EQ(packed.Entries[0].TrimTop, 1u);
    EXPECT_EQ(packed.Entries[0].Width, inputs[0].Image.Width - 2u);
    EXPECT_EQ(packed.Entries[0].Height, inputs[0].Image.Height - 2u);
    EXPECT_TRUE(packed.Entries[0].HasPivot);

    // Check in-bounds, zero overlap (including extrusion), and exact edge + corner extrusion.
    for (size_t i = 0; i < packed.Entries.size(); ++i)
    {
        const auto& a = packed.Entries[i];
        EXPECT_GE(a.X, opts.PaddingPx + opts.ExtrudePx);
        EXPECT_GE(a.Y, opts.PaddingPx + opts.ExtrudePx);
        EXPECT_LE(a.X + a.Width + opts.ExtrudePx + opts.PaddingPx, packed.AtlasImage.Width);
        EXPECT_LE(a.Y + a.Height + opts.ExtrudePx + opts.PaddingPx, packed.AtlasImage.Height);

        const auto topLeft = PixelAt(packed.AtlasImage, a.X, a.Y);
        const auto topRight = PixelAt(packed.AtlasImage, a.X + a.Width - 1, a.Y);
        const auto botLeft = PixelAt(packed.AtlasImage, a.X, a.Y + a.Height - 1);
        const auto botRight = PixelAt(packed.AtlasImage, a.X + a.Width - 1, a.Y + a.Height - 1);
        EXPECT_EQ(PixelAt(packed.AtlasImage, a.X - 1, a.Y - 1), topLeft);
        EXPECT_EQ(PixelAt(packed.AtlasImage, a.X, a.Y - 1), topLeft);
        EXPECT_EQ(PixelAt(packed.AtlasImage, a.X - 1, a.Y), topLeft);
        EXPECT_EQ(PixelAt(packed.AtlasImage, a.X + a.Width, a.Y - 1), topRight);
        EXPECT_EQ(PixelAt(packed.AtlasImage, a.X - 1, a.Y + a.Height), botLeft);
        EXPECT_EQ(PixelAt(packed.AtlasImage, a.X + a.Width, a.Y + a.Height), botRight);

        for (size_t j = i + 1; j < packed.Entries.size(); ++j)
        {
            const auto& b = packed.Entries[j];
            const bool overlapX =
                a.X < b.X + b.Width + 2 * opts.ExtrudePx && b.X < a.X + a.Width + 2 * opts.ExtrudePx;
            const bool overlapY =
                a.Y < b.Y + b.Height + 2 * opts.ExtrudePx && b.Y < a.Y + a.Height + 2 * opts.ExtrudePx;
            EXPECT_FALSE(overlapX && overlapY) << "Entries " << i << " and " << j << " overlap";
        }
    }

    // PNG encode/decode round-trip matches packed atlas dimensions and pixels.
    const std::vector<uint8_t> png =
        Image::EncodePng(packed.AtlasImage.Pixels, packed.AtlasImage.Width, packed.AtlasImage.Height);
    ASSERT_FALSE(png.empty());
    const Image::Image8 decoded = Image::Decode8(png, "packed_atlas.png", Image::DecodeChannels::Rgba);
    ASSERT_TRUE(decoded.Valid);
    EXPECT_EQ(decoded.Width, packed.AtlasImage.Width);
    EXPECT_EQ(decoded.Height, packed.AtlasImage.Height);
    EXPECT_EQ(decoded.Pixels, packed.AtlasImage.Pixels);

    // SpriteFrames round-trip via BuildAnimationFromPackedAtlas.
    const GUID atlasGuid("33333333-3333-3333-3333-333333333333");
    SpriteFrames frames(GUID::Generate(), std::filesystem::path("test://packed.spriteframes"));
    frames.AddOrReplaceAnimation(BuildAnimationFromPackedAtlas("Run", true, atlasGuid, packed.Entries));
    Vector<uint8> saved;
    ASSERT_TRUE(frames.SaveToData(saved));
    SpriteFrames reloaded(GUID::Generate(), std::filesystem::path("test://packed2.spriteframes"));
    ASSERT_TRUE(reloaded.LoadFromData(saved));
    const auto* run = reloaded.FindAnimation("Run");
    ASSERT_NE(run, nullptr);
    EXPECT_EQ(run->Frames.size(), packed.Entries.size());
    EXPECT_FLOAT_EQ(run->Frames[0].U0, packed.Entries[0].U0);
}

TEST(SpriteAtlasPacker, ReturnsFailureWhenSpritesExceedMaxSize)
{
    std::vector<AtlasPackInput> inputs;
    AtlasPackInput big;
    big.Name = "too_big";
    big.Image = MakeBlankRgba(64, 64);
    FillRectRgba(big.Image, 0, 0, 64, 64, 255, 255, 255, 255);
    inputs.push_back(std::move(big));

    AtlasPackOptions opts;
    opts.MaxWidth = 32;
    opts.MaxHeight = 32;
    const AtlasPackResult res = PackSpriteAtlas(inputs, opts);
    EXPECT_FALSE(res.Success);
    EXPECT_FALSE(res.Error.empty());
}
