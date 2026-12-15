#include "Engine/Rendering/ContactShadowMap.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;

namespace
{
ContactShadowReceiverDesc DefaultReceiver()
{
    ContactShadowReceiverDesc desc{};
    desc.BoundsMinXZ = {-4.0f, -4.0f};
    desc.BoundsMaxXZ = {4.0f, 4.0f};
    desc.ReceiverY = 0.0f;
    desc.MaxCasterGapY = 2.0f;
    desc.TexelsPerMeter = 16.0f;
    return desc;
}
} // namespace

TEST(ContactShadowMapTests, StaticAndDynamicFootprintsDarkenBeneathAndPreserveStaticCache)
{
    ContactShadowMap map;
    ASSERT_TRUE(map.Configure(DefaultReceiver()));
    EXPECT_EQ(map.Width(), 128u);
    EXPECT_EQ(map.Height(), 128u);

    ContactShadowFootprint table{};
    table.Center = {-1.5f, 0.0f, 0.0f};
    table.HalfExtents = {0.5f, 0.5f};
    table.Height = 0.8f;
    table.Opacity = 0.7f;
    table.Softness = 0.2f;
    map.SetStaticFootprints({&table, 1});

    // Directly under the static table is darkened by ~Opacity; far away is unoccluded.
    EXPECT_NEAR(map.SampleWorld(-1.5f, 0.0f), 0.3f, 0.02f);
    EXPECT_FLOAT_EQ(map.SampleWorld(2.5f, 2.5f), 1.0f);
    // Out-of-bounds queries return 1.0 (unoccluded).
    EXPECT_FLOAT_EQ(map.SampleWorld(50.0f, -50.0f), 1.0f);

    // Composite a moving chair at x = +1.5: both table and chair darken.
    ContactShadowFootprint chair{};
    chair.Center = {1.5f, 0.0f, 0.0f};
    chair.HalfExtents = {0.35f, 0.35f};
    chair.Height = 0.9f;
    chair.Opacity = 0.6f;
    chair.Softness = 0.2f;
    map.CompositeDynamicFootprints({&chair, 1});
    EXPECT_NEAR(map.SampleWorld(-1.5f, 0.0f), 0.3f, 0.02f);
    EXPECT_NEAR(map.SampleWorld(1.5f, 0.0f), 0.4f, 0.02f);

    // Moving the chair away clears its old shadow while keeping the cached static table intact.
    chair.Center = {1.5f, 0.0f, 2.0f};
    map.CompositeDynamicFootprints({&chair, 1});
    EXPECT_NEAR(map.SampleWorld(-1.5f, 0.0f), 0.3f, 0.02f);
    EXPECT_FLOAT_EQ(map.SampleWorld(1.5f, 0.0f), 1.0f);
    EXPECT_NEAR(map.SampleWorld(1.5f, 2.0f), 0.4f, 0.02f);
}

TEST(ContactShadowMapTests, VerticalGapFadesFloatingCastersAndRejectsSubFloorCasters)
{
    ContactShadowMap map;
    ASSERT_TRUE(map.Configure(DefaultReceiver()));

    ContactShadowFootprint grounded{};
    grounded.Center = {-2.0f, 0.0f, 0.0f};
    grounded.HalfExtents = {0.4f, 0.4f};
    grounded.Height = 1.0f;
    grounded.Opacity = 0.8f;

    ContactShadowFootprint midAir = grounded;
    midAir.Center = {0.0f, 1.0f, 0.0f}; // half of MaxCasterGapY=2.0

    ContactShadowFootprint tooHigh = grounded;
    tooHigh.Center = {2.0f, 2.5f, 0.0f}; // above MaxCasterGapY=2.0

    ContactShadowFootprint belowFloor = grounded;
    belowFloor.Center = {0.0f, -1.5f, 2.0f}; // top at y=-0.5, strictly below ReceiverY=0

    const ContactShadowFootprint casters[] = {grounded, midAir, tooHigh, belowFloor};
    map.SetStaticFootprints(casters);

    const float vGround = map.SampleWorld(-2.0f, 0.0f);
    const float vMidAir = map.SampleWorld(0.0f, 0.0f);
    const float vTooHigh = map.SampleWorld(2.0f, 0.0f);
    const float vBelow = map.SampleWorld(0.0f, 2.0f);

    EXPECT_LT(vGround, 0.3f);
    EXPECT_GT(vMidAir, vGround + 0.15f);
    EXPECT_LT(vMidAir, 0.9f);
    EXPECT_FLOAT_EQ(vTooHigh, 1.0f);
    EXPECT_FLOAT_EQ(vBelow, 1.0f);
}

TEST(ContactShadowMapTests, RotatedFootprintMatchesYawOrientationAndExportsR8Unorm)
{
    ContactShadowMap map;
    ASSERT_TRUE(map.Configure(DefaultReceiver()));

    // Long thin bench rotated 90 degrees so its long axis lies along Z instead of X.
    ContactShadowFootprint bench{};
    bench.Center = {0.0f, 0.0f, 0.0f};
    bench.HalfExtents = {1.5f, 0.2f};
    bench.YawRadians = 1.57079632679f;
    bench.Height = 0.6f;
    bench.Opacity = 0.8f;
    bench.Softness = 0.1f;
    map.SetStaticFootprints({&bench, 1});

    // Along Z (rotated long axis): strongly darkened; along X (short axis): bright outside the thin width.
    EXPECT_LT(map.SampleWorld(0.0f, 1.2f), 0.3f);
    EXPECT_GT(map.SampleWorld(1.2f, 0.0f), 0.95f);

    std::vector<uint8_t> bytes;
    map.ExportR8Unorm(bytes);
    ASSERT_EQ(bytes.size(), static_cast<size_t>(map.Width()) * map.Height());
    // Center texel must be darkened (< 80), far corner must be lit (255).
    const uint8_t centerByte = bytes[(map.Height() / 2u) * map.Width() + (map.Width() / 2u)];
    EXPECT_LT(centerByte, 80u);
    EXPECT_EQ(bytes.front(), 255u);
}

TEST(ContactShadowMapTests, RejectsInvalidReceiverDescriptions)
{
    ContactShadowMap map;
    ContactShadowReceiverDesc bad = DefaultReceiver();
    bad.BoundsMaxXZ = bad.BoundsMinXZ;
    EXPECT_FALSE(map.Configure(bad));

    bad = DefaultReceiver();
    bad.TexelsPerMeter = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(map.Configure(bad));
    EXPECT_FALSE(map.IsConfigured());
}
