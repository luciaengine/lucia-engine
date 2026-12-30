#include "TextureSynthesis/TextureSynthesis.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::TextureSynthesis;

TEST(TextureSynthesisTests, DeterministicAndTransfersCompanionMaps)
{
    RgbaBuffer ex = RgbaBuffer::Create(16, 16, 4);
    RgbaBuffer rough = RgbaBuffer::Create(16, 16, 1);
    for (int32 y = 0; y < 16; ++y)
    {
        for (int32 x = 0; x < 16; ++x)
        {
            const size_t i = static_cast<size_t>(y) * 16 + x;
            const bool checker = ((x / 4 + y / 4) & 1) == 0;
            ex.Data[i * 4 + 0] = checker ? 200 : 60;
            ex.Data[i * 4 + 1] = checker ? 180 : 70;
            ex.Data[i * 4 + 2] = checker ? 160 : 80;
            ex.Data[i * 4 + 3] = 255;
            rough.Data[i] = checker ? 50 : 210;
        }
    }

    SynthesisRequest req{};
    req.Examples.push_back(ex);
    req.CompanionMaps.push_back(rough);
    req.Params.OutputWidth = 24;
    req.Params.OutputHeight = 24;
    req.Params.PyramidLevels = 3;
    req.Params.RandomCandidates = 8;
    req.Params.Seed = 42;

    const auto r1 = Synthesize(req);
    const auto r2 = Synthesize(req);
    ASSERT_TRUE(r1.Succeeded()) << r1.Error;
    ASSERT_TRUE(r2.Succeeded()) << r2.Error;
    EXPECT_EQ(r1.Output.Data, r2.Output.Data);
    ASSERT_EQ(r1.SynthesizedCompanions.size(), 1u);
    EXPECT_EQ(r1.SynthesizedCompanions[0].Width, 24);
    EXPECT_EQ(r1.SynthesizedCompanions[0].Height, 24);
    EXPECT_EQ(r1.SynthesizedCompanions[0].Data, r2.SynthesizedCompanions[0].Data);
}

TEST(TextureSynthesisTests, InpaintKeepsUnmaskedCenterPixels)
{
    RgbaBuffer ex = RgbaBuffer::Create(16, 16, 4);
    for (size_t i = 0; i < ex.PixelCount(); ++i)
    {
        ex.Data[i * 4 + 0] = 100;
        ex.Data[i * 4 + 1] = 150;
        ex.Data[i * 4 + 2] = 200;
        ex.Data[i * 4 + 3] = 255;
    }

    SynthesisRequest req{};
    req.Examples.push_back(ex);
    req.Params.Mode = SynthesisMode::Inpaint;
    req.Params.OutputWidth = 16;
    req.Params.OutputHeight = 16;
    req.InpaintMask.assign(16 * 16, 0);
    req.InpaintMask[0] = 1; // regenerate corner only

    const auto res = Synthesize(req);
    ASSERT_TRUE(res.Succeeded()) << res.Error;
    const size_t center = (8 * 16 + 8) * 4;
    EXPECT_EQ(res.Output.Data[center + 0], 100u);
    EXPECT_EQ(res.Output.Data[center + 1], 150u);
    EXPECT_EQ(res.Output.Data[center + 2], 200u);
}
