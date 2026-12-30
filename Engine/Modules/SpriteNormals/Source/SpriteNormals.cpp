// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Adapted from Hugo Duprez's spritefusion-sprite-normals (MIT) and Arakuma-Studio/JasperEngine.

#include "SpriteNormals/SpriteNormals.h"
#include "SpriteNormalsField.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <queue>

namespace GameEngine::SpriteNormals
{
namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

uint8 EncodeNormalChannel(float32 v)
{
    const float32 clamped = std::clamp(v * 0.5f + 0.5f, 0.0f, 1.0f);
    return static_cast<uint8>(std::lround(clamped * 255.0f));
}

float32 DecodeNormalChannel(uint8 b)
{
    return (static_cast<float32>(b) / 255.0f) * 2.0f - 1.0f;
}

float32 EvaluateProfile(float32 dNorm, Profile profile)
{
    const float32 t = std::clamp(dNorm, 0.0f, 1.0f);
    switch (profile)
    {
        case Profile::Rounded:
            return std::sqrt(std::max(0.0f, 2.0f * t - t * t));
        case Profile::Dome:
            return std::sin(t * (kPi * 0.5f));
        case Profile::Bevel:
            return t;
        case Profile::Inflate:
        case Profile::Auto:
            return std::sqrt(std::max(0.0f, 2.0f * t - t * t));
    }
    return t;
}

Mathematics::Vector3 QuantizeNormal(const Mathematics::Vector3& n, const QuantizeSettings& q)
{
    if (!q.IsEnabled())
        return n;

    const float32 lenXY = std::sqrt(n.x * n.x + n.y * n.y);
    const float32 tiltRad = std::atan2(lenXY, std::max(0.0f, n.z));
    const float32 flatRad = q.FlatDeg * (kPi / 180.0f);
    if (tiltRad < flatRad)
        return Mathematics::Vector3(0.0f, 0.0f, 1.0f);

    const float32 rotRad = q.RotationDeg * (kPi / 180.0f);
    float32 azimuth = std::atan2(n.y, n.x) - rotRad;
    const float32 stepAz = (2.0f * kPi) / static_cast<float32>(std::max(1, q.Directions));
    azimuth = std::round(azimuth / stepAz) * stepAz + rotRad;

    const int32 tilts = std::max(1, q.Tilts);
    const float32 maxTilt = kPi * 0.5f;
    const float32 tiltNorm = std::clamp((tiltRad - flatRad) / std::max(1e-4f, maxTilt - flatRad), 0.0f, 1.0f);
    const float32 snappedNorm = std::round(tiltNorm * static_cast<float32>(tilts)) / static_cast<float32>(tilts);
    const float32 snappedTilt = flatRad + snappedNorm * (maxTilt - flatRad);

    const float32 sinT = std::sin(snappedTilt);
    return Mathematics::Vector3(std::cos(azimuth) * sinT, std::sin(azimuth) * sinT, std::cos(snappedTilt)).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
}

int32 CountIslandsAndMeasure(const std::vector<uint8>& inside,
                             int32 width,
                             int32 height,
                             int32& outMaxShortSide,
                             bool& outLooksBoxy)
{
    const size_t total = static_cast<size_t>(width) * height;
    std::vector<uint8> visited(total, 0);
    int32 count = 0;
    outMaxShortSide = 0;
    outLooksBoxy = false;

    std::queue<int32> bfs;
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const int32 start = y * width + x;
            if (!inside[static_cast<size_t>(start)] || visited[static_cast<size_t>(start)])
                continue;
            ++count;
            visited[static_cast<size_t>(start)] = 1;
            bfs.push(start);

            int32 minX = x, maxX = x, minY = y, maxY = y;
            int32 area = 0;
            while (!bfs.empty())
            {
                const int32 idx = bfs.front();
                bfs.pop();
                ++area;
                const int32 cx = idx % width;
                const int32 cy = idx / width;
                minX = std::min(minX, cx);
                maxX = std::max(maxX, cx);
                minY = std::min(minY, cy);
                maxY = std::max(maxY, cy);

                for (int32 dy = -1; dy <= 1; ++dy)
                {
                    for (int32 dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        const int32 nx = cx + dx;
                        const int32 ny = cy + dy;
                        if (nx < 0 || ny < 0 || nx >= width || ny >= height)
                            continue;
                        const int32 nIdx = ny * width + nx;
                        if (inside[static_cast<size_t>(nIdx)] && !visited[static_cast<size_t>(nIdx)])
                        {
                            visited[static_cast<size_t>(nIdx)] = 1;
                            bfs.push(nIdx);
                        }
                    }
                }
            }

            const int32 bw = maxX - minX + 1;
            const int32 bh = maxY - minY + 1;
            const int32 shortSide = std::min(bw, bh);
            outMaxShortSide = std::max(outMaxShortSide, shortSide);
            const float32 bboxArea = static_cast<float32>(bw * bh);
            if (shortSide >= 16 && bboxArea > 0.0f && static_cast<float32>(area) / bboxArea > 0.94f)
                outLooksBoxy = true;
        }
    }
    return count;
}

