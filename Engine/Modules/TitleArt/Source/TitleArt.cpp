// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Title Art core document, bounded Jump-Flood SDF compositor, and baker adapted in design
// from Arakuma-Studio/JasperEngine docs/specs/S80-title-art-core.md.

#include "TitleArt/TitleArt.h"

#include "Mathematics/Interpolation.h"
#include "Types/Sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace GameEngine::TitleArt
{
namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

float32 LinearToSrgbByte(float32 c)
{
    const float32 clamped = Math::Clamp01(c);
    const float32 s = (clamped <= 0.0031308f) ? (clamped * 12.92f) : (1.055f * std::pow(clamped, 1.0f / 2.4f) - 0.055f);
    return std::clamp(s * 255.0f, 0.0f, 255.0f);
}

float32 Luminance(const ColorLinear& c)
{
    return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
}

ColorLinear SetLuminance(ColorLinear c, float32 lum)
{
    const float32 d = lum - Luminance(c);
    c.r += d;
    c.g += d;
    c.b += d;
    const float32 l = Luminance(c);
    const float32 n = std::min({c.r, c.g, c.b});
    const float32 x = std::max({c.r, c.g, c.b});
    if (n < 0.0f && (l - n) > 1e-5f)
    {
        c.r = l + ((c.r - l) * l) / (l - n);
        c.g = l + ((c.g - l) * l) / (l - n);
        c.b = l + ((c.b - l) * l) / (l - n);
    }
    if (x > 1.0f && (x - l) > 1e-5f)
    {
        c.r = l + ((c.r - l) * (1.0f - l)) / (x - l);
        c.g = l + ((c.g - l) * (1.0f - l)) / (x - l);
        c.b = l + ((c.b - l) * (1.0f - l)) / (x - l);
    }
    return c;
}

float32 BlendChannelSoftLight(float32 b, float32 s)
{
    if (s <= 0.5f)
        return b - (1.0f - 2.0f * s) * b * (1.0f - b);
    const float32 d = (b <= 0.25f) ? (((16.0f * b - 12.0f) * b + 4.0f) * b) : std::sqrt(std::max(0.0f, b));
    return b + (2.0f * s - 1.0f) * (d - b);
}

struct JfaSeed
{
    int32 X = -1;
    int32 Y = -1;
};

std::vector<float32> JfaPass(const std::vector<uint8>& isTarget, int32 width, int32 height, float32 maxReach)
{
    const size_t total = static_cast<size_t>(width) * height;
    std::vector<JfaSeed> cur(total);
    std::vector<JfaSeed> nxt(total);
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * width + x;
            if (isTarget[idx])
                cur[idx] = JfaSeed{x, y};
        }
    }

    int32 step = 1;
    const int32 targetReach = std::max(1, static_cast<int32>(std::ceil(maxReach)));
    while (step * 2 <= targetReach)
        step *= 2;

    for (; step >= 1; step /= 2)
    {
        for (int32 y = 0; y < height; ++y)
        {
            for (int32 x = 0; x < width; ++x)
            {
                const size_t idx = static_cast<size_t>(y) * width + x;
                JfaSeed best = cur[idx];
                float32 bestDistSq = (best.X >= 0)
                                         ? static_cast<float32>((best.X - x) * (best.X - x) + (best.Y - y) * (best.Y - y))
                                         : std::numeric_limits<float32>::infinity();

                for (int32 dy = -1; dy <= 1; ++dy)
                {
                    const int32 ny = y + dy * step;
                    if (ny < 0 || ny >= height)
                        continue;
                    for (int32 dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        const int32 nx = x + dx * step;
                        if (nx < 0 || nx >= width)
                            continue;
                        const JfaSeed cand = cur[static_cast<size_t>(ny) * width + nx];
                        if (cand.X < 0)
                            continue;
                        const float32 dSq = static_cast<float32>((cand.X - x) * (cand.X - x) + (cand.Y - y) * (cand.Y - y));
                        if (dSq < bestDistSq)
                        {
                            bestDistSq = dSq;
                            best = cand;
                        }
                    }
                }
                nxt[idx] = best;
            }
        }
        cur.swap(nxt);
    }

    std::vector<float32> dist(total, maxReach);
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * width + x;
            if (cur[idx].X >= 0)
            {
                const float32 dx = static_cast<float32>(cur[idx].X - x);
                const float32 dy = static_cast<float32>(cur[idx].Y - y);
                dist[idx] = std::min(maxReach, std::sqrt(dx * dx + dy * dy));
            }
        }
    }
    return dist;
}

