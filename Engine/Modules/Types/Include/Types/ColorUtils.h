#pragma once

#include "Types/Color.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace GameEngine
{
// Shared color conversion helpers that belong in the Types module so they can be
// used without pulling in UI (or any UI-specific dependencies).
namespace ColorUtils
{
/// Pack normalized RGBA channels as 0xAARRGGBB, rounding to the nearest byte.
/// Channels are clamped to [0, 1]; no color-space conversion is performed.
inline std::uint32_t PackArgbRounded(float red, float green, float blue, float alpha)
{
    constexpr float kByteScale = 255.0f;
    constexpr float kRoundToNearest = 0.5f;
    const auto alphaByte = static_cast<std::uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * kByteScale + kRoundToNearest);
    const auto redByte = static_cast<std::uint32_t>(std::clamp(red, 0.0f, 1.0f) * kByteScale + kRoundToNearest);
    const auto greenByte = static_cast<std::uint32_t>(std::clamp(green, 0.0f, 1.0f) * kByteScale + kRoundToNearest);
    const auto blueByte = static_cast<std::uint32_t>(std::clamp(blue, 0.0f, 1.0f) * kByteScale + kRoundToNearest);
    return (alphaByte << 24) | (redByte << 16) | (greenByte << 8) | blueByte;
}

/// Unpack 0xAARRGGBB into normalized RGBA channels in [0, 1]. Inverse of
/// PackArgbRounded; no color-space conversion is performed.
inline ColorLinear UnpackArgb(std::uint32_t argb)
{
    constexpr float kInv255 = 1.0f / 255.0f;
    return {static_cast<float>((argb >> 16) & 0xFF) * kInv255, static_cast<float>((argb >> 8) & 0xFF) * kInv255,
            static_cast<float>(argb & 0xFF) * kInv255, static_cast<float>((argb >> 24) & 0xFF) * kInv255};
}

// Luminance of a LINEAR Rec.709 / sRGB-primaries colour (the engine's scene-linear space), with the
// BT.709 weights. Relative: 1 for linear white.
constexpr float LinearRec709Luminance(const float linearRgb[3])
{
    return 0.2126f * linearRgb[0] + 0.7152f * linearRgb[1] + 0.0722f * linearRgb[2];
}

// Interprets the input as sRGB-encoded ARGB (0xAARRGGBB) and converts to *linear* floats in [0,1].
inline void ARGBToLinearFloats(std::uint32_t argb, float out[4])
{
    // Colors from CSS/UI are stored as ARGB 0xAARRGGBB in sRGB space.
    std::uint8_t a8 = static_cast<std::uint8_t>((argb >> 24) & 0xFF);
    std::uint8_t r8 = static_cast<std::uint8_t>((argb >> 16) & 0xFF);
    std::uint8_t g8 = static_cast<std::uint8_t>((argb >> 8) & 0xFF);
    std::uint8_t b8 = static_cast<std::uint8_t>(argb & 0xFF);

    ColorSRGB srgb = ColorSRGB::FromSRGB255(r8, g8, b8, a8);
    ColorLinear linear = srgb.ToLinear();
    out[0] = linear.r;
    out[1] = linear.g;
    out[2] = linear.b;
    out[3] = linear.a;
}

// Packs float RGB in [0,1] into opaque ARGB (0xFFRRGGBB), clamping and rounding each channel.
// No transfer function: the bytes carry whatever encoding the floats are in.
inline std::uint32_t RgbFloatsToArgb(const float rgb[3])
{
    const auto toByte = [](float value)
    { return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return 0xFF000000u | (toByte(rgb[0]) << 16) | (toByte(rgb[1]) << 8) | toByte(rgb[2]);
}

// Unpacks the RGB bytes of an ARGB value (0xAARRGGBB) into floats in [0,1]; alpha is ignored.
// No transfer function, the inverse of RgbFloatsToArgb.
inline void ArgbToRgbFloats(std::uint32_t argb, float out[3])
{
    out[0] = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>(argb & 0xFFu) / 255.0f;
}

/// The digit layout of hex color text.
enum class HexColorForm : std::uint8_t
{
    /// "#RRGGBB": six digits. A format drops alpha; a parse gives an opaque color.
    Rgb,
    /// "#AARRGGBB": eight digits, alpha first. A parse also reads "#RRGGBB" as an opaque color.
    Argb,
};

/// Reads hex color text as 0xAARRGGBB. The leading '#' is optional and the digits may be of either case.
/// `form` sets the digit counts that the text may have. Null for all other text: white space, a sign, a
/// "0x" prefix, a bad digit or a different count. ParseHexColor("#3f5f9f", HexColorForm::Rgb) is 0xFF3F5F9F.
inline std::optional<std::uint32_t> ParseHexColor(std::string_view text, HexColorForm form)
{
    constexpr std::size_t kRgbDigits = 6;
    constexpr std::size_t kArgbDigits = 8;
    constexpr int kHexBase = 16;
    constexpr std::uint32_t kOpaque = 0xFF000000u;
    if (text.starts_with('#'))
        text.remove_prefix(1);
    const bool rgb = text.size() == kRgbDigits;
    if (!rgb && !(form == HexColorForm::Argb && text.size() == kArgbDigits))
        return std::nullopt;
    // The count check comes first, so the value fits 32 bits.
    const std::optional<std::uint64_t> value = ParseUnsigned(text, kHexBase);
    if (!value)
        return std::nullopt;
    const auto color = static_cast<std::uint32_t>(*value);
    return rgb ? (kOpaque | color) : color;
}

/// Writes 0xAARRGGBB as hex color text in `form`: a '#' and upper-case digits.
/// FormatHexColor(0x80FF0000, HexColorForm::Rgb) is "#FF0000"; with HexColorForm::Argb it is "#80FF0000".
inline std::string FormatHexColor(std::uint32_t argb, HexColorForm form)
{
    constexpr int kRgbDigits = 6;
    constexpr int kArgbDigits = 8;
    constexpr std::uint32_t kRgbMask = 0x00FFFFFFu;
    if (form == HexColorForm::Rgb)
        return "#" + ToUpperAscii(FormatHex(argb & kRgbMask, kRgbDigits));
    return "#" + ToUpperAscii(FormatHex(argb, kArgbDigits));
}

/// Luminance of a linear Rec.709 / sRGB-primaries color (the engine's scene-linear space), with the
/// BT.709 weights. Relative: 1 for linear white. Alpha is ignored.
constexpr float LinearRec709Luminance(const ColorLinear& linear)
{
    return 0.2126f * linear.r + 0.7152f * linear.g + 0.0722f * linear.b;
}

/// Interprets 0xAARRGGBB as sRGB-encoded bytes (as CSS, the UI and the color picker give it) and decodes it to a
/// linear color, each channel in [0, 1].
inline ColorLinear ArgbToLinear(std::uint32_t argb)
{
    const auto alpha = static_cast<std::uint8_t>((argb >> 24) & 0xFF);
    const auto red = static_cast<std::uint8_t>((argb >> 16) & 0xFF);
    const auto green = static_cast<std::uint8_t>((argb >> 8) & 0xFF);
    const auto blue = static_cast<std::uint8_t>(argb & 0xFF);
    return ColorSRGB::FromSRGB255(red, green, blue, alpha).ToLinear();
}

/// Encodes a linear color to sRGB bytes as 0xFFRRGGBB, each channel clamped to [0, 1]; alpha is ignored and the
/// result is opaque. The inverse of ArgbToLinear for an opaque color.
inline std::uint32_t LinearToArgb(const ColorLinear& linear)
{
    const ColorSRGB srgb = linear.ToSRGB();
    return PackArgbRounded(srgb.r, srgb.g, srgb.b, 1.0f);
}

// Convert HSV to RGB (sRGB space).
// h: hue in degrees (0-360), s: saturation (0-1), v: value (0-1)
// Returns r, g, b in range 0-1
inline void HsvToRgb(float h, float s, float v, float& r, float& g, float& b)
{
    ColorHSV hsv(h, s, v, 1.0f);
    ColorSRGB srgb = hsv.ToSRGB();
    r = srgb.r;
    g = srgb.g;
    b = srgb.b;
}

// Convert RGB to HSV (sRGB space).
// r, g, b: in range 0-1
// Returns h: hue in degrees (0-360), s: saturation (0-1), v: value (0-1)
inline void RgbToHsv(float r, float g, float b, float& h, float& s, float& v)
{
    ColorSRGB srgb(r, g, b, 1.0f);
    ColorHSV hsv = srgb.ToHSV();
    h = hsv.h;
    s = hsv.s;
    v = hsv.v;
}

// Convert HSV to ARGB packed integer (0xAARRGGBB)
inline std::uint32_t HsvToArgb(float h, float s, float v, float a = 1.0f)
{
    ColorHSV hsv(h, s, v, a);
    return hsv.ToARGB();
}

// Convert ARGB packed integer (0xAARRGGBB) to HSV
inline void ArgbToHsv(std::uint32_t argb, float& h, float& s, float& v, float& a)
{
    ColorHSV hsv = ColorHSV::FromARGB(argb);
    h = hsv.h;
    s = hsv.s;
    v = hsv.v;
    a = hsv.a;
}
} // namespace ColorUtils
} // namespace GameEngine