void SuppressOuterSoftBand(const RgbaImage& color, std::vector<uint8>& inside)
{
    const int32 w = color.Width;
    const int32 h = color.Height;
    std::vector<uint8> outside(static_cast<size_t>(w) * h, 0);
    std::queue<int32> bfs;

    auto tryPush = [&](int32 x, int32 y) {
        if (x < 0 || y < 0 || x >= w || y >= h)
            return;
        const size_t idx = static_cast<size_t>(y) * w + x;
        if (outside[idx])
            return;
        const uint8 a = color.Pixels[idx * 4 + 3];
        if (a < 128)
        {
            outside[idx] = 1;
            bfs.push(y * w + x);
        }
    };

    for (int32 x = 0; x < w; ++x)
    {
        tryPush(x, 0);
        tryPush(x, h - 1);
    }
    for (int32 y = 0; y < h; ++y)
    {
        tryPush(0, y);
        tryPush(w - 1, y);
    }

    while (!bfs.empty())
    {
        const int32 idx = bfs.front();
        bfs.pop();
        const int32 cx = idx % w;
        const int32 cy = idx / w;
        tryPush(cx - 1, cy);
        tryPush(cx + 1, cy);
        tryPush(cx, cy - 1);
        tryPush(cx, cy + 1);
    }

    for (size_t i = 0; i < inside.size(); ++i)
    {
        if (outside[i])
            inside[i] = 0;
    }
}

} // namespace

RgbaImage RgbaImage::Create(int32 width, int32 height, uint8 fillR, uint8 fillG, uint8 fillB, uint8 fillA)
{
    RgbaImage img{};
    if (width <= 0 || height <= 0)
        return img;
    img.Width = width;
    img.Height = height;
    img.Pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    for (size_t i = 0; i < img.PixelCount(); ++i)
    {
        img.Pixels[i * 4 + 0] = fillR;
        img.Pixels[i * 4 + 1] = fillG;
        img.Pixels[i * 4 + 2] = fillB;
        img.Pixels[i * 4 + 3] = fillA;
    }
    return img;
}

Settings GetPresetSettings(Preset preset)
{
    Settings s{};
    s.SourcePreset = preset;
    switch (preset)
    {
        case Preset::Soft:
            s.Strength = 1.0f;
            s.Detail = 1.5f;
            s.Smoothing = 2.0f;
            break;
        case Preset::Default:
            s.Strength = 1.5f;
            s.Detail = 3.0f;
            s.Smoothing = 1.0f;
            break;
        case Preset::Crisp:
            s.Strength = 2.2f;
            s.Detail = 4.5f;
            s.Smoothing = 0.5f;
            s.ShapeProfile = Profile::Bevel;
            break;
        case Preset::Detailed:
            s.Strength = 2.0f;
            s.Detail = 6.0f;
            s.Smoothing = 0.5f;
            break;
        case Preset::Chunky:
            s.Strength = 2.8f;
            s.Detail = 2.0f;
            s.Smoothing = 1.5f;
            s.ShapeProfile = Profile::Dome;
            break;
        case Preset::Toon:
            s.Strength = 1.8f;
            s.Detail = 1.5f;
            s.Quantize.Directions = 8;
            s.Quantize.Tilts = 2;
            s.Quantize.FlatDeg = 18.0f;
            break;
        case Preset::Painted:
            s.Strength = 1.6f;
            s.Detail = 4.0f;
            s.Smoothing = 1.2f;
            s.ShapeProfile = Profile::Inflate;
            break;
        case Preset::Props:
            s.Strength = 2.0f;
            s.Detail = 3.0f;
            s.ShapeProfile = Profile::Rounded;
            break;
        case Preset::Tile:
            s.Strength = 1.5f;
            s.Detail = 3.5f;
            s.EdgeMode = Edges::Wrap;
            break;
        case Preset::Stones:
            s.Strength = 2.4f;
            s.Detail = 4.0f;
            s.EdgeMode = Edges::Wrap;
            s.Gaps.Share = 0.2f;
            s.ShapeProfile = Profile::Rounded;
            break;
    }
    return s;
}

