#include "SurfaceAging/SurfaceMaskEvaluator.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::SurfaceAging
{
namespace
{

using Mathematics::Vector3;

float32 Smoothstep(float32 edge0, float32 edge1, float32 x)
{
    if (std::fabs(edge1 - edge0) < 1.0e-6f)
        return x >= edge1 ? 1.0f : 0.0f;
    const float32 t = Math::Clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

Vector3 SafeNormalize(const Vector3& v, const Vector3& fallback)
{
    const float32 lenSq = v.LengthSquared();
    return std::isfinite(lenSq) && lenSq > 1.0e-12f ? v / std::sqrt(lenSq) : fallback;
}

// Bit-exact deterministic integer grid hashing shared with Engine/Modules/Rendering/Shaders/Surfaces/surface_aging.glsl.
uint32 HashU32(uint32 x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float32 HashGrid3(int32 ix, int32 iy, int32 iz, uint32 seed)
{
    const uint32 h = HashU32(static_cast<uint32>(ix) * 0x9E3779B1u ^
                             HashU32(static_cast<uint32>(iy) * 0x85EBCA77u ^
                                     HashU32(static_cast<uint32>(iz) * 0xC2B2AE3Du ^ seed)));
    return static_cast<float32>(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

Vector3 HashGrid3Vec(int32 ix, int32 iy, int32 iz, uint32 seed)
{
    const uint32 h0 = HashU32(static_cast<uint32>(ix) * 0x9E3779B1u ^
                              HashU32(static_cast<uint32>(iy) * 0x85EBCA77u ^
                                      HashU32(static_cast<uint32>(iz) * 0xC2B2AE3Du ^ seed)));
    const uint32 h1 = HashU32(h0 ^ 0xA3C59AC3u);
    const uint32 h2 = HashU32(h0 ^ 0x5B2E9D17u);
    constexpr float32 kInv = 1.0f / 16777216.0f;
    return Vector3(static_cast<float32>(h0 & 0x00FFFFFFu) * kInv,
                   static_cast<float32>(h1 & 0x00FFFFFFu) * kInv,
                   static_cast<float32>(h2 & 0x00FFFFFFu) * kInv);
}

// C2 quintic-interpolated 3D value noise (matches surface_aging.glsl GE_AgingValueNoise bit-for-bit).
float32 SampleValueNoise3D(const Vector3& p, uint32 seed)
{
    const float32 fx = std::floor(p.x);
    const float32 fy = std::floor(p.y);
    const float32 fz = std::floor(p.z);
    const int32 ix = static_cast<int32>(fx);
    const int32 iy = static_cast<int32>(fy);
    const int32 iz = static_cast<int32>(fz);

    const float32 tx = p.x - fx;
    const float32 ty = p.y - fy;
    const float32 tz = p.z - fz;
    const float32 ux = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
    const float32 uy = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
    const float32 uz = tz * tz * tz * (tz * (tz * 6.0f - 15.0f) + 10.0f);

    const float32 n000 = HashGrid3(ix, iy, iz, seed);
    const float32 n100 = HashGrid3(ix + 1, iy, iz, seed);
    const float32 n010 = HashGrid3(ix, iy + 1, iz, seed);
    const float32 n110 = HashGrid3(ix + 1, iy + 1, iz, seed);
    const float32 n001 = HashGrid3(ix, iy, iz + 1, seed);
    const float32 n101 = HashGrid3(ix + 1, iy, iz + 1, seed);
    const float32 n011 = HashGrid3(ix, iy + 1, iz + 1, seed);
    const float32 n111 = HashGrid3(ix + 1, iy + 1, iz + 1, seed);

    const float32 nx00 = n000 + (n100 - n000) * ux;
    const float32 nx10 = n010 + (n110 - n010) * ux;
    const float32 nx01 = n001 + (n101 - n001) * ux;
    const float32 nx11 = n011 + (n111 - n011) * ux;
    const float32 nxy0 = nx00 + (nx10 - nx00) * uy;
    const float32 nxy1 = nx01 + (nx11 - nx01) * uy;
    return nxy0 + (nxy1 - nxy0) * uz;
}

float32 SampleSharedFbm3(const Vector3& pos, uint32 seed)
{
    Vector3 p = pos;
    float32 v = 0.0f;
    float32 a = 0.5f;
    for (uint32 i = 0u; i < 3u; ++i)
    {
        v += a * SampleValueNoise3D(p, seed + i * 17u);
        p = p * 2.03f + Vector3(7.1f, 11.3f, 5.7f);
        a *= 0.5f;
    }
    return Math::Clamp01(v / 0.875f);
}

float32 SampleSharedFbm5(const Vector3& pos, uint32 seed)
{
    Vector3 p = pos;
    float32 v = 0.0f;
    float32 a = 0.5f;
    for (uint32 i = 0u; i < 5u; ++i)
    {
        v += a * SampleValueNoise3D(p, seed + i * 17u);
        p = p * 2.03f + Vector3(7.1f, 11.3f, 5.7f);
        a *= 0.5f;
    }
    return Math::Clamp01(v / 0.96875f);
}

struct Voronoi3DResult
{
    float32 F1 = 1.0f;
    float32 BorderDist = 1.0f; // Continuous F2 - F1 (zero cell-ID jump discontinuities).
};

Voronoi3DResult SampleSharedVoronoi3D(const Vector3& p, uint32 seed)
{
    const float32 bxF = std::floor(p.x);
    const float32 byF = std::floor(p.y);
    const float32 bzF = std::floor(p.z);
    const int32 bx = static_cast<int32>(bxF);
    const int32 by = static_cast<int32>(byF);
    const int32 bz = static_cast<int32>(bzF);
    const Vector3 f(p.x - bxF, p.y - byF, p.z - bzF);

    float32 f1 = 8.0f;
    float32 f2 = 8.0f;

    for (int32 dz = -1; dz <= 1; ++dz)
    {
        for (int32 dy = -1; dy <= 1; ++dy)
        {
            for (int32 dx = -1; dx <= 1; ++dx)
            {
                const Vector3 o = HashGrid3Vec(bx + dx, by + dy, bz + dz, seed);
                const Vector3 diff(static_cast<float32>(dx) + o.x - f.x,
                                   static_cast<float32>(dy) + o.y - f.y,
                                   static_cast<float32>(dz) + o.z - f.z);
                const float32 d = diff.Length();
                if (d < f1)
                {
                    f2 = f1;
                    f1 = d;
                }
                else if (d < f2)
                {
                    f2 = d;
                }
            }
        }
    }

    Voronoi3DResult out{};
    out.F1 = f1;
    out.BorderDist = f2 - f1;
    return out;
}

float32 ApplyBrushDelta(float32 value, float32 delta)
{
    if (delta > 0.0f)
        return Math::Clamp01(value + (1.0f - value) * delta);
    if (delta < 0.0f)
        return Math::Clamp01(value * (1.0f + delta));
    return Math::Clamp01(value);
}

ColorLinear LerpColor(const ColorLinear& a, const ColorLinear& b, float32 t)
{
    const float32 k = Math::Clamp01(t);
    return ColorLinear(a.r + (b.r - a.r) * k,
                       a.g + (b.g - a.g) * k,
                       a.b + (b.b - a.b) * k,
                       a.a + (b.a - a.a) * k);
}

} // namespace

float32 EvaluateCurvatureMask(float32 signedCurvature, const Components::SurfaceCurvatureSettings& settings)
{
    const float32 c = std::clamp(signedCurvature, -1.0f, 1.0f);
    const float32 falloff = std::max(settings.Falloff, 0.005f);
    const float32 threshold = Math::Clamp01(settings.Threshold);

    switch (settings.Mode)
    {
    case Components::SurfaceCurvatureMode::Convex:
        return Smoothstep(threshold, threshold + falloff, std::max(0.0f, c));
    case Components::SurfaceCurvatureMode::Concave:
        return Smoothstep(threshold, threshold + falloff, std::max(0.0f, -c));
    case Components::SurfaceCurvatureMode::Absolute:
        return Smoothstep(threshold, threshold + falloff, std::fabs(c));
    case Components::SurfaceCurvatureMode::SignedBand:
    {
        const float32 lo = std::min(settings.BandMin, settings.BandMax);
        const float32 hi = std::max(settings.BandMin, settings.BandMax);
        const float32 inLo = Smoothstep(lo - falloff, lo, c);
        const float32 inHi = 1.0f - Smoothstep(hi, hi + falloff, c);
        return Math::Clamp01(inLo * inHi);
    }
    }
    return 0.0f;
}

OrientationMaskWeights EvaluateOrientationWeights(const Vector3& worldNormal,
                                                  const Vector3& localNormal,
                                                  const Vector3& worldPos,
                                                  const Components::SurfaceOrientationSettings& settings,
                                                  uint32 seed)
{
    const uint32 seedU = seed % 65536u;
    const Vector3 up = SafeNormalize(settings.UpDirection, Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 n = SafeNormalize(settings.UseWorldSpaceUp ? worldNormal : localNormal, up);

    float32 dotUp = std::clamp(Vector3::Dot(n, up), -1.0f, 1.0f);
    if (settings.NoiseBreakup > 1.0e-4f)
    {
        const float32 breakup = (SampleSharedFbm3(worldPos * 1.8f, seedU + 71u) - 0.5f) * 2.0f;
        dotUp = std::clamp(dotUp + breakup * settings.NoiseBreakup * 0.35f, -1.0f, 1.0f);
    }

    const float32 degToRad = std::numbers::pi_v<float32> / 180.0f;
    const float32 topCos = std::cos(std::clamp(settings.TopAngleDeg, 5.0f, 85.0f) * degToRad);
    const float32 sideBandSin = std::sin(std::clamp(settings.SideAngleDeg, 5.0f, 85.0f) * degToRad);
    const float32 softness = std::clamp(1.0f - settings.Contrast, 0.02f, 0.98f) * 0.45f;

    OrientationMaskWeights out{};
    out.Top = Math::Clamp01(Smoothstep(topCos - softness, topCos + softness, dotUp));
    out.Underside = Math::Clamp01(Smoothstep(topCos - softness, topCos + softness, -dotUp));
    out.Side = Math::Clamp01(1.0f - Smoothstep(sideBandSin - softness * 0.5f, sideBandSin + softness, std::fabs(dotUp)));
    out.Selected = SelectOrientationWeight(out, settings.Target, settings);
    if (settings.Target == Components::SurfaceOrientationTarget::CustomSlope)
    {
        const float32 lo = std::min(settings.CustomMinDot, settings.CustomMaxDot);
        const float32 hi = std::max(settings.CustomMinDot, settings.CustomMaxDot);
        out.Selected = Smoothstep(lo - softness, lo, dotUp) * (1.0f - Smoothstep(hi, hi + softness, dotUp));
    }
    return out;
}

float32 SelectOrientationWeight(const OrientationMaskWeights& weights,
                                Components::SurfaceOrientationTarget target,
                                const Components::SurfaceOrientationSettings& settings)
{
    switch (target)
    {
    case Components::SurfaceOrientationTarget::All:
        return Math::Clamp01(weights.Top * settings.TopStrength +
                             weights.Side * settings.SideStrength +
                             weights.Underside * settings.UndersideStrength);
    case Components::SurfaceOrientationTarget::Top:
        return Math::Clamp01(weights.Top * settings.TopStrength);
    case Components::SurfaceOrientationTarget::Side:
        return Math::Clamp01(weights.Side * settings.SideStrength);
    case Components::SurfaceOrientationTarget::Underside:
        return Math::Clamp01(weights.Underside * settings.UndersideStrength);
    case Components::SurfaceOrientationTarget::CustomSlope:
        return Math::Clamp01(weights.Selected);
    }
    return 1.0f;
}

float32 EvaluateHeightMask(float32 localHeight01, float32 worldY, const Vector3& worldPos,
                           const Components::SurfaceHeightMaskSettings& settings, uint32 seed)
{
    if (settings.Mode == Components::SurfaceHeightMaskMode::Off)
        return 1.0f;

    const uint32 seedU = seed % 65536u;
    float32 value = 0.0f;
    switch (settings.Mode)
    {
    case Components::SurfaceHeightMaskMode::ObjectLocal:
        value = Math::Clamp01(localHeight01);
        break;
    case Components::SurfaceHeightMaskMode::WorldSpace:
        value = worldY;
        break;
    case Components::SurfaceHeightMaskMode::GroundProximity:
        value = worldY - settings.GroundHeight;
        break;
    case Components::SurfaceHeightMaskMode::Off:
        return 1.0f;
    }

    const float32 falloff = std::max(settings.Falloff, 0.001f);
    if (settings.NoiseBreakup > 1.0e-4f)
    {
        const float32 n = (SampleSharedFbm3(worldPos * 1.5f, seedU + 109u) - 0.5f) * 2.0f;
        const float32 span = std::max(std::fabs(settings.MaxHeight - settings.MinHeight), falloff);
        value += n * settings.NoiseBreakup * span * 0.25f;
    }

    const float32 lo = std::min(settings.MinHeight, settings.MaxHeight);
    const float32 hi = std::max(settings.MinHeight, settings.MaxHeight);

    float32 mask = 1.0f;
    if (settings.Mode == Components::SurfaceHeightMaskMode::GroundProximity)
    {
        mask = 1.0f - Smoothstep(hi, hi + falloff, value);
        if (lo > 0.0f)
            mask *= Smoothstep(lo - falloff, lo, value);
    }
    else
    {
        mask = Smoothstep(lo - falloff, lo, value) * (1.0f - Smoothstep(hi, hi + falloff, value));
    }

    mask = Math::Clamp01(mask);
    return settings.Invert ? (1.0f - mask) : mask;
}

float32 EvaluateLocalBrushDelta(const Vector3& localPos,
                                const Components::SurfaceAgingBrushMask* brushMask,
                                Components::SurfaceAgingMaskLayer layer)
{
    if (!brushMask || brushMask->StrokeCount == 0u)
        return 0.0f;

    const uint32 count = std::min(brushMask->StrokeCount, Components::kMaxSurfaceAgingBrushStrokes);
    float32 delta = 0.0f;
    for (uint32 i = 0u; i < count; ++i)
    {
        const auto& s = brushMask->Strokes[i];
        if (s.TargetLayer != Components::SurfaceAgingMaskLayer::Global &&
            layer != Components::SurfaceAgingMaskLayer::Global &&
            s.TargetLayer != layer)
            continue;
        if (s.Radius <= 1.0e-5f)
            continue;
        const float32 dist = (localPos - s.LocalCenter).Length();
        if (dist >= s.Radius)
            continue;
        const float32 falloff = Smoothstep(s.Radius, 0.0f, dist);
        const float32 weight = Math::Clamp01(s.Strength) * falloff;
        switch (s.Mode)
        {
        case Components::SurfaceAgingBrushMode::Boost:
            delta = std::clamp(delta + weight, -1.0f, 1.0f);
            break;
        case Components::SurfaceAgingBrushMode::Erase:
            delta = std::clamp(delta - weight, -1.0f, 1.0f);
            break;
        case Components::SurfaceAgingBrushMode::Smooth:
            delta *= (1.0f - weight * 0.65f);
            break;
        }
    }
    return delta;
}

float32 EvaluateSharedPaintDecayField(const Components::SurfaceAging& config,
                                      const Vector3& worldPos,
                                      float32 signedCurvature,
                                      float32 topWeight,
                                      float32 sideWeight,
                                      float32 heightMask,
                                      float32 brushDelta)
{
    const uint32 seedU = config.Seed % 65536u;
    const float32 detailScale = std::max(config.DetailScale, 0.05f);
    const float32 crackFreq = std::max(0.1f, config.DecayingPaint.CrackScale * detailScale);
    const float32 flakeFreq = std::max(0.1f, config.DecayingPaint.FlakeScale * detailScale);
    const float32 paintDecayCfg = Math::Clamp01(config.DecayingPaint.DecayAmount);
    const float32 paintHeightW = config.DecayingPaint.UseHeightMask ? Math::Clamp01(heightMask) : 1.0f;
    const float32 convexity = std::max(0.0f, std::clamp(signedCurvature, -1.0f, 1.0f));

    // Continuous 3D domain warp (C2 smooth everywhere — matches surface_aging.glsl GE_EvalPaintField bit-for-bit).
    const Vector3 warp(
        SampleSharedFbm3(worldPos * (flakeFreq * 1.15f), seedU + 409u) - 0.5f,
        SampleSharedFbm3(worldPos * (flakeFreq * 1.15f) + Vector3(13.7f, 5.1f, 9.3f), seedU + 419u) - 0.5f,
        SampleSharedFbm3(worldPos * (flakeFreq * 1.15f) + Vector3(4.2f, 19.3f, 11.1f), seedU + 421u) - 0.5f);

    const Vector3 stretched(worldPos.x * flakeFreq + warp.x * 0.65f,
                            worldPos.y * flakeFreq * (1.0f - 0.30f * sideWeight) + warp.y * 0.65f,
                            worldPos.z * flakeFreq + warp.z * 0.65f);
    const Voronoi3DResult flakeVor = SampleSharedVoronoi3D(stretched, seedU + 401u);
    const float32 vorBorder = Math::Clamp01(flakeVor.BorderDist * 1.45f);

    const float32 fbm5Raw = SampleSharedFbm5(worldPos * (crackFreq * 0.55f) + warp * 0.42f, seedU + 433u);
    const float32 fbm5 = Smoothstep(0.18f, 0.82f, fbm5Raw);
    const float32 microChip = SampleSharedFbm3(worldPos * (flakeFreq * 3.2f) + warp * 0.20f, seedU + 443u);

    const float32 edgeStress = Math::Clamp01(convexity * 0.55f + 0.08f);
    const float32 gi = std::clamp(config.GlobalIntensity, 0.0f, 2.0f);
    const float32 peelStage = Smoothstep(0.36f, 0.88f, Math::Clamp01(gi)) * std::max(gi, 1.0f);
    const float32 decayDrive =
        Math::Clamp01(((paintDecayCfg + edgeStress * 0.14f + topWeight * 0.12f) * peelStage + brushDelta * 0.5f) *
                      paintHeightW);

    return fbm5 * 0.58f + vorBorder * 0.26f + microChip * 0.16f - decayDrive;
}

float32 EvaluateSharedPaintDecayFieldAndGradient(const Components::SurfaceAging& config,
                                                 const Vector3& worldPos,
                                                 const Vector3& worldNormal,
                                                 float32 signedCurvature,
                                                 float32 topWeight,
                                                 float32 sideWeight,
                                                 float32 heightMask,
                                                 float32 brushDelta,
                                                 Vector3& outTangentGradToIntact)
{
    const float32 fC = EvaluateSharedPaintDecayField(config, worldPos, signedCurvature, topWeight, sideWeight,
                                                     heightMask, brushDelta);

    const Vector3 n = SafeNormalize(worldNormal, Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 ref = std::fabs(n.y) < 0.99f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
    const Vector3 T = SafeNormalize(Vector3::Cross(ref, n), Vector3(1.0f, 0.0f, 0.0f));
    const Vector3 B = SafeNormalize(Vector3::Cross(n, T), Vector3(0.0f, 0.0f, 1.0f));

    const float32 eps = 0.008f / std::clamp(config.DetailScale, 0.5f, 3.0f);
    const float32 fTp = EvaluateSharedPaintDecayField(config, worldPos + T * eps, signedCurvature, topWeight, sideWeight,
                                                      heightMask, brushDelta);
    const float32 fTm = EvaluateSharedPaintDecayField(config, worldPos - T * eps, signedCurvature, topWeight, sideWeight,
                                                      heightMask, brushDelta);
    const float32 fBp = EvaluateSharedPaintDecayField(config, worldPos + B * eps, signedCurvature, topWeight, sideWeight,
                                                      heightMask, brushDelta);
    const float32 fBm = EvaluateSharedPaintDecayField(config, worldPos - B * eps, signedCurvature, topWeight, sideWeight,
                                                      heightMask, brushDelta);

    const float32 dFdT = (fTp - fTm) / (2.0f * eps);
    const float32 dFdB = (fBp - fBm) / (2.0f * eps);
    outTangentGradToIntact = T * dFdT + B * dFdB;
    return fC;
}

SurfaceAgingMaskSample EvaluateSurfaceAgingMasks(const Components::SurfaceAging& config,
                                                 const SurfaceSampleInput& input,
                                                 const Components::SurfaceAgingBrushMask* brushMask)
{
    SurfaceAgingMaskSample out{};
    const uint32 seedU = config.Seed % 65536u;
    const float32 detailScale = std::max(config.DetailScale, 0.05f);
    const float32 globalIntensity = Math::Clamp01(config.GlobalIntensity);

    out.CurvatureMask = EvaluateCurvatureMask(input.SignedCurvature, config.Curvature);
    out.Orientation = EvaluateOrientationWeights(input.WorldNormal, input.LocalNormal,
                                                 input.WorldPosition, config.Orientation, config.Seed);
    out.HeightMask = EvaluateHeightMask(input.LocalHeight01, input.WorldPosition.y,
                                        input.WorldPosition, config.Height, config.Seed);
    out.LocalBrushDelta = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                  Components::SurfaceAgingMaskLayer::Global);

    if (!config.Enabled || globalIntensity <= 1.0e-4f)
        return out;

    const float32 gi = std::clamp(config.GlobalIntensity, 0.0f, 2.0f);
    const float32 prog01 = Math::Clamp01(gi);
    const float32 progOver = std::max(gi, 1.0f);
    const float32 earlyStage = Smoothstep(0.03f, 0.38f, prog01) * progOver;
    const float32 midStage = Smoothstep(0.20f, 0.56f, prog01) * progOver;
    const float32 peelStage = Smoothstep(0.36f, 0.88f, prog01) * progOver;
    const float32 lateStage = Smoothstep(0.58f, 0.96f, prog01) * progOver;

    // 1. Edge Wear (curvature/convexity-driven chipping + breakup noise)
    if (config.EdgeWear.Enabled && config.EdgeWear.Intensity > 1.0e-4f)
    {
        const float32 convex = std::max(input.Convexity, std::max(0.0f, input.SignedCurvature));
        const float32 chipNoise = SampleSharedFbm3(input.WorldPosition * (config.EdgeWear.ChippingScale * detailScale),
                                                   seedU + 101u);
        const float32 baseEdge = Smoothstep(config.EdgeWear.CurvatureThreshold,
                                            config.EdgeWear.CurvatureThreshold + 0.25f,
                                            convex + (chipNoise - 0.5f) * config.EdgeWear.BreakupNoise * 0.55f);
        const float32 orientW = SelectOrientationWeight(out.Orientation, config.EdgeWear.OrientationTarget,
                                                        config.Orientation);
        const float32 hW = config.EdgeWear.UseHeightMask ? out.HeightMask : 1.0f;
        const float32 brush = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                      Components::SurfaceAgingMaskLayer::EdgeWear);
        out.EdgeWear = ApplyBrushDelta(baseEdge * orientW * hW * config.EdgeWear.Intensity * earlyStage, brush);
    }

    // 2. General Wear & Tear (scratches, scuffs, surface abrasion)
    if (config.WearTear.Enabled && config.WearTear.Intensity > 1.0e-4f)
    {
        const float32 scale = config.WearTear.AbrasionScale * detailScale;
        const float32 invLen = 1.0f / std::max(config.WearTear.ScratchLength, 0.05f);
        const Vector3 pA(input.WorldPosition.x * scale * 2.4f,
                         input.WorldPosition.y * scale * 0.45f * invLen,
                         input.WorldPosition.z * scale * 2.4f);
        const Vector3 pB((input.WorldPosition.x + input.WorldPosition.z) * scale * 1.9f,
                         input.WorldPosition.y * scale * 1.9f,
                         (input.WorldPosition.z - input.WorldPosition.x) * scale * 0.4f * invLen);
        const float32 sA = Smoothstep(1.0f - config.WearTear.ScratchDensity * 0.42f, 0.96f,
                                      SampleSharedFbm3(pA, seedU + 211u));
        const float32 sB = Smoothstep(1.0f - config.WearTear.ScratchDensity * 0.38f, 0.96f,
                                      SampleSharedFbm3(pB, seedU + 227u));
        const float32 scuffs = Smoothstep(0.45f, 0.85f,
                                          SampleSharedFbm3(input.WorldPosition * (scale * 0.6f), seedU + 239u)) *
                               config.WearTear.ScuffIntensity;
        const float32 orientW = SelectOrientationWeight(out.Orientation, config.WearTear.OrientationTarget,
                                                        config.Orientation);
        const float32 hW = config.WearTear.UseHeightMask ? out.HeightMask : 1.0f;
        const float32 brush = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                      Components::SurfaceAgingMaskLayer::WearTear);
        const float32 combined = Math::Clamp01(std::max(sA, sB) + scuffs * 0.7f);
        out.WearTear = ApplyBrushDelta(combined * orientW * hW * config.WearTear.Intensity * earlyStage, brush);
    }

    // 3. Cavities (concavity/crevice accumulation, ambient darkening, pitting)
    if (config.Cavities.Enabled && config.Cavities.Intensity > 1.0e-4f)
    {
        const float32 concave = std::max(input.Cavity, std::max(0.0f, -input.SignedCurvature));
        const float32 grimeNoise = SampleSharedFbm3(input.WorldPosition * (config.Cavities.GrimeScale * detailScale),
                                                    seedU + 307u);
        const Voronoi3DResult pitVor = SampleSharedVoronoi3D(
            input.WorldPosition * (config.Cavities.GrimeScale * 1.8f * detailScale), seedU + 313u);
        const float32 pits = Smoothstep(0.28f, 0.05f, pitVor.F1) * config.Cavities.PittingStrength;
        const float32 cavityBase = Smoothstep(config.Cavities.DepthThreshold,
                                              config.Cavities.DepthThreshold + 0.35f,
                                              concave + grimeNoise * 0.25f);
        const float32 hW = config.Cavities.UseHeightMask ? out.HeightMask : 1.0f;
        const float32 brush = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                      Components::SurfaceAgingMaskLayer::Cavities);
        out.Cavities = ApplyBrushDelta(Math::Clamp01(cavityBase + pits * 0.45f) * hW * config.Cavities.Intensity * midStage,
                                       brush);
    }

    // 4. Dirt (orientation-aware: settled dust on top vs vertical streaks on sides + ground splash + crevice fill)
    if (config.Dirt.Enabled && config.Dirt.Intensity > 1.0e-4f)
    {
        const float32 groundDist = input.WorldPosition.y - input.GroundHeight;
        const float32 groundProx = 1.0f - Smoothstep(0.0f, std::max(config.Dirt.GroundFadeHeight, 0.05f), groundDist);
        const float32 splashNoise = SampleSharedFbm3(input.WorldPosition * (3.5f * detailScale), seedU + 353u);
        out.GroundSplash = Math::Clamp01(groundProx * (0.45f + 0.55f * splashNoise) * config.Dirt.GroundSplashStrength);

        const float32 dustNoise = SampleSharedFbm3(input.WorldPosition * (2.2f * detailScale), seedU + 367u);
        out.TopDust = Math::Clamp01(out.Orientation.Top * config.Orientation.TopStrength *
                                    (0.35f + 0.65f * dustNoise) * config.Dirt.TopDustStrength);

        const Vector3 streakCoord(input.WorldPosition.x * 6.5f * detailScale,
                                  input.WorldPosition.y * (1.2f / std::max(config.Dirt.StreakLength, 0.2f)) * detailScale,
                                  input.WorldPosition.z * 6.5f * detailScale);
        const float32 streakField = Smoothstep(0.42f, 0.86f, SampleSharedFbm3(streakCoord, seedU + 383u));
        out.SideStreaks = Math::Clamp01(out.Orientation.Side * config.Orientation.SideStrength *
                                        streakField * config.Dirt.SideStreakStrength);

        const float32 creviceDirt = std::max(input.Cavity, out.Cavities) * config.Dirt.CreviceFill;
        const float32 hW = config.Dirt.UseHeightMask ? out.HeightMask : 1.0f;
        const float32 brush = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                      Components::SurfaceAgingMaskLayer::Dirt);
        const float32 combinedDirt = Math::Clamp01(std::max({out.GroundSplash, out.TopDust, out.SideStreaks, creviceDirt}));
        out.Dirt = ApplyBrushDelta(combinedDirt * hW * config.Dirt.Intensity * earlyStage, brush);
    }

    // 5. Decaying Paint (exact shared continuous field matching GPU surface_aging.glsl)
    if (config.DecayingPaint.Enabled && config.DecayingPaint.Coverage > 1.0e-4f)
    {
        const float32 brush = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                      Components::SurfaceAgingMaskLayer::DecayingPaint);
        Vector3 gradToIntact{};
        const float32 fC = EvaluateSharedPaintDecayFieldAndGradient(
            config, input.WorldPosition, input.WorldNormal, input.SignedCurvature,
            out.Orientation.Top, out.Orientation.Side, out.HeightMask, brush, gradToIntact);

        const float32 coverage = Smoothstep(-0.025f, 0.025f, fC) * config.DecayingPaint.Coverage;
        out.PaintCoverage = Math::Clamp01(coverage);
        out.PaintDecay = Math::Clamp01(config.DecayingPaint.Coverage - out.PaintCoverage);

        out.PaintPeelEdge = Math::Clamp01(Smoothstep(-0.012f, 0.024f, fC) * (1.0f - Smoothstep(0.024f, 0.12f, fC))) *
                            Math::Clamp01(config.DecayingPaint.DecayAmount * peelStage * 2.0f) * globalIntensity;

        const float32 crackFreq = std::max(0.1f, config.DecayingPaint.CrackScale * detailScale);
        const Voronoi3DResult crackVor = SampleSharedVoronoi3D(input.WorldPosition * crackFreq, seedU + 457u);
        out.PaintCrack = Math::Clamp01(Smoothstep(0.10f, 0.015f, crackVor.BorderDist)) *
                         out.PaintCoverage * Math::Clamp01(config.DecayingPaint.DecayAmount * std::max(peelStage, midStage * 0.90f) * 1.4f);

        const float32 blisterNoise = SampleSharedFbm3(input.WorldPosition * (crackFreq * 1.35f), seedU + 479u);
        const float32 topBoost = 1.0f + out.Orientation.Top * config.DecayingPaint.TopBlisterBoost;
        out.PaintBlister = Math::Clamp01(Smoothstep(0.52f, 0.85f, blisterNoise) *
                                         config.DecayingPaint.BlisterStrength * std::max(peelStage, midStage) * topBoost *
                                         out.PaintCoverage * (0.35f + 0.65f * out.PaintPeelEdge));

        // Outward peel direction points FROM intact paint (fC > 0) OUT OVER exposed torn substrate (fC < 0): -grad(fC).
        const Vector3 n = SafeNormalize(input.WorldNormal, Vector3(0.0f, 1.0f, 0.0f));
        const Vector3 fallbackTangent = std::fabs(n.y) < 0.9f
                                            ? SafeNormalize(Vector3::Cross(Vector3(0.0f, 1.0f, 0.0f), n), Vector3(1.0f, 0.0f, 0.0f))
                                            : Vector3(1.0f, 0.0f, 0.0f);
        out.PaintPeelGradientWS = SafeNormalize(gradToIntact * -1.0f, fallbackTangent);
    }

    // 6. Procedural Moss
    if (config.Moss.Enabled && config.Moss.Intensity > 1.0e-4f)
    {
        const Vector3 n = SafeNormalize(input.WorldNormal, Vector3(0.0f, 1.0f, 0.0f));
        const Vector3 up = SafeNormalize(config.Orientation.UpDirection, Vector3(0.0f, 1.0f, 0.0f));
        const Vector3 shadeDir = SafeNormalize(config.Moss.ShadeDirection, Vector3(0.0f, 0.0f, -1.0f));

        const float32 phase = static_cast<float32>(config.Seed % 4096u) * 0.618f;
        const float32 coherent =
            0.5f + 0.25f * std::sin(input.WorldPosition.x * 2.3f + input.WorldPosition.z * 1.7f + phase) +
            0.25f * std::sin(input.WorldPosition.z * 3.1f - input.WorldPosition.y * 1.9f - phase);
        const float32 fbm = SampleSharedFbm3(input.WorldPosition * (2.0f * detailScale), seedU + 521u);
        const float32 patch = Math::Clamp01(coherent * 0.5f + fbm * 0.5f);

        const float32 topTerm = Math::Clamp01((Vector3::Dot(n, up) + 0.25f) / 1.15f) * config.Moss.TopBias;
        const float32 cavityTerm = std::max(input.Cavity, out.Cavities) * config.Moss.CavityBias;
        const float32 curvatureTerm = out.CurvatureMask * config.Moss.CurvatureBias;
        const float32 shadeDot = Math::Clamp01(Vector3::Dot(n, shadeDir) * 0.5f + 0.5f);
        const float32 shadeTerm = (1.0f - config.Moss.ShadeBias) + config.Moss.ShadeBias * shadeDot;
        const float32 moistureGround =
            1.0f - Smoothstep(0.0f, std::max(config.Dirt.GroundFadeHeight * 1.5f, 0.5f),
                              input.WorldPosition.y - input.GroundHeight);
        const float32 moistureTerm =
            (1.0f - config.Moss.HeightMoistureBias) +
            config.Moss.HeightMoistureBias * std::max(moistureGround, out.HeightMask);

        const float32 rawMoss =
            Math::Clamp01((topTerm + cavityTerm * 0.85f + curvatureTerm * 0.45f) * shadeTerm * moistureTerm *
                          (0.3f + 0.9f * patch));
        const float32 brush = EvaluateLocalBrushDelta(input.LocalPosition, brushMask,
                                                      Components::SurfaceAgingMaskLayer::Moss);
        out.Moss = ApplyBrushDelta(Smoothstep(0.25f, 0.78f, rawMoss) * config.Moss.Intensity * lateStage, brush);
    }

    return out;
}

ColorLinear EvaluateDebugViewColor(Components::SurfaceAgingDebugView view,
                                   const SurfaceAgingMaskSample& masks,
                                   float32 signedCurvature)
{
    switch (view)
    {
    case Components::SurfaceAgingDebugView::Final:
        return ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);
    case Components::SurfaceAgingDebugView::EdgeWear:
        return ColorLinear(masks.EdgeWear, masks.EdgeWear * 0.78f, masks.EdgeWear * 0.25f, 1.0f);
    case Components::SurfaceAgingDebugView::WearTear:
        return ColorLinear(masks.WearTear * 0.95f, masks.WearTear * 0.55f, masks.WearTear * 0.2f, 1.0f);
    case Components::SurfaceAgingDebugView::Cavities:
        return ColorLinear(masks.Cavities * 0.75f, masks.Cavities * 0.2f, masks.Cavities * 0.9f, 1.0f);
    case Components::SurfaceAgingDebugView::Dirt:
        return ColorLinear(masks.Dirt * 0.65f, masks.Dirt * 0.42f, masks.Dirt * 0.18f, 1.0f);
    case Components::SurfaceAgingDebugView::DecayingPaint:
        return ColorLinear(masks.PaintDecay, masks.PaintCoverage * 0.85f, masks.PaintBlister, 1.0f);
    case Components::SurfaceAgingDebugView::PaintPeelEdges:
        return ColorLinear(masks.PaintPeelEdge, masks.PaintCrack * 0.8f, masks.PaintBlister * 0.5f, 1.0f);
    case Components::SurfaceAgingDebugView::Moss:
        return ColorLinear(masks.Moss * 0.2f, masks.Moss * 0.9f, masks.Moss * 0.25f, 1.0f);
    case Components::SurfaceAgingDebugView::Curvature:
    {
        const float32 convex = Math::Clamp01(std::max(0.0f, signedCurvature));
        const float32 concave = Math::Clamp01(std::max(0.0f, -signedCurvature));
        return ColorLinear(0.08f + convex * 0.92f, 0.08f + (convex + concave) * 0.22f, 0.08f + concave * 0.92f, 1.0f);
    }
    case Components::SurfaceAgingDebugView::OrientationTopSide:
        return ColorLinear(masks.Orientation.Underside, masks.Orientation.Top, masks.Orientation.Side, 1.0f);
    case Components::SurfaceAgingDebugView::Height:
    {
        const float32 h = Math::Clamp01(masks.HeightMask);
        return ColorLinear(h, Smoothstep(0.2f, 0.9f, h), 1.0f - h * 0.75f, 1.0f);
    }
    case Components::SurfaceAgingDebugView::LocalBrushMask:
    {
        const float32 boost = Math::Clamp01(std::max(0.0f, masks.LocalBrushDelta));
        const float32 erase = Math::Clamp01(std::max(0.0f, -masks.LocalBrushDelta));
        return ColorLinear(0.35f + erase * 0.65f - boost * 0.25f,
                           0.35f + boost * 0.65f - erase * 0.25f,
                           0.35f + boost * 0.35f - erase * 0.25f, 1.0f);
    }
    }
    return ColorLinear(1.0f, 1.0f, 1.0f, 1.0f);
}

