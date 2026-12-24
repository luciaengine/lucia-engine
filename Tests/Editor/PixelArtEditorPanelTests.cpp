#include <gtest/gtest.h>

#include "Panels/PixelArtEditorPanel.h"
#include "Sprite2D/SpriteFrames.h"

#include <filesystem>

using namespace GameEngine;

TEST(PixelArtEditorPanelTest, PaintSymmetryOnionPlaybackAndExport)
{
    PixelArtEditorPanel panel;
    EXPECT_EQ(panel.DeclaredTabIconClass(), "dock-pixel-art-editor-icon");

    panel.SetSymmetry(Sprite2D::PixelSymmetry::Horizontal);
    panel.SetColor({20, 200, 120, 255});
    panel.SetTool(Sprite2D::PixelTool::Pencil);
    panel.PaintAtPixel(2, 3);
    EXPECT_EQ(panel.Canvas().GetLayerPixel(0, 0, 2, 3), (Sprite2D::PixelColor{20, 200, 120, 255}));
    EXPECT_EQ(panel.Canvas().GetLayerPixel(0, 0, 13, 3), (Sprite2D::PixelColor{20, 200, 120, 255}));

    panel.SetOnionSkinEnabled(true);
    EXPECT_TRUE(panel.IsOnionSkinEnabled());

    panel.Canvas().AddFrame(0.1f);
    panel.SetPlaying(true);
    EXPECT_EQ(panel.Canvas().ActiveFrameIndex(), 1u);
    panel.Update(0.12f);
    EXPECT_EQ(panel.Canvas().ActiveFrameIndex(), 0u);

    const auto dir = std::filesystem::temp_directory_path() / ("ge-pa-panel-" + GUID::Generate().ToString());
    const auto png = dir / "out.png";
    const auto sf = dir / "out.spriteframes";
    ASSERT_TRUE(panel.ExportPng(png));
    ASSERT_TRUE(panel.ExportSpriteFrames(png, sf, "sprite", GUID::Generate()));
    EXPECT_TRUE(std::filesystem::is_regular_file(png));

    Sprite2D::SpriteFrames loaded(GUID::Null(), sf);
    ASSERT_TRUE(loaded.Load());
    const auto* anim = loaded.FindAnimation("sprite");
    ASSERT_NE(anim, nullptr);
    EXPECT_EQ(anim->Frames.size(), 2u);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