GenerationResult Generate(const RgbaImage& color, const Settings& settings)
{
    GenerationResult result{};
    if (color.Empty() || color.Pixels.size() < color.PixelCount() * 4u)
        return result;

    const int32 w = color.Width;
    const int32 h = color.Height;
    const size_t total = color.PixelCount();
    const Detail::Border border = Detail::ToBorder(settings.EdgeMode);

    result.NormalMap = RgbaImage::Create(w, h, 128, 128, 255, 0);

    std::vector<uint8> inside(total, 0);
    const uint8 alphaThresh = static_cast<uint8>(std::clamp(settings.AlphaCutoff, 0.0f, 1.0f) * 255.0f);
    for (size_t i = 0; i < total; ++i)
    {
        const uint8 a = color.Pixels[i * 4 + 3];
        result.NormalMap.Pixels[i * 4 + 3] = a;
        if (a > alphaThresh)
            inside[i] = 1;
    }

    int32 maxShortSide = 0;
    bool looksBoxy = false;
    result.IslandCount = CountIslandsAndMeasure(inside, w, h, maxShortSide, looksBoxy);
    if (result.IslandCount == 0)
        return result;

    if (settings.SoftEdgeAuto && maxShortSide > kHiresSideThreshold)
        SuppressOuterSoftBand(color, inside);

    const float32 kScale = settings.ResolutionScaleAuto
                               ? std::max(1.0f, static_cast<float32>(std::min(w, h)) / static_cast<float32>(kHiresSideThreshold))
                               : 1.0f;

    std::vector<uint8> shapeMask = inside;
    if (settings.Gaps.IsEnabled())
    {
        std::vector<uint8> isGap;
        if (Detail::DetectDarkGaps(color, inside, settings.Gaps.Share, kScale, border, isGap))
        {
            for (size_t i = 0; i < total; ++i)
            {
                if (isGap[i])
                    shapeMask[i] = 0;
            }
        }
        else
        {
            result.Warnings.push_back(AssessmentWarning{
                WarningCode::GapsUnmatched,
                "Dark gaps setting produced no contrast step above threshold."});
        }
    }

    const std::vector<float32> distField = Detail::ComputeExactEdt(shapeMask, w, h, border);
    float32 maxDist = 0.0f;
    for (float32 d : distField)
        maxDist = std::max(maxDist, d);

    result.EffectiveRadius = (settings.Radius > 0.0f) ? settings.Radius : std::max(1.0f, 0.3f * maxDist);

    const bool useInflate = (settings.ShapeProfile == Profile::Inflate) ||
                            (settings.ShapeProfile == Profile::Auto && maxShortSide > kHiresSideThreshold);
    result.UsedInflate = useInflate;

    std::vector<float32> volumeHeight(total, 0.0f);
    if (useInflate)
    {
        Detail::SolveInflatePoisson(shapeMask, w, h, border, volumeHeight);
        float32 maxH = 0.0f;
        for (float32 hv : volumeHeight)
            maxH = std::max(maxH, hv);
        if (maxH > 1e-5f)
        {
            const float32 scale = result.EffectiveRadius / maxH;
            for (float32& hv : volumeHeight)
                hv *= scale;
        }
    }
    else
    {
        for (size_t i = 0; i < total; ++i)
        {
            if (shapeMask[i])
            {
                const float32 dNorm = std::min(1.0f, distField[i] / result.EffectiveRadius);
                volumeHeight[i] = EvaluateProfile(dNorm, settings.ShapeProfile) * result.EffectiveRadius;
            }
        }
    }

    if (looksBoxy && !useInflate && (settings.ShapeProfile == Profile::Rounded || settings.ShapeProfile == Profile::Auto))
    {
        result.Warnings.push_back(AssessmentWarning{
            WarningCode::Boxy,
            "Large rectangular island may appear pillowed with rounded profile; consider Bevel or Inflate."});
    }

    // Build detail height from Oklab lightness smoothed at two scales.
    std::vector<float32> lightness(total, 0.0f);
    std::vector<Detail::Oklab> lab(total);
    for (size_t i = 0; i < total; ++i)
    {
        const uint8* px = &color.Pixels[i * 4];
        lab[i] = Detail::SrgbByteToOklab(px[0], px[1], px[2]);
        lightness[i] = lab[i].L;
    }

    const float32 smoothFine = std::max(0.5f, settings.Smoothing * kScale);
    const std::vector<float32> fineBlur = Detail::GaussianBlur(lightness, w, h, smoothFine, border, &inside);
    const std::vector<float32> combinedBase = Detail::GaussianBlur(volumeHeight, w, h, std::max(0.5f, settings.Softness * kScale * 0.5f), border, &inside);

    std::vector<float32> height(total, 0.0f);
    std::vector<uint8> forcedFlat(total, 0);
    for (size_t i = 0; i < total; ++i)
    {
        if (!inside[i])
            continue;
        float32 detailMult = settings.Detail * kScale;
        float32 lift = 0.0f;
        for (const auto& rule : settings.Regions)
        {
            for (uint32 rgb : rule.ColorsRgb)
            {
                if (Detail::OklabDistance(lab[i], Detail::PackedRgbToOklab(rgb)) <= rule.Tolerance)
                {
                    detailMult *= rule.Detail;
                    lift += rule.Lift;
                    if (rule.Flat)
                        forcedFlat[i] = 1;
                    break;
                }
            }
        }
        height[i] = combinedBase[i] + fineBlur[i] * detailMult + lift;
    }

    std::vector<float32> gx;
    std::vector<float32> gy;
    Detail::ComputeSobel(height, w, h, border, gx, gy);

    for (size_t i = 0; i < total; ++i)
    {
        if (!inside[i])
            continue;
        Mathematics::Vector3 n(0.0f, 0.0f, 1.0f);
        if (!forcedFlat[i])
        {
            const float32 nx = -gx[i] * settings.Strength;
            // OpenGL green-up expects inverted image-Y slope; DirectX flips green down.
            const float32 ny = settings.DirectXConvention
                                   ? (-gy[i] * settings.Strength)
                                   : (gy[i] * settings.Strength);
            n = Mathematics::Vector3(nx, ny, 1.0f).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
            if (settings.Quantize.IsEnabled())
                n = QuantizeNormal(n, settings.Quantize);
        }
        result.NormalMap.Pixels[i * 4 + 0] = EncodeNormalChannel(n.x);
        result.NormalMap.Pixels[i * 4 + 1] = EncodeNormalChannel(n.y);
        result.NormalMap.Pixels[i * 4 + 2] = EncodeNormalChannel(n.z);
    }

    return result;
}

