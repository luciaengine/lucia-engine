#include "SpriteNormals/SpriteNormals.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::SpriteNormals;

TEST(SpriteNormalsTests, GeneratesOpenGLGreenUpNormalMapForDisk)
{
    const int32 size = 48;
    RgbaImage disk = RgbaImage::Create(size, size, 180, 180, 180, 0);
    const float32 c = size * 0.5f;
    for (int32 y = 0; y < size; ++y)
    {
        for (int32 x = 0; x < size; ++x)
        {
            const float32 dx = x - c;
            const float32 dy = y - c;
            if (dx * dx + dy * dy <= 16.0f * 16.0f)
                disk.Pixels[(static_cast<size_t>(y) * size + x) * 4 + 3] = 255;
        }
    }

    auto res = Generate(disk, GetPresetSettings(Preset::Default));
    ASSERT_FALSE(res.NormalMap.Empty());
    EXPECT_EQ(res.IslandCount, 1);

    // Top rim should point +Y (green > 128) in OpenGL convention, bottom rim < 128.
    const uint8 topG = res.NormalMap.Pixels[(static_cast<size_t>(9) * size + 24) * 4 + 1];
    const uint8 botG = res.NormalMap.Pixels[(static_cast<size_t>(39) * size + 24) * 4 + 1];
    EXPECT_GT(topG, 132u);
    EXPECT_LT(botG, 124u);
    EXPECT_FALSE(LooksLikeDirectXGreenConvention(res.NormalMap, disk));

    Settings dxSettings = GetPresetSettings(Preset::Default);
    dxSettings.DirectXConvention = true;
    auto dxRes = Generate(disk, dxSettings);
    EXPECT_TRUE(LooksLikeDirectXGreenConvention(dxRes.NormalMap, disk));
}

TEST(SpriteNormalsTests, HiResUsesInflateAndPaintDeltaSurvivesRegen)
{
    const int32 size = 140;
    RgbaImage box = RgbaImage::Create(size, size, 160, 160, 160, 0);
    for (int32 y = 4; y < size - 4; ++y)
    {
        for (int32 x = 4; x < size - 4; ++x)
            box.Pixels[(static_cast<size_t>(y) * size + x) * 4 + 3] = 255;
    }

    auto res = Generate(box, GetPresetSettings(Preset::Default));
    EXPECT_TRUE(res.UsedInflate);

    auto paint = PaintDeltaLayer::Create(size, size);
    paint.RecordStroke(70, 70, GameEngine::Mathematics::Vector3(0, 0, 1), GameEngine::Mathematics::Vector3(1, 0, 0));
    paint.ApplyTo(res.NormalMap);
    const uint8 paintedR = res.NormalMap.Pixels[(static_cast<size_t>(70) * size + 70) * 4 + 0];
    EXPECT_GT(paintedR, 200u);
}

TEST(SpriteNormalsTests, RecipeRoundTripStalenessAndLitPreview)
{
    Recipe recipe{};
    recipe.SourceHash = "abc123";
    recipe.SourceWidth = 32;
    recipe.SourceHeight = 32;
    recipe.Config = GetPresetSettings(Preset::Stones);

    Recipe loaded{};
    std::string err;
    ASSERT_TRUE(Recipe::FromJsonString(recipe.ToJsonString(), loaded, &err)) << err;
    EXPECT_FALSE(IsRecipeStale(loaded, "abc123", 32, 32));
    EXPECT_TRUE(IsRecipeStale(loaded, "def456", 32, 32));

    auto img = RgbaImage::Create(16, 16, 200, 200, 200, 255);
    auto gen = Generate(img, GetPresetSettings(Preset::Toon));
    auto lit = RenderLitPreview(img, gen.NormalMap, GameEngine::Mathematics::Vector3(0.5f, 0.5f, 0.7f), 0.2f, 3);
    EXPECT_EQ(lit.Width, 16);
    EXPECT_EQ(lit.Height, 16);
}
