#include "PromptFiles/PromptInk.h"

#include "PromptFiles/PromptMarks.h"
#include "Image/Decode.h"
#include "UI/UIPrimitive.h"

#include <gtest/gtest.h>

#include <limits>

namespace GameEngine
{
namespace
{
const auto kAmber = UI::PackColorU8(255, 203, 82, 255);
const auto kMint = UI::PackColorU8(83, 249, 221, 255);

TEST(PromptInkTests, AStrokeIsOneUndoAndTheUnderlyingPictureStaysUnchanged)
{
    const Image::Image8 original{std::vector<uint8_t>(400 * 200 * 4, 240), 400, 200, 4, true};
    const std::vector<uint32_t> times{100, 220, 320, 410, 560, 650};
    PromptInk ink;
    ASSERT_TRUE(ink.Begin({0.2f, 0.5f}, kAmber, 0.02f));
    EXPECT_FALSE(ink.Extend({0.2f, 0.5f}));
    ASSERT_TRUE(ink.Extend({0.8f, 0.5f}));
    ASSERT_TRUE(ink.Begin({0.5f, 0.5f}, kMint, 0.025f));
    auto check = [&](uint32_t expected) {
        const auto output = ink.Apply(original, "Marked clip.png", times);
        ASSERT_TRUE(output.File) << output.Refusal;
        const auto& file = *output.File;
        EXPECT_TRUE(file.BlockPath.empty());
        ASSERT_EQ(file.Marks != nullptr, !ink.Empty());
        if (file.Marks)
        {
            EXPECT_FALSE(file.Marks->SourceBytes.empty());
            ASSERT_EQ(file.Marks->Layers.size(), 1u);
            EXPECT_EQ(file.Marks->Layers.front().size(), ink.Strokes().size());
        }
        EXPECT_FALSE(file.InProject);
        EXPECT_EQ(file.MediaType, "image/png");
        EXPECT_EQ(file.FrameTimesMs, times);
        const auto decoded = Image::Decode8(
            {reinterpret_cast<const uint8_t*>(file.Bytes.data()), file.Bytes.size()}, file.Name, Image::DecodeChannels::Rgba);
        ASSERT_TRUE(decoded.Valid);
        ASSERT_EQ(decoded.Pixels.size(), original.Pixels.size());
        const auto pixel = [&](size_t x, size_t y) {
            const auto* p = decoded.Pixels.data() + (y * 400 + x) * 4;
            return UI::PackColorU8(p[0], p[1], p[2], p[3]);
        };
        EXPECT_EQ(pixel(200, 100), expected);
        EXPECT_EQ(pixel(100, 100), ink.Empty() ? 0xf0f0f0f0u : kAmber);
        EXPECT_EQ(pixel(200, 80), 0xf0f0f0f0u);
        EXPECT_EQ(pixel(30, 100), 0xf0f0f0f0u);
    };
    check(kMint);
    ink.Undo();
    check(kAmber);
    ink.Clear();
    check(0xf0f0f0f0u); // Empty markup still attaches an untouched Game View picture.
    EXPECT_TRUE(ink.Empty());
    EXPECT_EQ(original.Pixels, std::vector<uint8_t>(400 * 200 * 4, 240));
}

TEST(PromptInkTests, InvalidSamplesCannotPaintAndAnIncompleteSourceDoesNotProduceAnImage)
{
    PromptInk ink;
    EXPECT_FALSE(ink.Extend({0.2f, 0.2f}));
    EXPECT_FALSE(ink.Begin({0.5f, -0.5f}, kAmber, 0.01f));
    EXPECT_FALSE(ink.Begin({0.5f, std::numeric_limits<float>::quiet_NaN()}, kAmber, 0.01f));
    EXPECT_FALSE(ink.Begin({0.5f, 0.5f}, kAmber, 2.0f));
    ASSERT_TRUE(ink.Begin({1.0f, 1.0f}, kAmber, 0.01f));
    EXPECT_FALSE(ink.Extend({1.5f, 0.5f}));
    ASSERT_EQ(ink.Strokes().size(), 1u);
    EXPECT_EQ(ink.Strokes()[0].Points.size(), 1u);
    const auto result = ink.Apply({{255}, 10, 10, 4, true}, "Broken.png", {});
    EXPECT_FALSE(result.File);
    EXPECT_FALSE(result.Refusal.empty());
}
} // namespace
} // namespace GameEngine