std::vector<float32> RasterizeLayerCoverage(const TitleLayer& layer, int32 canvasW, int32 canvasH)
{
    std::vector<float32> cov(static_cast<size_t>(canvasW) * canvasH, 0.0f);
    if (layer.Kind == LayerKind::RoundedRect)
    {
        const float32 cx = layer.X + layer.Width * 0.5f;
        const float32 cy = layer.Y + layer.Height * 0.5f;
        const float32 hx = std::max(0.5f, layer.Width * 0.5f);
        const float32 hy = std::max(0.5f, layer.Height * 0.5f);
        const float32 r = std::clamp(layer.CornerRadius, 0.0f, std::min(hx, hy));
        for (int32 y = 0; y < canvasH; ++y)
        {
            for (int32 x = 0; x < canvasW; ++x)
            {
                const float32 px = std::fabs((static_cast<float32>(x) + 0.5f) - cx) - (hx - r);
                const float32 py = std::fabs((static_cast<float32>(y) + 0.5f) - cy) - (hy - r);
                const float32 qx = std::max(px, 0.0f);
                const float32 qy = std::max(py, 0.0f);
                const float32 inside = std::max(px, py);
                const float32 d = std::sqrt(qx * qx + qy * qy) + std::min(inside, 0.0f) - r;
                cov[static_cast<size_t>(y) * canvasW + x] = Math::Clamp01(0.5f - d);
            }
        }
    }
    else if (layer.Kind == LayerKind::Ellipse)
    {
        const float32 cx = layer.X + layer.Width * 0.5f;
        const float32 cy = layer.Y + layer.Height * 0.5f;
        const float32 rx = std::max(0.5f, layer.Width * 0.5f);
        const float32 ry = std::max(0.5f, layer.Height * 0.5f);
        for (int32 y = 0; y < canvasH; ++y)
        {
            for (int32 x = 0; x < canvasW; ++x)
            {
                const float32 nx = ((static_cast<float32>(x) + 0.5f) - cx) / rx;
                const float32 ny = ((static_cast<float32>(y) + 0.5f) - cy) / ry;
                const float32 d = (std::sqrt(nx * nx + ny * ny) - 1.0f) * std::min(rx, ry);
                cov[static_cast<size_t>(y) * canvasW + x] = Math::Clamp01(0.5f - d);
            }
        }
    }
    else if (layer.Kind == LayerKind::Image && layer.ImageWidth > 0 && layer.ImageHeight > 0)
    {
        const int32 ox = static_cast<int32>(std::round(layer.X));
        const int32 oy = static_cast<int32>(std::round(layer.Y));
        for (int32 iy = 0; iy < layer.ImageHeight; ++iy)
        {
            const int32 cy = oy + iy;
            if (cy < 0 || cy >= canvasH)
                continue;
            for (int32 ix = 0; ix < layer.ImageWidth; ++ix)
            {
                const int32 cx = ox + ix;
                if (cx < 0 || cx >= canvasW)
                    continue;
                const size_t sIdx = (static_cast<size_t>(iy) * layer.ImageWidth + ix) * 4u;
                cov[static_cast<size_t>(cy) * canvasW + cx] = static_cast<float32>(layer.ImageRgba[sIdx + 3]) / 255.0f;
            }
        }
    }
    return cov;
}

ColorLinear SampleGradient(const std::vector<GradientStop>& stops, float32 t)
{
    if (stops.empty())
        return ColorLinear{1.0f, 1.0f, 1.0f, 1.0f};
    const float32 ct = Math::Clamp01(t);
    if (ct <= stops.front().Position)
        return stops.front().Color;
    for (size_t i = 1; i < stops.size(); ++i)
    {
        if (ct <= stops[i].Position)
        {
            const float32 span = std::max(1e-5f, stops[i].Position - stops[i - 1].Position);
            const float32 u = (ct - stops[i - 1].Position) / span;
            const auto& a = stops[i - 1].Color;
            const auto& b = stops[i].Color;
            return ColorLinear{
                a.r + (b.r - a.r) * u,
                a.g + (b.g - a.g) * u,
                a.b + (b.b - a.b) * u,
                a.a + (b.a - a.a) * u,
            };
        }
    }
    return stops.back().Color;
}

