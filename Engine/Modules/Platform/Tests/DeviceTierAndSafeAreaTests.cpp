#include "Platform/DeviceTier.h"
#include "Platform/SafeArea.h"

#include <gtest/gtest.h>

using namespace GameEngine::Platform;

TEST(DeviceTierAndSafeAreaTests, CapsOnlyDownwardAndRotatesInsets)
{
    const auto lowCaps = GetQualityCapsForTier(DeviceTier::Low);
    const auto highCaps = GetQualityCapsForTier(DeviceTier::High);
    EXPECT_LT(lowCaps.MaxShadowResolution, highCaps.MaxShadowResolution);
    EXPECT_EQ(CapQualityDownward(4096u, lowCaps.MaxShadowResolution), lowCaps.MaxShadowResolution);
    EXPECT_EQ(CapQualityDownward(512u, lowCaps.MaxShadowResolution), 512u);

    const auto* preset = FindSimulatedDevicePreset("phone_notch");
    ASSERT_NE(preset, nullptr);
    const auto rot = preset->PortraitInsets.RotateFor(ScreenOrientation::LandscapeLeft);
    EXPECT_FLOAT_EQ(rot.Left, preset->PortraitInsets.Top);
    const auto rect = ComputeSafeRect(preset->PortraitWidth, preset->PortraitHeight,
                                      preset->PortraitInsets.WithExtraBanner(0, 0, 0, 50.0f));
    EXPECT_NEAR(rect.Height, preset->PortraitHeight - 47.0f - 84.0f, 1e-3f);
}
