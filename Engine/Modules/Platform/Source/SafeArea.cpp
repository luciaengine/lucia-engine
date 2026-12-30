#include "Platform/SafeArea.h"

#include <algorithm>

namespace GameEngine::Platform
{

SafeAreaInsets SafeAreaInsets::RotateFor(ScreenOrientation orientation) const
{
    switch (orientation)
    {
        case ScreenOrientation::Portrait:
            return *this;
        case ScreenOrientation::LandscapeLeft:
            return SafeAreaInsets{Top, Bottom, Right, Left};
        case ScreenOrientation::LandscapeRight:
            return SafeAreaInsets{Bottom, Top, Left, Right};
        case ScreenOrientation::PortraitUpsideDown:
            return SafeAreaInsets{Right, Left, Bottom, Top};
    }
    return *this;
}

SafeAreaInsets SafeAreaInsets::WithExtraBanner(float extraLeft, float extraRight, float extraTop, float extraBottom) const
{
    return SafeAreaInsets{
        Left + std::max(0.0f, extraLeft),
        Right + std::max(0.0f, extraRight),
        Top + std::max(0.0f, extraTop),
        Bottom + std::max(0.0f, extraBottom),
    };
}

const std::vector<SimulatedDevicePreset>& GetSimulatedDevicePresets()
{
    static const std::vector<SimulatedDevicePreset> kPresets = {
        {"phone_notch", "Phone (Notch)", 390.0f, 844.0f, 460.0f, DisplayCutoutKind::Notch, {0.0f, 0.0f, 47.0f, 34.0f}},
        {"phone_island", "Phone (Dynamic Pill)", 393.0f, 852.0f, 460.0f, DisplayCutoutKind::DynamicIsland, {0.0f, 0.0f, 59.0f, 34.0f}},
        {"phone_punch", "Phone (Punch-Hole)", 412.0f, 915.0f, 415.0f, DisplayCutoutKind::PunchHole, {0.0f, 0.0f, 32.0f, 16.0f}},
        {"tablet_standard", "Tablet (10-inch)", 820.0f, 1180.0f, 264.0f, DisplayCutoutKind::None, {0.0f, 0.0f, 24.0f, 20.0f}},
        {"handheld_wide", "Handheld (16:10)", 1280.0f, 800.0f, 215.0f, DisplayCutoutKind::None, {0.0f, 0.0f, 0.0f, 0.0f}},
    };
    return kPresets;
}

const SimulatedDevicePreset* FindSimulatedDevicePreset(std::string_view id)
{
    for (const auto& preset : GetSimulatedDevicePresets())
    {
        if (preset.Id == id)
            return &preset;
    }
    return nullptr;
}

SafeRect ComputeSafeRect(float screenWidth, float screenHeight, const SafeAreaInsets& insets)
{
    const float w = std::max(0.0f, screenWidth - insets.Left - insets.Right);
    const float h = std::max(0.0f, screenHeight - insets.Top - insets.Bottom);
    return SafeRect{insets.Left, insets.Top, w, h};
}

} // namespace GameEngine::Platform