PaintDeltaLayer PaintDeltaLayer::Create(int32 width, int32 height)
{
    PaintDeltaLayer layer{};
    if (width <= 0 || height <= 0)
        return layer;
    layer.Width = width;
    layer.Height = height;
    const size_t total = static_cast<size_t>(width) * height;
    layer.DeltaXYZ.assign(total * 3u, 0.0f);
    layer.Mask.assign(total, 0);
    return layer;
}

void PaintDeltaLayer::RecordStroke(int32 x,
                                   int32 y,
                                   const Mathematics::Vector3& baseNormal,
                                   const Mathematics::Vector3& paintedNormal)
{
    if (x < 0 || y < 0 || x >= Width || y >= Height)
        return;
    const size_t idx = static_cast<size_t>(y) * Width + x;
    const Mathematics::Vector3 delta = paintedNormal - baseNormal;
    DeltaXYZ[idx * 3 + 0] = delta.x;
    DeltaXYZ[idx * 3 + 1] = delta.y;
    DeltaXYZ[idx * 3 + 2] = delta.z;
    Mask[idx] = 1;
}

void PaintDeltaLayer::ApplyTo(RgbaImage& normalMap, bool directX) const
{
    if (Empty() || normalMap.Width != Width || normalMap.Height != Height)
        return;
    const size_t total = static_cast<size_t>(Width) * Height;
    for (size_t i = 0; i < total; ++i)
    {
        if (!Mask[i] || normalMap.Pixels[i * 4 + 3] == 0)
            continue;
        const Mathematics::Vector3 base(
            DecodeNormalChannel(normalMap.Pixels[i * 4 + 0]),
            DecodeNormalChannel(normalMap.Pixels[i * 4 + 1]),
            DecodeNormalChannel(normalMap.Pixels[i * 4 + 2]));
        Mathematics::Vector3 adjusted(
            base.x + DeltaXYZ[i * 3 + 0],
            base.y + (directX ? -DeltaXYZ[i * 3 + 1] : DeltaXYZ[i * 3 + 1]),
            base.z + DeltaXYZ[i * 3 + 2]);
        adjusted = adjusted.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
        normalMap.Pixels[i * 4 + 0] = EncodeNormalChannel(adjusted.x);
        normalMap.Pixels[i * 4 + 1] = EncodeNormalChannel(adjusted.y);
        normalMap.Pixels[i * 4 + 2] = EncodeNormalChannel(adjusted.z);
    }
}

