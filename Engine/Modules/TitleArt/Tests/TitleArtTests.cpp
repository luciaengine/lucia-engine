#include "TitleArt/TitleArt.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::TitleArt;

TEST(TitleArtTests, DocumentRoundTripAndStalenessCheck)
{
    TitleDocument doc{};
    doc.Name = "Logo";
    doc.CanvasWidth = 64;
    doc.CanvasHeight = 32;

    TitleLayer plate{};
    plate.Name = "Plate";
    plate.Kind = LayerKind::RoundedRect;
    plate.X = 8.0f;
    plate.Y = 6.0f;
    plate.Width = 48.0f;
    plate.Height = 20.0f;
    plate.Effects.OutlineEnabled = true;
    plate.Effects.OutlineWidth = 2.0f;
    plate.Effects.OuterGlowEnabled = true;
    plate.Effects.OuterGlowRadius = 4.0f;
    plate.Effects.BevelEnabled = true;
    doc.Layers.push_back(plate);

    TitleDocument loaded{};
    std::string err;
    ASSERT_TRUE(TitleDocument::FromJsonString(doc.ToJsonString(), loaded, &err)) << err;
    EXPECT_EQ(loaded.Name, "Logo");
    ASSERT_EQ(loaded.Layers.size(), 1u);

    const auto baked = BakeDocument(loaded);
    EXPECT_EQ(baked.Width, 64);
    EXPECT_EQ(baked.Height, 32);
    // Center pixel must be opaque, far corner transparent.
    EXPECT_GT(baked.SrgbRgba8[(16 * 64 + 32) * 4 + 3], 200u);
    EXPECT_EQ(baked.SrgbRgba8[3], 0u);

    BakeSidecar sidecar{baked.ContentHash, baked.Width, baked.Height, "logo.png"};
    EXPECT_FALSE(sidecar.IsStaleFor(loaded));
    loaded.Layers[0].Width = 40.0f;
    EXPECT_TRUE(sidecar.IsStaleFor(loaded));
}

TEST(TitleArtTests, JumpFloodSdfHasNegativeInteriorAndPositiveExterior)
{
    const int32 w = 32, h = 32;
    std::vector<float32> cov(w * h, 0.0f);
    for (int32 y = 10; y < 22; ++y)
        for (int32 x = 10; x < 22; ++x)
            cov[y * w + x] = 1.0f;

    const auto sdf = ComputeJumpFloodSdf(cov, w, h, 16.0f);
    EXPECT_LT(sdf[16 * w + 16], -4.0f);
    EXPECT_GT(sdf[0], 8.0f);
}