float32 EvaluateBevelHeight(float32 insideDist, float32 bevelSize, BevelProfile profile)
{
    const float32 t = Math::Clamp01(insideDist / std::max(1e-4f, bevelSize));
    switch (profile)
    {
        case BevelProfile::Smooth:
            return Math::SmoothStep(0.0f, 1.0f, t);
        case BevelProfile::Chisel:
            return t;
        case BevelProfile::Dome:
            return std::sin(t * (kPi * 0.5f));
        case BevelProfile::Flat:
            return 1.0f;
    }
    return t;
}

void CompositePixel(std::vector<float32>& canvas, size_t idx, const ColorLinear& src, BlendMode mode, float32 opacity)
{
    const float32 sa = Math::Clamp01(src.a * opacity);
    if (sa <= 0.0f)
        return;

    const ColorLinear dst{canvas[idx * 4 + 0], canvas[idx * 4 + 1], canvas[idx * 4 + 2], canvas[idx * 4 + 3]};
    const ColorLinear blended = ApplyBlendMode(dst, src, mode);
    const float32 outA = sa + dst.a * (1.0f - sa);
    if (outA <= 1e-6f)
        return;

    canvas[idx * 4 + 0] = (blended.r * sa + dst.r * dst.a * (1.0f - sa)) / outA;
    canvas[idx * 4 + 1] = (blended.g * sa + dst.g * dst.a * (1.0f - sa)) / outA;
    canvas[idx * 4 + 2] = (blended.b * sa + dst.b * dst.a * (1.0f - sa)) / outA;
    canvas[idx * 4 + 3] = outA;
}

