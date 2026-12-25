#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::StylizedRendering
{

// Clean-room linear RGBA image buffer used by the CPU stylized-rendering pipeline and tests.
struct ImageBuffer
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::vector<ColorLinear> Pixels;

    ImageBuffer() = default;
    ImageBuffer(std::uint32_t width, std::uint32_t height, ColorLinear fill = ColorLinear(0.0f, 0.0f, 0.0f, 1.0f));

    bool IsValid() const;
    ColorLinear& At(std::uint32_t x, std::uint32_t y);
    const ColorLinear& At(std::uint32_t x, std::uint32_t y) const;
    ColorLinear SampleClamped(int x, int y) const;
    ColorLinear SampleBilinear(float u, float v) const;
    void Sanitize();
};

enum class StylizedMode : std::uint8_t
{
    ContourPixelArt = 0,
    PerceptualDownsample = 1,
    GradientUpscale = 2,
    ToonQuantize = 3,
    RetroPalette = 4
};

enum class RetroPalettePreset : std::uint8_t
{
    AmberMonochrome = 0,
    PhosphorGreen = 1,
    SixteenColorClassic = 2,
    WarmSunset = 3,
    CoolNordic = 4,
    PastelStudio = 5
};

struct ContourScaleParams
{
    float ScaleFactor = 3.0f;
    float ColorThreshold = 0.08f;
    float DominanceRatio = 0.98f;
    float EdgeBlendWidth = 0.25f;

    bool operator==(const ContourScaleParams&) const = default;
    void Sanitize();
};

struct PerceptualDownsampleParams
{
    float ScaleFactor = 0.5f;
    float ContrastStrength = 1.0f;
    float MaxGain = 2.5f;
    float NoiseFloor = 0.015f;
    bool ClampToUnit = true;

    bool operator==(const PerceptualDownsampleParams&) const = default;
    void Sanitize();
};

struct GradientUpscaleParams
{
    float ScaleFactor = 2.0f;
    float EdgeSensitivity = 4.0f;
    float DirectionalStretch = 1.5f;
    float Sharpness = 0.65f;
    bool EnableSharpening = true;

    bool operator==(const GradientUpscaleParams&) const = default;
    void Sanitize();
};

struct ToonRampParams
{
    int Bands = 4;
    float Softness = 0.08f;
    ColorLinear ShadowTint{0.18f, 0.20f, 0.34f, 1.0f};
    ColorLinear HighlightTint{1.0f, 0.98f, 0.92f, 1.0f};
    float RimThreshold = 0.65f;
    float RimStrength = 0.0f;

    bool operator==(const ToonRampParams&) const = default;
    void Sanitize();
};

struct PaletteQuantizeParams
{
    RetroPalettePreset Preset = RetroPalettePreset::SixteenColorClassic;
    float DitherStrength = 0.25f;
    bool PreserveAlpha = true;

    bool operator==(const PaletteQuantizeParams&) const = default;
    void Sanitize();
};

struct StylizedSettings
{
    StylizedMode Mode = StylizedMode::ContourPixelArt;
    ContourScaleParams Contour;
    PerceptualDownsampleParams Downsample;
    GradientUpscaleParams Upscale;
    ToonRampParams Toon;
    PaletteQuantizeParams Palette;

    bool operator==(const StylizedSettings&) const = default;
    void Sanitize();
};

struct ProcessingMetrics
{
    std::uint32_t InputWidth = 0;
    std::uint32_t InputHeight = 0;
    std::uint32_t OutputWidth = 0;
    std::uint32_t OutputHeight = 0;
    float InputLocalContrast = 0.0f;
    float OutputLocalContrast = 0.0f;
    std::size_t PaletteEntries = 0;
};

// Numeric and perceptual color utilities (all NaN/Inf safe).
float SanitizeFloat(float value, float fallback = 0.0f);
ColorLinear SanitizeColor(const ColorLinear& color);
float RelativeLuminance(const ColorLinear& color);
Mathematics::Vector3 ToVector3(const ColorLinear& color);
ColorLinear FromVector3(const Mathematics::Vector3& rgb, float alpha = 1.0f);
float PerceptualColorDistance(const ColorLinear& first, const ColorLinear& second);
float ComputeMeanLocalContrast(const ImageBuffer& image);

// 1. Contour-preserving free-scale pixel-art reconstruction.
ImageBuffer ScalePixelArtContour(const ImageBuffer& source, const ContourScaleParams& params = {});

// 2. Perceptual contrast-aware downsampling (first/second-moment variance preservation).
ImageBuffer DownsamplePerceptual(const ImageBuffer& source, const PerceptualDownsampleParams& params = {});

// 3. Gradient-steered 12-tap spatial upscaling with contrast-limited 5-sample sharpening cross.
ImageBuffer UpscaleGradientSteered(const ImageBuffer& source, const GradientUpscaleParams& params = {});

// 4. Toon/cel shading ramp evaluation and image quantization.
float EvaluateToonRamp(float intensity, const ToonRampParams& params = {});
ImageBuffer ApplyToonQuantize(const ImageBuffer& source, const ToonRampParams& params = {});

// 5. Built-in clean-room retro palettes and perceptual palette quantization with ordered dithering.
std::vector<ColorLinear> BuildBuiltInPalette(RetroPalettePreset preset);
std::string_view PalettePresetLabel(RetroPalettePreset preset);
std::string_view StylizedModeLabel(StylizedMode mode);
ImageBuffer QuantizeToPalette(const ImageBuffer& source,
                              std::span<const ColorLinear> palette,
                              float ditherStrength = 0.0f,
                              bool preserveAlpha = true);

// Unified dispatcher and diagnostics helper.
ImageBuffer ProcessImage(const ImageBuffer& source, const StylizedSettings& settings);
ProcessingMetrics ComputeMetrics(const ImageBuffer& input,
                                 const ImageBuffer& output,
                                 const StylizedSettings& settings);

// Procedural synthetic swatch image useful for live previews and automated tests.
ImageBuffer MakePreviewSwatch(std::uint32_t width, std::uint32_t height);

} // namespace GameEngine::StylizedRendering
