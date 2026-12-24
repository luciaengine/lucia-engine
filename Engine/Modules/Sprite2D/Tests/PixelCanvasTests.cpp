#include <gtest/gtest.h>

#include "Image/Decode.h"
#include "Sprite2D/PixelCanvas.h"
#include "Sprite2D/SpriteFrames.h"

#include <filesystem>
#include <fstream>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Sprite2D;

TEST(PixelCanvasTests, LayersCompositingUndoRedoAndOnionSkin)
{
    PixelCanvas canvas(8, 8);
    canvas.BeginStroke();
    canvas.PlotPixel(2, 2, {255, 0, 0, 255}, false);
    canvas.EndStroke();
    EXPECT_EQ(canvas.SamplePixel(0, 2, 2), (PixelColor{255, 0, 0, 255}));

    canvas.AddLayer("Overlay");
    canvas.SetLayerOpacity(1, 0.5f);
    canvas.PlotPixel(2, 2, {0, 0, 255, 255}, true);
    const PixelColor blended = canvas.SamplePixel(0, 2, 2);
    EXPECT_GT(blended.R, 100u);
    EXPECT_GT(blended.B, 100u);
    EXPECT_EQ(blended.A, 255u);

    ASSERT_TRUE(canvas.Undo());
    EXPECT_EQ(canvas.SamplePixel(0, 2, 2), (PixelColor{255, 0, 0, 255}));
    ASSERT_TRUE(canvas.Redo());
    EXPECT_GT(canvas.SamplePixel(0, 2, 2).B, 100u);

    canvas.AddFrame(0.1f);
    std::vector<uint8> onion;
    canvas.CompositeWithOnionSkin(1, true, false, 0.5f, onion);
    const size_t idx = (2u * 8u + 2u) * 4u;
    EXPECT_GT(onion[idx + 3], 0u);
    EXPECT_GT(onion[idx + 2], onion[idx + 0]); // cool cyan tint from previous frame
}

TEST(PixelCanvasTests, SymmetryLineRectFloodFillAndExport)
{
    PixelCanvas canvas(8, 8);
    canvas.SetSymmetry(PixelSymmetry::Horizontal);
    canvas.PlotPixel(1, 1, {255, 255, 0, 255}, true);
    EXPECT_EQ(canvas.GetLayerPixel(0, 0, 1, 1), (PixelColor{255, 255, 0, 255}));
    EXPECT_EQ(canvas.GetLayerPixel(0, 0, 6, 1), (PixelColor{255, 255, 0, 255}));

    canvas.SetSymmetry(PixelSymmetry::None);
    canvas.DrawLine(0, 0, 7, 0, {0, 255, 0, 255}, true);
    EXPECT_EQ(canvas.GetLayerPixel(0, 0, 4, 0), (PixelColor{0, 255, 0, 255}));

    canvas.DrawRect(0, 4, 3, 7, {255, 0, 255, 255}, false, true);
    const uint32 filled = canvas.FloodFill(1, 5, {0, 255, 255, 255}, true);
    EXPECT_EQ(filled, 4u);
    EXPECT_EQ(canvas.GetLayerPixel(0, 0, 2, 6), (PixelColor{0, 255, 255, 255}));

    canvas.AddFrame(0.15f);
    canvas.PlotPixel(3, 3, {255, 128, 0, 255}, true);

    const auto dir = std::filesystem::temp_directory_path() / ("ge-pixel-canvas-" + GUID::Generate().ToString());
    const auto framePng = dir / "frame0.png";
    const auto atlasPng = dir / "atlas.png";
    const auto sfPath = dir / "anim.spriteframes";
    const GUID sheetGuid = GUID::Generate();

    ASSERT_TRUE(canvas.ExportFramePng(0, framePng));
    ASSERT_TRUE(canvas.ExportToSpriteFrames(atlasPng, sfPath, "paint", sheetGuid));

    EXPECT_TRUE(std::filesystem::is_regular_file(framePng));
    EXPECT_TRUE(std::filesystem::is_regular_file(atlasPng));
    SpriteFrames loaded(GUID::Null(), sfPath);
    ASSERT_TRUE(loaded.Load());
    const auto* anim = loaded.FindAnimation("paint");
    ASSERT_NE(anim, nullptr);
    EXPECT_EQ(anim->Frames.size(), 2u);
    EXPECT_EQ(anim->Frames[0].TextureGuid, sheetGuid);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