std::string HexDigest(const std::array<uint8_t, 32>& digest)
{
    constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(digest.size() * 2u);
    for (uint8_t b : digest)
    {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

} // namespace

std::vector<float32> ComputeJumpFloodSdf(const std::vector<float32>& coverage,
                                         int32 width,
                                         int32 height,
                                         float32 maxReachPixels)
{
    const size_t total = static_cast<size_t>(width) * height;
    std::vector<uint8> insideMask(total, 0);
    std::vector<uint8> outsideMask(total, 0);
    for (size_t i = 0; i < total; ++i)
    {
        if (coverage[i] >= 0.5f)
            insideMask[i] = 1;
        else
            outsideMask[i] = 1;
    }

    const std::vector<float32> distToInside = JfaPass(insideMask, width, height, maxReachPixels);
    const std::vector<float32> distToOutside = JfaPass(outsideMask, width, height, maxReachPixels);

    std::vector<float32> sdf(total, 0.0f);
    for (size_t i = 0; i < total; ++i)
        sdf[i] = insideMask[i] ? (-distToOutside[i]) : distToInside[i];
    return sdf;
}

ColorLinear ApplyBlendMode(const ColorLinear& dst, const ColorLinear& src, BlendMode mode)
{
    auto ch = [&](float32 b, float32 s) -> float32 {
        switch (mode)
        {
            case BlendMode::Normal: return s;
            case BlendMode::Multiply: return b * s;
            case BlendMode::Screen: return b + s - b * s;
            case BlendMode::Overlay: return (b < 0.5f) ? (2.0f * b * s) : (1.0f - 2.0f * (1.0f - b) * (1.0f - s));
            case BlendMode::Darken: return std::min(b, s);
            case BlendMode::Lighten: return std::max(b, s);
            case BlendMode::ColorDodge: return (s >= 1.0f) ? 1.0f : std::min(1.0f, b / std::max(1e-5f, 1.0f - s));
            case BlendMode::ColorBurn: return (s <= 0.0f) ? 0.0f : std::max(0.0f, 1.0f - (1.0f - b) / std::max(1e-5f, s));
            case BlendMode::HardLight: return (s < 0.5f) ? (2.0f * b * s) : (1.0f - 2.0f * (1.0f - b) * (1.0f - s));
            case BlendMode::SoftLight: return BlendChannelSoftLight(b, s);
            case BlendMode::Difference: return std::fabs(b - s);
            case BlendMode::Exclusion: return b + s - 2.0f * b * s;
            case BlendMode::Add: return b + s;
            case BlendMode::Subtract: return std::max(0.0f, b - s);
            default: return s;
        }
    };

    if (mode == BlendMode::Luminosity)
        return SetLuminance(dst, Luminance(src));
    if (mode == BlendMode::Color || mode == BlendMode::Hue || mode == BlendMode::Saturation)
        return SetLuminance(src, Luminance(dst));

    return ColorLinear{ch(dst.r, src.r), ch(dst.g, src.g), ch(dst.b, src.b), src.a};
}

BakedTitleImage BakeDocument(const TitleDocument& doc)
{
    BakedTitleImage out{};
    out.Width = std::max(1, doc.CanvasWidth);
    out.Height = std::max(1, doc.CanvasHeight);
    const size_t total = static_cast<size_t>(out.Width) * out.Height;
    out.LinearRgba.assign(total * 4u, 0.0f);
    out.ContentHash = doc.ComputeContentHash();

    for (const auto& layer : doc.Layers)
    {
        if (!layer.Visible || layer.Kind == LayerKind::Group)
            continue;

        const std::vector<float32> coverage = RasterizeLayerCoverage(layer, out.Width, out.Height);
        const auto& fx = layer.Effects;
        const float32 maxReach = std::max({4.0f,
                                           fx.OutlineEnabled ? fx.OutlineWidth + 2.0f : 0.0f,
                                           fx.OuterGlowEnabled ? fx.OuterGlowRadius + 2.0f : 0.0f,
                                           fx.InnerGlowEnabled ? fx.InnerGlowRadius + 2.0f : 0.0f,
                                           fx.DropShadowEnabled ? fx.DropShadowBlur + 2.0f : 0.0f,
                                           fx.BevelEnabled ? fx.BevelSize + 2.0f : 0.0f});
        const std::vector<float32> sdf = ComputeJumpFloodSdf(coverage, out.Width, out.Height, maxReach);

        // Drop shadow pass (sampled offset).
        if (fx.DropShadowEnabled)
        {
            const int32 ox = static_cast<int32>(std::round(fx.DropShadowOffsetX));
            const int32 oy = static_cast<int32>(std::round(fx.DropShadowOffsetY));
            for (int32 y = 0; y < out.Height; ++y)
            {
                const int32 sy = y - oy;
                if (sy < 0 || sy >= out.Height)
                    continue;
                for (int32 x = 0; x < out.Width; ++x)
                {
                    const int32 sx = x - ox;
                    if (sx < 0 || sx >= out.Width)
                        continue;
                    const float32 d = sdf[static_cast<size_t>(sy) * out.Width + sx];
                    const float32 alpha = (d <= 0.0f) ? 1.0f : std::exp(-(d * d) / std::max(1.0f, fx.DropShadowBlur * fx.DropShadowBlur * 0.5f));
                    ColorLinear sc = fx.DropShadowColor;
                    sc.a *= alpha;
                    CompositePixel(out.LinearRgba, static_cast<size_t>(y) * out.Width + x, sc, BlendMode::Normal, layer.Opacity);
                }
            }
        }

        // Outer glow pass.
        if (fx.OuterGlowEnabled)
        {
            for (size_t i = 0; i < total; ++i)
            {
                const float32 d = sdf[i];
                if (d > 0.0f && d < fx.OuterGlowRadius)
                {
                    const float32 t = 1.0f - (d / std::max(1e-4f, fx.OuterGlowRadius));
                    ColorLinear gc = fx.OuterGlowColor;
                    gc.a *= t * t * fx.OuterGlowIntensity;
                    CompositePixel(out.LinearRgba, i, gc, BlendMode::Screen, layer.Opacity);
                }
            }
        }

        // Outline pass.
        if (fx.OutlineEnabled && fx.OutlineWidth > 0.0f)
        {
            for (size_t i = 0; i < total; ++i)
            {
                const float32 d = sdf[i];
                if (d <= fx.OutlineWidth && d > -0.5f)
                {
                    const float32 aa = Math::Clamp01(fx.OutlineWidth + 0.5f - d);
                    ColorLinear oc = fx.OutlineColor;
                    oc.a *= aa;
                    CompositePixel(out.LinearRgba, i, oc, BlendMode::Normal, layer.Opacity);
                }
            }
        }

        const float32 lightRad = fx.LightAngleDeg * (kPi / 180.0f);
        const float32 lx = std::cos(lightRad);
        const float32 ly = std::sin(lightRad);
        const float32 gradRad = fx.GradientAngleDeg * (kPi / 180.0f);
        const float32 gx = std::cos(gradRad);
        const float32 gy = std::sin(gradRad);

        // Fill + bevel + gradient overlay + inner glow.
        for (int32 y = 0; y < out.Height; ++y)
        {
            for (int32 x = 0; x < out.Width; ++x)
            {
                const size_t i = static_cast<size_t>(y) * out.Width + x;
                const float32 a = coverage[i];
                if (a <= 0.0f)
                    continue;

                ColorLinear col = layer.FillColor;
                if (fx.GradientOverlayEnabled && !fx.GradientStops.empty())
                {
                    const float32 u = (static_cast<float32>(x) - layer.X) / std::max(1.0f, layer.Width) - 0.5f;
                    const float32 v = (static_cast<float32>(y) - layer.Y) / std::max(1.0f, layer.Height) - 0.5f;
                    const float32 gt = 0.5f + u * gx + v * gy;
                    col = SampleGradient(fx.GradientStops, gt);
                }

                if (fx.BevelEnabled && x > 0 && y > 0 && x + 1 < out.Width && y + 1 < out.Height)
                {
                    const float32 hl = EvaluateBevelHeight(-sdf[i - 1], fx.BevelSize, fx.Profile);
                    const float32 hr = EvaluateBevelHeight(-sdf[i + 1], fx.BevelSize, fx.Profile);
                    const float32 ht = EvaluateBevelHeight(-sdf[i - out.Width], fx.BevelSize, fx.Profile);
                    const float32 hb = EvaluateBevelHeight(-sdf[i + out.Width], fx.BevelSize, fx.Profile);
                    const float32 sx = (hr - hl) * fx.BevelStrength;
                    const float32 sy = (hb - ht) * fx.BevelStrength;
                    const float32 invLen = 1.0f / std::sqrt(sx * sx + sy * sy + 1.0f);
                    const float32 ndl = std::clamp((-sx * lx - sy * ly + 0.6f) * invLen, 0.25f, 1.4f);
                    col.r *= ndl;
                    col.g *= ndl;
                    col.b *= ndl;
                }

                if (fx.InnerGlowEnabled && sdf[i] < 0.0f && -sdf[i] < fx.InnerGlowRadius)
                {
                    const float32 t = 1.0f - (-sdf[i] / std::max(1e-4f, fx.InnerGlowRadius));
                    const float32 amt = t * fx.InnerGlowIntensity;
                    col.r = col.r + (fx.InnerGlowColor.r - col.r) * amt;
                    col.g = col.g + (fx.InnerGlowColor.g - col.g) * amt;
                    col.b = col.b + (fx.InnerGlowColor.b - col.b) * amt;
                }

                col.a *= a;
                CompositePixel(out.LinearRgba, i, col, layer.Blend, layer.Opacity);
            }
        }
    }

    out.SrgbRgba8.resize(total * 4u);
    for (size_t i = 0; i < total; ++i)
    {
        out.SrgbRgba8[i * 4 + 0] = static_cast<uint8>(std::lround(LinearToSrgbByte(out.LinearRgba[i * 4 + 0])));
        out.SrgbRgba8[i * 4 + 1] = static_cast<uint8>(std::lround(LinearToSrgbByte(out.LinearRgba[i * 4 + 1])));
        out.SrgbRgba8[i * 4 + 2] = static_cast<uint8>(std::lround(LinearToSrgbByte(out.LinearRgba[i * 4 + 2])));
        out.SrgbRgba8[i * 4 + 3] = static_cast<uint8>(std::lround(Math::Clamp01(out.LinearRgba[i * 4 + 3]) * 255.0f));
    }
    return out;
}

std::string TitleDocument::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["name"] = Name;
    doc["canvasWidth"] = CanvasWidth;
    doc["canvasHeight"] = CanvasHeight;

    nlohmann::json layersJson = nlohmann::json::array();
    for (const auto& l : Layers)
    {
        nlohmann::json jl;
        jl["name"] = l.Name;
        jl["kind"] = static_cast<uint8>(l.Kind);
        jl["visible"] = l.Visible;
        jl["opacity"] = l.Opacity;
        jl["blend"] = static_cast<uint8>(l.Blend);
        jl["x"] = l.X;
        jl["y"] = l.Y;
        jl["width"] = l.Width;
        jl["height"] = l.Height;
        jl["cornerRadius"] = l.CornerRadius;
        jl["fillColor"] = {l.FillColor.r, l.FillColor.g, l.FillColor.b, l.FillColor.a};
        jl["outlineEnabled"] = l.Effects.OutlineEnabled;
        jl["outlineWidth"] = l.Effects.OutlineWidth;
        jl["outerGlowEnabled"] = l.Effects.OuterGlowEnabled;
        jl["outerGlowRadius"] = l.Effects.OuterGlowRadius;
        jl["bevelEnabled"] = l.Effects.BevelEnabled;
        jl["bevelSize"] = l.Effects.BevelSize;
        layersJson.push_back(std::move(jl));
    }
    doc["layers"] = std::move(layersJson);
    return doc.dump(2);
}