RgbaImage RenderLitPreview(const RgbaImage& color,
                           const RgbaImage& normalMap,
                           const Mathematics::Vector3& lightDir,
                           float32 ambient,
                           int32 lightSteps,
                           bool directX)
{
    if (color.Empty() || normalMap.Width != color.Width || normalMap.Height != color.Height)
        return {};
    RgbaImage out = RgbaImage::Create(color.Width, color.Height);
    const Mathematics::Vector3 lDir = lightDir.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

    for (size_t i = 0; i < color.PixelCount(); ++i)
    {
        const uint8 a = color.Pixels[i * 4 + 3];
        out.Pixels[i * 4 + 3] = a;
        if (a == 0)
            continue;
        const float32 nx = DecodeNormalChannel(normalMap.Pixels[i * 4 + 0]);
        float32 ny = DecodeNormalChannel(normalMap.Pixels[i * 4 + 1]);
        if (directX)
            ny = -ny;
        const float32 nz = DecodeNormalChannel(normalMap.Pixels[i * 4 + 2]);
        const Mathematics::Vector3 n = Mathematics::Vector3(nx, ny, nz).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
        float32 ndl = std::max(0.0f, Mathematics::Vector3::Dot(n, lDir));
        if (lightSteps > 1)
            ndl = std::round(ndl * static_cast<float32>(lightSteps)) / static_cast<float32>(lightSteps);
        const float32 shade = std::clamp(ambient + (1.0f - ambient) * ndl, 0.0f, 1.0f);
        out.Pixels[i * 4 + 0] = static_cast<uint8>(std::lround(color.Pixels[i * 4 + 0] * shade));
        out.Pixels[i * 4 + 1] = static_cast<uint8>(std::lround(color.Pixels[i * 4 + 1] * shade));
        out.Pixels[i * 4 + 2] = static_cast<uint8>(std::lround(color.Pixels[i * 4 + 2] * shade));
    }
    return out;
}

std::string Recipe::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["sourceHash"] = SourceHash;
    doc["sourceWidth"] = SourceWidth;
    doc["sourceHeight"] = SourceHeight;
    doc["settings"] = {
        {"preset", static_cast<uint8>(Config.SourcePreset)},
        {"profile", static_cast<uint8>(Config.ShapeProfile)},
        {"edges", static_cast<uint8>(Config.EdgeMode)},
        {"strength", Config.Strength},
        {"detail", Config.Detail},
        {"smoothing", Config.Smoothing},
        {"softness", Config.Softness},
        {"radius", Config.Radius},
        {"alphaCutoff", Config.AlphaCutoff},
        {"resolutionScaleAuto", Config.ResolutionScaleAuto},
        {"softEdgeAuto", Config.SoftEdgeAuto},
        {"directX", Config.DirectXConvention},
        {"quantize", {
            {"directions", Config.Quantize.Directions},
            {"tilts", Config.Quantize.Tilts},
            {"flatDeg", Config.Quantize.FlatDeg},
            {"rotationDeg", Config.Quantize.RotationDeg},
        }},
        {"gapsShare", Config.Gaps.Share},
    };
    return doc.dump(2);
}

