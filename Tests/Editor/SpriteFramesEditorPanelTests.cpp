#include <gtest/gtest.h>

#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Panels/SpriteFramesEditorPanel.h"
#include "Types/StringId.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Registration/ElementRegistration.h"

#include <filesystem>
#include <fstream>
#include <vector>

using namespace GameEngine;

namespace
{

std::filesystem::path MakeTempDir(const char* prefix)
{
    const auto dir = std::filesystem::temp_directory_path() / (std::string(prefix) + "-" + GUID::Generate().ToString());
    std::filesystem::create_directories(dir);
    return dir;
}

void FillRect(std::vector<uint8_t>& rgba, uint32_t imgW, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
              uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    for (uint32_t y = y0; y < y0 + h; ++y)
    {
        for (uint32_t x = x0; x < x0 + w; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * imgW + x) * 4u;
            rgba[idx + 0] = r;
            rgba[idx + 1] = g;
            rgba[idx + 2] = b;
            rgba[idx + 3] = a;
        }
    }
}

bool WriteSolidPng(const std::filesystem::path& path, uint32_t w, uint32_t h,
                   uint32_t x0, uint32_t y0, uint32_t rw, uint32_t rh,
                   uint8_t r, uint8_t g, uint8_t b)
{
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4u, 0u);
    FillRect(rgba, w, x0, y0, rw, rh, r, g, b, 255u);
    return Image::WritePngFile(path, rgba, w, h);
}

class SpriteFramesEditorPanelTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { UIRegistration::RegisterBuiltInControls(); }
    void SetUp() override { m_Dir = MakeTempDir("ge-sf-editor-panel"); }
    void TearDown() override
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Dir, ec);
    }

    std::filesystem::path m_Dir;
};

} // namespace

TEST_F(SpriteFramesEditorPanelTest, GridSlicePivotEditPlaybackAndSaveReload)
{
    const auto sheetPath = m_Dir / "sheet.png";
    // 64x32 sheet with 3 opaque 16x16 cells in row 0, leaving cell (3,0) and row 1 empty.
    std::vector<uint8_t> rgba(64u * 32u * 4u, 0u);
    FillRect(rgba, 64, 0, 0, 16, 16, 255, 0, 0, 255);
    FillRect(rgba, 64, 16, 0, 16, 16, 0, 255, 0, 255);
    FillRect(rgba, 64, 32, 0, 16, 16, 0, 0, 255, 255);
    ASSERT_TRUE(Image::WritePngFile(sheetPath, rgba, 64, 32));

    SpriteFramesEditorPanel panel;
    EXPECT_EQ(panel.DeclaredTabIconClass(), "dock-sprite-frames-editor-icon");

    const GUID sheetGuid = GUID::Generate();
    Sprite2D::GridSliceOptions opts{};
    opts.CellWidthPx = 16;
    opts.CellHeightPx = 16;
    opts.SkipFullyTransparent = true;

    ASSERT_TRUE(panel.SliceCurrentSheetGrid(sheetPath, sheetGuid, opts, "walk", 10.0f, true));
    const auto* anim = panel.GetSpriteFrames().FindAnimation("walk");
    ASSERT_NE(anim, nullptr);
    ASSERT_EQ(anim->Frames.size(), 3u);
    EXPECT_EQ(panel.SelectedAnimationName(), "walk");
    EXPECT_EQ(panel.SelectedFrameIndex(), 0u);

    ASSERT_TRUE(panel.ApplyPivotToSelectedFrame(0.5f, 0.0f));
    EXPECT_TRUE(anim->Frames[0].HasPivot);
    EXPECT_FLOAT_EQ(anim->Frames[0].PivotX, 0.5f);
    EXPECT_FLOAT_EQ(anim->Frames[0].PivotY, 0.0f);

    ASSERT_TRUE(panel.ApplyPivotToSelectedAnimation(0.25f, 0.75f));
    for (const auto& frame : anim->Frames)
    {
        EXPECT_TRUE(frame.HasPivot);
        EXPECT_FLOAT_EQ(frame.PivotX, 0.25f);
        EXPECT_FLOAT_EQ(frame.PivotY, 0.75f);
    }

    // Playback stepping at 10 fps (0.1 s per frame).
    panel.SetPlaying(true);
    panel.Update(0.12f);
    EXPECT_EQ(panel.SelectedFrameIndex(), 1u);
    panel.Update(0.10f);
    EXPECT_EQ(panel.SelectedFrameIndex(), 2u);

    const auto outPath = m_Dir / "hero.spriteframes";
    ASSERT_TRUE(panel.SaveToPath(outPath));

    SpriteFramesEditorPanel reloaded;
    ASSERT_TRUE(reloaded.OpenSpriteFramesPath(outPath));
    const auto* rAnim = reloaded.GetSpriteFrames().FindAnimation("walk");
    ASSERT_NE(rAnim, nullptr);
    ASSERT_EQ(rAnim->Frames.size(), 3u);
    EXPECT_FLOAT_EQ(rAnim->Frames[1].PivotX, 0.25f);
    EXPECT_FLOAT_EQ(rAnim->Frames[1].PivotY, 0.75f);
    EXPECT_EQ(rAnim->Frames[0].TextureGuid, sheetGuid);
}