SurfaceAgingPbrSample EvaluateSurfaceAgingPbr(const Components::SurfaceAging& config,
                                              const SurfaceSampleInput& input,
                                              const SurfaceAgingPbrSample& basePbr,
                                              const Components::SurfaceAgingBrushMask* brushMask,
                                              SurfaceAgingMaskSample* outMasks)
{
    const SurfaceAgingMaskSample masks = EvaluateSurfaceAgingMasks(config, input, brushMask);
    if (outMasks)
        *outMasks = masks;

    if (config.DebugView != Components::SurfaceAgingDebugView::Final)
    {
        SurfaceAgingPbrSample dbg = basePbr;
        dbg.BaseColor = EvaluateDebugViewColor(config.DebugView, masks, input.SignedCurvature);
        dbg.Roughness = 0.85f;
        dbg.Metallic = 0.0f;
        dbg.AmbientOcclusion = 1.0f;
        return dbg;
    }

    SurfaceAgingPbrSample out = basePbr;
    if (!config.Enabled || config.GlobalIntensity <= 1.0e-4f)
        return out;

    const float32 relief = std::max(config.PbrReliefStrength, 0.0f);

    // Layer 1: Edge Wear (under intact paint when DecayingPaint is active, exposing bare metal on worn/peeled substrate)
    if (masks.EdgeWear > 1.0e-4f)
    {
        out.BaseColor = LerpColor(out.BaseColor, config.EdgeWear.ExposedColor, masks.EdgeWear);
        out.Roughness = Math::Lerp(out.Roughness, config.EdgeWear.Roughness, masks.EdgeWear);
        out.Metallic = Math::Lerp(out.Metallic, config.EdgeWear.Metallic, masks.EdgeWear);
        out.AmbientOcclusion *= (1.0f - masks.EdgeWear * config.EdgeWear.AoStrength * 0.25f);
        out.Height = Math::Clamp01(out.Height - masks.EdgeWear * 0.08f * relief);
    }

    // Layer 5: Decaying paint coat over exposed substrate/bare metal
    if (config.DecayingPaint.Enabled && config.DecayingPaint.Coverage > 1.0e-4f)
    {
        const float32 paintW = masks.PaintCoverage;
        const float32 decayW = masks.PaintDecay;
        const ColorLinear substrateCol = LerpColor(out.BaseColor, config.DecayingPaint.SubstrateColor, decayW * 0.80f);
        const ColorLinear paintCol = LerpColor(config.DecayingPaint.PaintColor,
                                               config.DecayingPaint.PrimerColor,
                                               masks.PaintPeelEdge * 0.35f);
        out.BaseColor = LerpColor(substrateCol, paintCol, paintW);
        out.Roughness = Math::Lerp(Math::Lerp(out.Roughness, config.DecayingPaint.SubstrateRoughness, decayW * 0.80f),
                                   config.DecayingPaint.PaintRoughness, paintW);
        out.Metallic = Math::Lerp(Math::Lerp(out.Metallic, config.DecayingPaint.SubstrateMetallic, decayW * 0.80f),
                                  config.DecayingPaint.PaintMetallic, paintW);
        out.Height = Math::Clamp01(0.35f + 0.45f * paintW + 0.20f * masks.PaintBlister +
                                   0.15f * masks.PaintPeelEdge * config.DecayingPaint.EdgeCurlRelief);
        out.AmbientOcclusion *= (1.0f - masks.PaintPeelEdge * 0.35f - masks.PaintCrack * 0.30f);

        const float32 curlTilt = masks.PaintPeelEdge * config.DecayingPaint.EdgeCurlRelief * 0.45f * relief;
        out.NormalWS = SafeNormalize(out.NormalWS - masks.PaintPeelGradientWS * curlTilt, out.NormalWS);
    }

    // Layer 2: Wear & Tear
    if (masks.WearTear > 1.0e-4f)
    {
        out.BaseColor = LerpColor(out.BaseColor, config.WearTear.Color, masks.WearTear * 0.75f);
        out.Roughness = Math::Clamp01(out.Roughness + config.WearTear.RoughnessShift * masks.WearTear);
        out.Metallic = Math::Clamp01(out.Metallic + config.WearTear.MetallicShift * masks.WearTear);
        out.AmbientOcclusion *= (1.0f - masks.WearTear * config.WearTear.AoDarken);
        out.Height = Math::Clamp01(out.Height - masks.WearTear * 0.06f * relief);
    }

    // Layer 3: Cavities
    if (masks.Cavities > 1.0e-4f)
    {
        out.BaseColor = LerpColor(out.BaseColor, config.Cavities.Color, masks.Cavities * 0.85f);
        out.Roughness = Math::Lerp(out.Roughness, config.Cavities.Roughness, masks.Cavities);
        out.Metallic *= (1.0f - masks.Cavities * 0.85f);
        out.AmbientOcclusion *= (1.0f - masks.Cavities * config.Cavities.AoDarken);
        out.Height = Math::Clamp01(out.Height - masks.Cavities * 0.12f * relief);
    }

    // Layer 4: Dirt (top dust vs side mud/streaks)
    if (masks.Dirt > 1.0e-4f)
    {
        const float32 topRatio =
            masks.TopDust / std::max(masks.TopDust + masks.SideStreaks + masks.GroundSplash, 1.0e-4f);
        const ColorLinear dirtCol = LerpColor(config.Dirt.SideMudColor, config.Dirt.TopDustColor, topRatio);
        out.BaseColor = LerpColor(out.BaseColor, dirtCol, masks.Dirt);
        out.Roughness = Math::Lerp(out.Roughness, config.Dirt.Roughness, masks.Dirt);
        out.Metallic *= (1.0f - masks.Dirt * 0.9f);
        out.AmbientOcclusion *= (1.0f - masks.Dirt * config.Dirt.AoStrength);
        out.Height = Math::Clamp01(out.Height + masks.Dirt * 0.08f * relief);
    }

    // Layer 6: Procedural Moss
    if (masks.Moss > 1.0e-4f)
    {
        out.BaseColor = LerpColor(out.BaseColor, config.Moss.ColorTint, masks.Moss);
        out.Roughness = Math::Lerp(out.Roughness, config.Moss.Roughness, masks.Moss);
        out.Metallic *= (1.0f - masks.Moss);
        out.Fuzz = Math::Clamp01(Math::Lerp(out.Fuzz, config.Moss.FuzzStrength, masks.Moss));
        out.AmbientOcclusion *= (1.0f - masks.Moss * 0.25f);
        out.Height = Math::Clamp01(out.Height + masks.Moss * 0.18f * relief);
    }

    out.AmbientOcclusion = Math::Clamp01(out.AmbientOcclusion);
    out.Roughness = std::clamp(out.Roughness, 0.04f, 1.0f);
    out.Metallic = Math::Clamp01(out.Metallic);
    return out;
}

} // namespace GameEngine::SurfaceAging