bool Recipe::FromJsonString(std::string_view jsonText, Recipe& outRecipe, std::string* outError)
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
            *outError = "Sprite normal recipe root must be a JSON object.";
        return false;
    }

    Recipe r{};
    r.SourceHash = doc.value("sourceHash", std::string{});
    r.SourceWidth = doc.value("sourceWidth", 0);
    r.SourceHeight = doc.value("sourceHeight", 0);
    if (doc.contains("settings") && doc["settings"].is_object())
    {
        const auto& s = doc["settings"];
        r.Config.SourcePreset = static_cast<Preset>(s.value("preset", static_cast<uint8>(Preset::Default)));
        r.Config.ShapeProfile = static_cast<Profile>(s.value("profile", static_cast<uint8>(Profile::Auto)));
        r.Config.EdgeMode = static_cast<Edges>(s.value("edges", static_cast<uint8>(Edges::Transparent)));
        r.Config.Strength = s.value("strength", 1.5f);
        r.Config.Detail = s.value("detail", 3.0f);
        r.Config.Smoothing = s.value("smoothing", 1.0f);
        r.Config.Softness = s.value("softness", 1.0f);
        r.Config.Radius = s.value("radius", 0.0f);
        r.Config.AlphaCutoff = s.value("alphaCutoff", 0.5f);
        r.Config.ResolutionScaleAuto = s.value("resolutionScaleAuto", true);
        r.Config.SoftEdgeAuto = s.value("softEdgeAuto", true);
        r.Config.DirectXConvention = s.value("directX", false);
        r.Config.Gaps.Share = s.value("gapsShare", 0.0f);
        if (s.contains("quantize") && s["quantize"].is_object())
        {
            const auto& q = s["quantize"];
            r.Config.Quantize.Directions = q.value("directions", 0);
            r.Config.Quantize.Tilts = q.value("tilts", 1);
            r.Config.Quantize.FlatDeg = q.value("flatDeg", 15.0f);
            r.Config.Quantize.RotationDeg = q.value("rotationDeg", 0.0f);
        }
    }
    outRecipe = std::move(r);
    return true;
}

bool IsRecipeStale(const Recipe& recipe, std::string_view currentSourceHash, int32 width, int32 height)
{
    return recipe.SourceHash != currentSourceHash || recipe.SourceWidth != width || recipe.SourceHeight != height;
}

bool LooksLikeDirectXGreenConvention(const RgbaImage& normalMap, const RgbaImage& color)
{
    if (normalMap.Empty() || normalMap.Width != color.Width || normalMap.Height != color.Height)
        return false;
    const int32 w = normalMap.Width;
    const int32 h = normalMap.Height;
    float64 topSum = 0.0;
    float64 botSum = 0.0;
    int64 topCount = 0;
    int64 botCount = 0;

    for (int32 y = 0; y < h; ++y)
    {
        for (int32 x = 0; x < w; ++x)
        {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (color.Pixels[idx * 4 + 3] < 128)
                continue;
            const bool topEdge = (y == 0) || (color.Pixels[(idx - w) * 4 + 3] < 128);
            const bool botEdge = (y == h - 1) || (color.Pixels[(idx + w) * 4 + 3] < 128);
            const float32 ny = DecodeNormalChannel(normalMap.Pixels[idx * 4 + 1]);
            if (topEdge && !botEdge)
            {
                topSum += ny;
                ++topCount;
            }
            else if (botEdge && !topEdge)
            {
                botSum += ny;
                ++botCount;
            }
        }
    }
    if (topCount < 4 || botCount < 4)
        return false;
    return (topSum / topCount) < -0.15 && (botSum / botCount) > 0.15;
}

} // namespace GameEngine::SpriteNormals
