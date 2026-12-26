#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class StylizedRenderingMode : std::uint8_t
{
    ContourPixelArt = 0,
    PerceptualDownsample = 1,
    GradientUpscale = 2,
    ToonQuantize = 3,
    RetroPalette = 4,
};

enum class StylizedPalettePreset : std::uint8_t
{
    AmberMonochrome = 0,
    PhosphorGreen = 1,
    SixteenColorClassic = 2,
    WarmSunset = 3,
    CoolNordic = 4,
    PastelStudio = 5,
};

struct StylizedRendering
{
    StylizedRenderingMode Mode = StylizedRenderingMode::ContourPixelArt;

    // Contour pixel-art scaler
    float ContourScaleFactor = 3.0f;
    float ContourColorThreshold = 0.08f;
    float ContourDominanceRatio = 0.98f;
    float ContourEdgeBlendWidth = 0.25f;

    // Perceptual contrast-aware downsampling
    float DownsampleScaleFactor = 0.5f;
    float DownsampleContrastStrength = 1.0f;
    float DownsampleMaxGain = 2.5f;
    float DownsampleNoiseFloor = 0.015f;
    bool DownsampleClampToUnit = true;

    // Gradient-steered spatial upscaling
    float UpscaleScaleFactor = 2.0f;
    float UpscaleEdgeSensitivity = 4.0f;
    float UpscaleDirectionalStretch = 1.5f;
    float UpscaleSharpness = 0.65f;
    bool UpscaleEnableSharpening = true;

    // Toon / cel shading ramp
    std::int32_t ToonBands = 4;
    float ToonSoftness = 0.08f;
    float ToonShadowTint[4] = {0.18f, 0.20f, 0.34f, 1.0f};
    float ToonHighlightTint[4] = {1.0f, 0.98f, 0.92f, 1.0f};
    float ToonRimThreshold = 0.65f;
    float ToonRimStrength = 0.0f;

    // Retro palette quantization
    StylizedPalettePreset PalettePreset = StylizedPalettePreset::SixteenColorClassic;
    float PaletteDitherStrength = 0.25f;
    bool PalettePreserveAlpha = true;
};

static_assert(std::is_trivially_copyable_v<StylizedRendering>,
              "StylizedRendering must remain trivially copyable for ECS");
static_assert(sizeof(StylizedRendering) <= 512,
              "StylizedRendering must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