TEST_F(SpriteFramesEditorPanelTest, AutoAlphaSliceFindsSeparateIslands)
{
    const auto sheetPath = m_Dir / "islands.png";
    std::vector<uint8_t> rgba(48u * 24u * 4u, 0u);
    FillRect(rgba, 48, 2, 2, 10, 12, 255, 128, 0, 255);
    FillRect(rgba, 48, 22, 4, 8, 8, 0, 200, 255, 255);
    ASSERT_TRUE(Image::WritePngFile(sheetPath, rgba, 48, 24));

    SpriteFramesEditorPanel panel;
    Sprite2D::AutoSliceOptions opts{};
    opts.AlphaThreshold = 1;
    opts.MergeDistancePx = 0;

    ASSERT_TRUE(panel.SliceCurrentSheetAutoAlpha(sheetPath, GUID::Generate(), opts, "idle", 8.0f, true));
    const auto* anim = panel.GetSpriteFrames().FindAnimation("idle");
    ASSERT_NE(anim, nullptr);
    ASSERT_EQ(anim->Frames.size(), 2u);
    EXPECT_LT(anim->Frames[0].U0, anim->Frames[1].U0);
}

TEST_F(SpriteFramesEditorPanelTest, PackFolderBuildsTrimmedAtlasAndAnimation)
{
    const auto inputDir = m_Dir / "frames";
    std::filesystem::create_directories(inputDir);
    ASSERT_TRUE(WriteSolidPng(inputDir / "01_a.png", 16, 16, 4, 4, 6, 8, 255, 0, 0));
    ASSERT_TRUE(WriteSolidPng(inputDir / "02_b.png", 16, 16, 2, 2, 10, 10, 0, 255, 0));
    ASSERT_TRUE(WriteSolidPng(inputDir / "03_c.png", 16, 16, 6, 3, 4, 12, 0, 0, 255));

    const auto outAtlas = m_Dir / "packed_atlas.png";
    const GUID atlasGuid = GUID::Generate();

    SpriteFramesEditorPanel panel;
    Sprite2D::AtlasPackOptions opts{};
    opts.PaddingPx = 2;
    opts.ExtrudePx = 1;
    opts.TrimTransparent = true;
    opts.PowerOfTwo = true;

    ASSERT_TRUE(panel.PackFolderIntoAnimation(inputDir, outAtlas, atlasGuid, "run", opts, 12.0f, true));
    EXPECT_TRUE(std::filesystem::is_regular_file(outAtlas));

    std::ifstream f(outAtlas, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(f.is_open());
    std::vector<uint8_t> bytes(static_cast<size_t>(f.tellg()));
    f.seekg(0);
    ASSERT_TRUE(f.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
    const Image::Image8 decoded = Image::Decode8(bytes, outAtlas.string(), Image::DecodeChannels::Rgba);
    ASSERT_TRUE(decoded.Valid);
    EXPECT_GT(decoded.Width, 0u);
    EXPECT_GT(decoded.Height, 0u);

    const auto* anim = panel.GetSpriteFrames().FindAnimation("run");
    ASSERT_NE(anim, nullptr);
    ASSERT_EQ(anim->Frames.size(), 3u);
    EXPECT_EQ(anim->Frames[0].Name, "01_a");
    EXPECT_EQ(anim->Frames[1].Name, "02_b");
    EXPECT_EQ(anim->Frames[2].Name, "03_c");
    for (const auto& frame : anim->Frames)
    {
        EXPECT_EQ(frame.TextureGuid, atlasGuid);
        EXPECT_TRUE(frame.HasPivot);
    }
}

TEST_F(SpriteFramesEditorPanelTest, LayoutInstantiatesAtlasCanvasAndBindsToolbarAndDefaults)
{
    SpriteFramesEditorPanel panel;
    auto* canvas = dynamic_cast<SpriteFramesAtlasCanvas*>(panel.FindById("SpriteFramesAtlasCanvas"_sid));
    ASSERT_NE(canvas, nullptr);
    EXPECT_EQ(canvas->GetTagId(), "spriteframesatlascanvas"_sid);
    EXPECT_TRUE(canvas->HasClass("sprite-frames-canvas"));

    auto* mode = dynamic_cast<Dropdown*>(panel.FindById("SpriteFramesSliceMode"_sid));
    auto* width = dynamic_cast<IntField*>(panel.FindById("SpriteFramesCellW"_sid));
    auto* fps = dynamic_cast<FloatField*>(panel.FindById("SpriteFramesFpsField"_sid));
    auto* loop = dynamic_cast<Checkbox*>(panel.FindById("SpriteFramesLoopCheckbox"_sid));
    auto* trim = dynamic_cast<Checkbox*>(panel.FindById("SpriteFramesTrimOnSlice"_sid));
    auto* packTrim = dynamic_cast<Checkbox*>(panel.FindById("SpriteFramesPackTrim"_sid));
    ASSERT_TRUE(mode && width && fps && loop && trim && packTrim);
    EXPECT_EQ(mode->GetSelectedValue(), "grid");
    EXPECT_EQ(width->GetValue(), 16);
    EXPECT_FLOAT_EQ(fps->GetValue(), 10.0f);
    EXPECT_TRUE(loop->IsChecked());
    EXPECT_FALSE(trim->IsChecked());
    EXPECT_TRUE(packTrim->IsChecked());

    auto* create = dynamic_cast<Button*>(panel.FindById("SpriteFramesNewAnimButton"_sid));
    auto* play = dynamic_cast<Button*>(panel.FindById("SpriteFramesPlayButton"_sid));
    auto* remove = dynamic_cast<Button*>(panel.FindById("SpriteFramesDeleteAnimButton"_sid));
    ASSERT_TRUE(create && play && remove);
    create->TriggerClick();
    ASSERT_EQ(panel.GetSpriteFrames().Animations().size(), 1u);
    play->TriggerClick();
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_EQ(play->GetText(), "Pause");
    play->TriggerClick();
    EXPECT_FALSE(panel.IsPlaying());
    EXPECT_EQ(play->GetText(), "Play");
    remove->TriggerClick();
    EXPECT_TRUE(panel.GetSpriteFrames().Animations().empty());
}

TEST_F(SpriteFramesEditorPanelTest, LayoutHierarchyUsesStyledWorkspaceAndFrameStripRow)
{
    const auto sheetPath = m_Dir / "strip_sheet.png";
    std::vector<uint8_t> rgba(32u * 16u * 4u, 0u);
    FillRect(rgba, 32, 0, 0, 16, 16, 255, 0, 0, 255);
    FillRect(rgba, 32, 16, 0, 16, 16, 0, 255, 0, 255);
    ASSERT_TRUE(Image::WritePngFile(sheetPath, rgba, 32, 16));

    SpriteFramesEditorPanel panel;
    EXPECT_TRUE(panel.HasClass("sprite-frames-panel"));

    UIElement* toolbar = panel.FindById("SpriteFramesToolbar"_sid);
    ASSERT_NE(toolbar, nullptr);
    EXPECT_TRUE(toolbar->HasClass("sprite-frames-toolbar"));

    auto* strip = dynamic_cast<ScrollView*>(panel.FindById("SpriteFramesFrameStrip"_sid));
    ASSERT_NE(strip, nullptr);
    EXPECT_TRUE(strip->HasClass("sprite-frames-strip"));

    ASSERT_NE(panel.FindById("SpriteFramesSliceRow1"_sid), nullptr);
    ASSERT_NE(panel.FindById("SpriteFramesSliceRow2"_sid), nullptr);
    ASSERT_NE(panel.FindById("SpriteFramesSliceRow3"_sid), nullptr);
    ASSERT_NE(panel.FindById("SpriteFramesPivotPresetsRow"_sid), nullptr);
    ASSERT_NE(panel.FindById("SpriteFramesPackOutRow"_sid), nullptr);
    ASSERT_NE(panel.FindById("SpriteFramesPackOptsRow"_sid), nullptr);

    Sprite2D::GridSliceOptions opts{};
    opts.CellWidthPx = 16;
    opts.CellHeightPx = 16;
    opts.SkipFullyTransparent = true;
    ASSERT_TRUE(panel.SliceCurrentSheetGrid(sheetPath, GUID::Generate(), opts, "strip", 10.0f, true));

    UIElement* frame0 = panel.FindById("SpriteFrameBtn_0"_sid);
    auto* frame1 = dynamic_cast<Button*>(panel.FindById("SpriteFrameBtn_1"_sid));
    ASSERT_NE(frame0, nullptr);
    ASSERT_NE(frame1, nullptr);
    ASSERT_NE(frame0->GetParent(), nullptr);
    EXPECT_TRUE(frame0->GetParent()->HasClass("sprite-frames-strip-content"));
    EXPECT_EQ(frame0->GetParent(), frame1->GetParent());
    EXPECT_EQ(frame1->GetParent()->GetParent(), strip->GetViewport());
    frame1->TriggerClick();
    EXPECT_EQ(panel.SelectedFrameIndex(), 1u);
    auto* bottom = dynamic_cast<Button*>(panel.FindById("SpriteFramesPivotBottom"_sid));
    ASSERT_NE(bottom, nullptr);
    bottom->TriggerClick();
    const auto* animation = panel.GetSpriteFrames().FindAnimation("strip");
    ASSERT_NE(animation, nullptr);
    ASSERT_EQ(animation->Frames.size(), 2u);
    EXPECT_FLOAT_EQ(animation->Frames[1].PivotY, 0.0f);
    EXPECT_FLOAT_EQ(animation->Frames[0].PivotY, 0.5f);
}
