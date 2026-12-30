#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Platform
{

enum class ScreenOrientation : uint8_t
{
    Portrait = 0,
    LandscapeLeft = 1,
    LandscapeRight = 2,
    PortraitUpsideDown = 3,
};

enum class DisplayCutoutKind : uint8_t
{
    None = 0,
    Notch,
    DynamicIsland,
    PunchHole,
};

struct SafeAreaInsets
{
    float Left = 0.0f;
    float Right = 0.0f;
    float Top = 0.0f;
    float Bottom = 0.0f;

    SafeAreaInsets RotateFor(ScreenOrientation orientation) const;
    SafeAreaInsets WithExtraBanner(float extraLeft, float extraRight, float extraTop, float extraBottom) const;
};

struct SafeRect
{
    float X = 0.0f;
    float Y = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
};

struct SimulatedDevicePreset
{
    std::string Id;
    std::string DisplayName;
    float PortraitWidth = 390.0f;
    float PortraitHeight = 844.0f;
    float Dpi = 460.0f;
    DisplayCutoutKind Cutout = DisplayCutoutKind::None;
    SafeAreaInsets PortraitInsets{};
};

/// Returns built-in mobile/handheld device simulation presets for Game View preview and MCP tests.
const std::vector<SimulatedDevicePreset>& GetSimulatedDevicePresets();
const SimulatedDevicePreset* FindSimulatedDevicePreset(std::string_view id);

/// Computes the usable safe rectangle in logical pixels given screen dimensions and rotated insets.
SafeRect ComputeSafeRect(float screenWidth, float screenHeight, const SafeAreaInsets& insets);

} // namespace GameEngine::Platform