bool TitleDocument::FromJsonString(std::string_view jsonText, TitleDocument& outDoc, std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    if (!doc.is_object())
    {
        if (outError)
            *outError = "Title Art document must be a JSON object.";
        return false;
    }

    TitleDocument parsed{};
    parsed.Name = doc.value("name", std::string{});
    parsed.CanvasWidth = doc.value("canvasWidth", 256);
    parsed.CanvasHeight = doc.value("canvasHeight", 128);
    if (doc.contains("layers") && doc["layers"].is_array())
    {
        for (const auto& jl : doc["layers"])
        {
            if (!jl.is_object())
                continue;
            TitleLayer l{};
            l.Name = jl.value("name", std::string{});
            l.Kind = static_cast<LayerKind>(jl.value("kind", uint8{0}));
            l.Visible = jl.value("visible", true);
            l.Opacity = jl.value("opacity", 1.0f);
            l.Blend = static_cast<BlendMode>(jl.value("blend", uint8{0}));
            l.X = jl.value("x", 0.0f);
            l.Y = jl.value("y", 0.0f);
            l.Width = jl.value("width", 128.0f);
            l.Height = jl.value("height", 48.0f);
            l.CornerRadius = jl.value("cornerRadius", 8.0f);
            if (jl.contains("fillColor") && jl["fillColor"].is_array() && jl["fillColor"].size() >= 4)
            {
                l.FillColor = ColorLinear{
                    jl["fillColor"][0].get<float32>(),
                    jl["fillColor"][1].get<float32>(),
                    jl["fillColor"][2].get<float32>(),
                    jl["fillColor"][3].get<float32>(),
                };
            }
            l.Effects.OutlineEnabled = jl.value("outlineEnabled", false);
            l.Effects.OutlineWidth = jl.value("outlineWidth", 2.0f);
            l.Effects.OuterGlowEnabled = jl.value("outerGlowEnabled", false);
            l.Effects.OuterGlowRadius = jl.value("outerGlowRadius", 6.0f);
            l.Effects.BevelEnabled = jl.value("bevelEnabled", false);
            l.Effects.BevelSize = jl.value("bevelSize", 4.0f);
            parsed.Layers.push_back(std::move(l));
        }
    }
    outDoc = std::move(parsed);
    return true;
}

std::string TitleDocument::ComputeContentHash() const
{
    return HexDigest(Hashing::Sha256(ToJsonString()));
}

std::string BakeSidecar::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["documentHash"] = DocumentHash;
    doc["width"] = Width;
    doc["height"] = Height;
    doc["outputFile"] = OutputFile;
    return doc.dump(2);
}

bool BakeSidecar::FromJsonString(std::string_view jsonText, BakeSidecar& outSidecar, std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    BakeSidecar s{};
    s.DocumentHash = doc.value("documentHash", std::string{});
    s.Width = doc.value("width", 0);
    s.Height = doc.value("height", 0);
    s.OutputFile = doc.value("outputFile", std::string{});
    outSidecar = std::move(s);
    return true;
}

bool BakeSidecar::IsStaleFor(const TitleDocument& doc) const
{
    return DocumentHash != doc.ComputeContentHash() || Width != doc.CanvasWidth || Height != doc.CanvasHeight;
}

} // namespace GameEngine::TitleArt
