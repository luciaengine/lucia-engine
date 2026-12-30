#include "Engine/Weather/SurfaceDeformationField.h"

// Track/rut/dust/spray models adapted from diffusionstudio/fuji-drift
// (src/{tracks,ruts,dust,spray}.ts, MIT License, Copyright (c) 2026 Diffusion Studio Inc.).
// Snow track delegation reuses SnowTrackField (adapted from dxu/wobble-fx, MIT License,
// Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "Engine/Rendering/WeatherContactField.h"
#include "Mathematics/Interpolation.h"
#include "Ocean/WaterRippleSimulation.h"
#include "TerrainECS/GroundDeformationBuffer.h"
#include "TerrainECS/TrampledVegetationTrails.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Engine
{
namespace
{

using Mathematics::Vector2;
using Mathematics::Vector3;

constexpr uint32 kMinResolution = 8u;
constexpr uint32 kMaxResolution = 1024u;
// ~tan(33 deg) repose slope limit for loose dry sand.
constexpr float32 kDrySandReposeTan = 0.6494f;
constexpr float32 kMinSegmentEpsilon = 1e-4f;

uint32 ClampStateIndex(SurfaceStateId state)
{
    const uint32 raw = static_cast<uint32>(state);
    return raw < kSurfaceStateCount ? raw : 0u;
}

uint32 PositiveMod(int64 value, uint32 modulus)
{
    const int64 m = static_cast<int64>(modulus);
    int64 r = value % m;
    if (r < 0)
        r += m;
    return static_cast<uint32>(r);
}

float32 PointToSegmentDistanceSq2D(const Vector2& p, const Vector2& a, const Vector2& b)
{
    const Vector2 ab = b - a;
    const float32 lenSq = Vector2::Dot(ab, ab);
    if (lenSq <= 1e-8f)
    {
        const Vector2 d = p - a;
        return Vector2::Dot(d, d);
    }
    const float32 t = Math::Clamp01(Vector2::Dot(p - a, ab) / lenSq);
    const Vector2 closest = a + ab * t;
    const Vector2 d = p - closest;
    return Vector2::Dot(d, d);
}

Vector3 SafeLateralXZ(const Vector3& start, const Vector3& end, float32 fallbackYawRadians = 0.0f)
{
    const float32 dx = end.x - start.x;
    const float32 dz = end.z - start.z;
    const float32 len = std::hypot(dx, dz);
    if (len > kMinSegmentEpsilon)
        return {-dz / len, 0.0f, dx / len};
    return {std::cos(fallbackYawRadians), 0.0f, -std::sin(fallbackYawRadians)};
}

struct CarryDeposit
{
    Vector2 StartXZ{};
    Vector2 EndXZ{};
    float32 HalfWidth = 0.14f;
    SurfaceStateId SourceState = SurfaceStateId::DryAsphalt;
    float32 Coating01 = 0.0f;
    float32 Wetness01 = 0.0f;
    float32 AgeSeconds = 0.0f;
    float32 LifetimeSeconds = 60.0f;
};

constexpr std::array<const char*, kSurfaceStateCount> kStateNames = {
    "DryAsphalt",
    "DryDirtGravel",
    "WetPuddle",
    "Mud",
    "Snow",
    "Slush",
    "Ice",
    "DrySand",
    "WetSand",
    "GrassFoliage",
    "ShallowWater",
};

constexpr std::array<SurfaceStateProfile, kSurfaceStateCount> kStateProfiles = {{
    // DryAsphalt
    {1.05f, 0.012f, 0.00f, 0.00f, 0.00f, 0.00f, 1.00f, 0.00f, 0.0f, 0.000f, 0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 1.00f, false},
    // DryDirtGravel
    {0.78f, 0.032f, 0.06f, 0.70f, 0.18f, 0.55f, 0.65f, 0.24f, 8.6f, 0.004f, 0.08f, 0.00f, 0.15f, 0.90f, 0.65f, 0.45f, false},
    // WetPuddle
    {0.58f, 0.048f, 0.02f, 0.25f, 0.14f, 0.15f, 0.80f, 0.10f, 8.6f, 0.030f, 0.00f, 1.00f, 0.85f, 0.00f, 1.00f, 0.15f, false},
    // Mud
    {0.44f, 0.110f, 0.14f, 1.15f, 0.26f, 0.72f, 0.35f, 0.32f, 8.6f, 0.001f, 0.03f, 0.70f, 1.00f, 0.00f, 0.95f, 0.70f, true},
    // Snow
    {0.46f, 0.095f, 0.16f, 1.00f, 0.24f, 0.68f, 0.55f, 0.28f, 9.2f, 0.003f, 0.05f, 0.15f, 0.80f, 0.85f, 0.45f, 0.30f, true},
    // Slush
    {0.38f, 0.125f, 0.15f, 0.95f, 0.26f, 0.58f, 0.30f, 0.22f, 8.6f, 0.006f, 0.14f, 0.85f, 0.95f, 0.10f, 1.00f, 0.50f, true},
    // Ice
    {0.18f, 0.008f, 0.005f, 0.10f, 0.08f, 0.20f, 0.95f, 0.05f, 6.0f, 0.002f, 0.00f, 0.25f, 0.25f, 0.05f, 0.10f, 0.85f, false},
    // DrySand
    {0.56f, 0.090f, 0.13f, 0.90f, 0.24f, 0.30f, 0.25f, 0.18f, 7.2f, 0.010f, 1.25f, 0.00f, 0.20f, 1.00f, 0.30f, 0.35f, true},
    // WetSand
    {0.72f, 0.055f, 0.085f, 1.05f, 0.18f, 0.78f, 0.70f, 0.40f, 8.8f, 0.002f, 0.04f, 0.60f, 0.65f, 0.10f, 0.45f, 0.40f, false},
    // GrassFoliage
    {0.68f, 0.042f, 0.025f, 0.35f, 0.14f, 0.40f, 0.70f, 0.12f, 6.5f, 0.005f, 0.02f, 0.10f, 0.25f, 0.25f, 0.20f, 0.40f, false},
    // ShallowWater
    {0.50f, 0.135f, 0.03f, 0.35f, 0.20f, 0.10f, 0.85f, 0.05f, 5.0f, 0.050f, 0.00f, 1.00f, 0.95f, 0.00f, 1.20f, 0.05f, false},
}};

constexpr std::array<SurfaceSkidTint, kSurfaceStateCount> kSkidTints = {{
    // DryAsphalt: dark rubber skid mark
    {{0.055f, 0.055f, 0.060f}, {0.090f, 0.090f, 0.095f}, 0.75f, 0.62f, 0.22f},
    // DryDirtGravel: warm dark brown groove
    {{0.260f, 0.200f, 0.140f}, {0.440f, 0.350f, 0.240f}, 0.52f, 0.88f, 0.06f},
    // WetPuddle: dark damp water track
    {{0.040f, 0.045f, 0.055f}, {0.110f, 0.125f, 0.140f}, 0.62f, 0.12f, 0.00f},
    // Mud: brown smeared streak + raised ridge tint
    {{0.190f, 0.120f, 0.070f}, {0.300f, 0.190f, 0.100f}, 0.85f, 0.22f, 0.00f},
    // Snow: crisp compressed blue-white track
    {{0.500f, 0.600f, 0.720f}, {0.900f, 0.940f, 0.980f}, 0.78f, 0.38f, 0.00f},
    // Slush: wet grey-brown groove
    {{0.300f, 0.290f, 0.270f}, {0.460f, 0.440f, 0.420f}, 0.80f, 0.26f, 0.00f},
    // Ice: bright white scrape scratches
    {{0.860f, 0.930f, 0.980f}, {0.950f, 0.980f, 1.000f}, 0.68f, 0.32f, 0.12f},
    // DrySand: granular ochre groove
    {{0.640f, 0.540f, 0.360f}, {0.790f, 0.680f, 0.480f}, 0.60f, 0.92f, 0.00f},
    // WetSand: darker damp sand groove
    {{0.380f, 0.310f, 0.210f}, {0.520f, 0.430f, 0.300f}, 0.76f, 0.30f, 0.00f},
    // GrassFoliage: crushed green-brown streak
    {{0.240f, 0.280f, 0.120f}, {0.340f, 0.320f, 0.150f}, 0.65f, 0.80f, 0.05f},
    // ShallowWater: pale wake foam streak
    {{0.720f, 0.840f, 0.900f}, {0.880f, 0.940f, 0.970f}, 0.45f, 0.08f, 0.02f},
}};

constexpr std::array<SurfaceDustTint, kSurfaceStateCount> kDustTints = {{
    // DryAsphalt
    {{0.24f, 0.24f, 0.26f}, 0.55f},
    // DryDirtGravel
    {{0.56f, 0.45f, 0.32f}, 1.00f},
    // WetPuddle
    {{0.72f, 0.78f, 0.84f}, 1.15f},
    // Mud
    {{0.31f, 0.20f, 0.12f}, 1.25f},
    // Snow
    {{0.89f, 0.93f, 0.98f}, 1.35f},
    // Slush
    {{0.52f, 0.51f, 0.49f}, 1.05f},
    // Ice
    {{0.82f, 0.91f, 0.99f}, 0.70f},
    // DrySand
    {{0.79f, 0.69f, 0.48f}, 1.20f},
    // WetSand
    {{0.49f, 0.41f, 0.28f}, 0.65f},
    // GrassFoliage
    {{0.36f, 0.46f, 0.19f}, 0.75f},
    // ShallowWater
    {{0.78f, 0.88f, 0.95f}, 1.40f},
}};

SurfaceDeformationConfig SanitizeConfig(const SurfaceDeformationConfig& raw)
{
    SurfaceDeformationConfig cfg = raw;
    cfg.Resolution = std::clamp(cfg.Resolution, kMinResolution, kMaxResolution);
    cfg.WorldExtentMeters = std::max(cfg.WorldExtentMeters, 2.0f);
    cfg.SnowResolution = std::clamp(cfg.SnowResolution, 16u, kMaxResolution);
    cfg.SnowWorldSizeMeters = std::max(cfg.SnowWorldSizeMeters, 2.0f);
    cfg.MaxSkidMarks = std::max(cfg.MaxSkidMarks, 16u);
    cfg.MaxFxEvents = std::max(cfg.MaxFxEvents, 16u);
    cfg.MaxCarryOverDeposits = std::max(cfg.MaxCarryOverDeposits, 16u);
    cfg.DefaultCarryDecayMeters = std::max(cfg.DefaultCarryDecayMeters, 0.5f);
    cfg.SkidMarkLifetimeSeconds = std::max(cfg.SkidMarkLifetimeSeconds, 1.0f);
    cfg.CarryDepositLifetimeSeconds = std::max(cfg.CarryDepositLifetimeSeconds, 1.0f);
    return cfg;
}

TerrainECS::GroundDeformationBufferConfig MakeGroundConfig(const SurfaceDeformationConfig& cfg)
{
    TerrainECS::GroundDeformationBufferConfig out{};
    out.Resolution = cfg.Resolution;
    out.TexelSize = cfg.WorldExtentMeters / static_cast<float32>(cfg.Resolution);
    out.MaxDepth = 0.75f;
    out.MaxRimHeight = 0.50f;
    out.RimVolumeFraction = 0.85f;
    out.CompactionResistance = 0.70f;
    out.DefaultRecoveryRate = 0.0f;
    out.CompactionRecoveryScale = 0.25f;
    return out;
}

TerrainECS::TrampledVegetationTrailsConfig MakeVegetationConfig(const SurfaceDeformationConfig& cfg)
{
    TerrainECS::TrampledVegetationTrailsConfig out{};
    out.Resolution = cfg.Resolution;
    out.TexelSize = cfg.WorldExtentMeters / static_cast<float32>(cfg.Resolution);
    out.StrengthRecoveryRate = 0.12f;
    out.LeanRecoveryRate = 0.18f;
    out.PaleRecoveryRate = 0.05f;
    return out;
}

Ocean::WaterRipplePoolDesc MakeRippleDesc(const SurfaceDeformationConfig& cfg, const Vector2& focusXZ)
{
    const float32 half = cfg.WorldExtentMeters * 0.5f;
    Ocean::WaterRipplePoolDesc desc{};
    desc.BoundsMinXZ = {focusXZ.x - half, focusXZ.y - half};
    desc.BoundsMaxXZ = {focusXZ.x + half, focusXZ.y + half};
    desc.Width = cfg.Resolution;
    desc.Height = cfg.Resolution;
    desc.WaveSpeed = 1.6f;
    desc.Damping = 1.4f;
    desc.MaxAmplitude = 0.25f;
    return desc;
}

bool IsCoatingSource(SurfaceStateId state)
{
    return state == SurfaceStateId::WetPuddle || state == SurfaceStateId::Mud ||
           state == SurfaceStateId::Snow || state == SurfaceStateId::Slush ||
           state == SurfaceStateId::WetSand || state == SurfaceStateId::ShallowWater;
}

bool IsDeformableGroundState(SurfaceStateId state)
{
    return state == SurfaceStateId::DryDirtGravel || state == SurfaceStateId::Mud ||
           state == SurfaceStateId::Slush || state == SurfaceStateId::DrySand ||
           state == SurfaceStateId::WetSand;
}

bool IsWaterSurfaceState(SurfaceStateId state)
{
    return state == SurfaceStateId::WetPuddle || state == SurfaceStateId::ShallowWater;
}

SurfaceFxKind ChooseFxKind(SurfaceStateId state, float32 speedMps, float32 slip01, const SurfaceCarryOver& carry)
{
    switch (state)
    {
    case SurfaceStateId::DryAsphalt:
        if (carry.Coating01 > 0.25f)
            return carry.SourceState == SurfaceStateId::Mud ? SurfaceFxKind::MudSplatter : SurfaceFxKind::WaterSplash;
        return slip01 >= 0.22f ? SurfaceFxKind::RubberSkid : SurfaceFxKind::None;
    case SurfaceStateId::DryDirtGravel:
        return (speedMps >= 3.5f || slip01 >= 0.25f) ? SurfaceFxKind::GravelSpray : SurfaceFxKind::DustPlume;
    case SurfaceStateId::WetPuddle:
    case SurfaceStateId::ShallowWater:
        return SurfaceFxKind::WaterSplash;
    case SurfaceStateId::Mud:
    case SurfaceStateId::Slush:
        return SurfaceFxKind::MudSplatter;
    case SurfaceStateId::Snow:
        return SurfaceFxKind::SnowRoosterTail;
    case SurfaceStateId::Ice:
        return (slip01 >= 0.12f || speedMps >= 1.5f) ? SurfaceFxKind::IceScrape : SurfaceFxKind::None;
    case SurfaceStateId::DrySand:
    case SurfaceStateId::WetSand:
        return SurfaceFxKind::SandPuff;
    case SurfaceStateId::GrassFoliage:
        return SurfaceFxKind::GrassBits;
    }
    return SurfaceFxKind::None;
}

} // namespace

// ---------------------------------------------------------------------------
// Metadata tables
// ---------------------------------------------------------------------------

const char* SurfaceStateName(SurfaceStateId state)
{
    return kStateNames[ClampStateIndex(state)];
}

const SurfaceStateProfile& GetSurfaceStateProfile(SurfaceStateId state)
{
    return kStateProfiles[ClampStateIndex(state)];
}

const SurfaceSkidTint& GetSurfaceSkidTint(SurfaceStateId state)
{
    return kSkidTints[ClampStateIndex(state)];
}

const SurfaceDustTint& GetSurfaceDustTint(SurfaceStateId state)
{
    return kDustTints[ClampStateIndex(state)];
}

// ---------------------------------------------------------------------------
// Weather classification
// ---------------------------------------------------------------------------

float32 InferTemperatureCelsius(const Components::WeatherManager& weather)
{
    float32 baseTemp = 15.0f;
    switch (weather.Season)
    {
    case Components::WeatherSeason::Spring:
        baseTemp = 14.0f;
        break;
    case Components::WeatherSeason::Summer:
        baseTemp = 24.0f;
        break;
    case Components::WeatherSeason::Autumn:
        baseTemp = 10.0f;
        break;
    case Components::WeatherSeason::Winter:
        baseTemp = -1.5f;
        break;
    }

    if (weather.Condition == Components::WeatherCondition::Snow || weather.Snow >= 0.5f)
        baseTemp = std::min(baseTemp, -3.5f);
    else if (weather.Condition == Components::WeatherCondition::Hail || weather.Hail >= 0.5f)
        baseTemp = std::min(baseTemp, 1.0f);
    else if (weather.Condition == Components::WeatherCondition::Storm)
        baseTemp -= 3.0f;

    return baseTemp;
}

SurfaceWeatherInput MakeSurfaceWeatherInput(const Components::WeatherManager& weather,
                                            SurfaceStateId baseSurface,
                                            float32 snowDepthMeters)
{
    return MakeSurfaceWeatherInput(weather, InferTemperatureCelsius(weather), baseSurface, snowDepthMeters);
}

SurfaceWeatherInput MakeSurfaceWeatherInput(const Components::WeatherManager& weather,
                                            float32 temperatureCelsius,
                                            SurfaceStateId baseSurface,
                                            float32 snowDepthMeters)
{
    SurfaceWeatherInput out{};
    out.BaseSurface = baseSurface;
    out.Wetness01 = Math::Clamp01(weather.Wetness);
    out.Rain01 = Math::Clamp01(weather.Rain);
    out.Snow01 = Math::Clamp01(weather.Snow);
    out.SnowDepthMeters = std::max(0.0f, snowDepthMeters);
    out.TemperatureCelsius = temperatureCelsius;
    out.WindSpeedMps = std::max(0.0f, weather.WindSpeed);
    return out;
}

SurfaceStateId ResolveSurfaceState(const SurfaceWeatherInput& input)
{
    const float32 wetness = Math::Clamp01(input.Wetness01);
    const float32 rain = Math::Clamp01(input.Rain01);
    const float32 snow = Math::Clamp01(input.Snow01);
    const float32 moisture = std::max(wetness, rain);
    const float32 hollow = Math::Clamp01(input.HollowDepth01);
    const float32 shore = Math::Clamp01(input.ShorelineMoisture01);
    const float32 wear = Math::Clamp01(input.TrampleWear01);
    const float32 temp = input.TemperatureCelsius;

    if (input.WaterDepthMeters > 0.02f)
    {
        if (temp < 0.0f && input.WaterDepthMeters < 0.35f)
            return SurfaceStateId::Ice;
        return SurfaceStateId::ShallowWater;
    }

    if (input.SnowDepthMeters >= 0.04f || snow >= 0.55f)
    {
        if (temp >= 0.5f && moisture >= 0.35f)
            return SurfaceStateId::Slush;
        if (input.BaseSurface == SurfaceStateId::WetPuddle && temp < 0.0f)
            return SurfaceStateId::Ice;
        return SurfaceStateId::Snow;
    }

    if (input.BaseSurface == SurfaceStateId::Slush ||
        (input.SnowDepthMeters > 0.005f && moisture >= 0.35f && temp >= 0.0f))
    {
        return temp < 0.0f ? SurfaceStateId::Ice : SurfaceStateId::Slush;
    }

    if (input.BaseSurface == SurfaceStateId::Ice || input.BaseSurface == SurfaceStateId::WetPuddle)
        return temp < 0.0f ? SurfaceStateId::Ice : SurfaceStateId::WetPuddle;

    if (hollow >= 0.35f && moisture >= 0.30f)
        return temp < 0.0f ? SurfaceStateId::Ice : SurfaceStateId::WetPuddle;

    switch (input.BaseSurface)
    {
    case SurfaceStateId::DryAsphalt:
        if (moisture >= 0.35f && temp < 0.0f)
            return SurfaceStateId::Ice;
        if (hollow >= 0.45f && moisture >= 0.35f)
            return SurfaceStateId::WetPuddle;
        return SurfaceStateId::DryAsphalt;

    case SurfaceStateId::DryDirtGravel:
    case SurfaceStateId::Mud:
        if (moisture >= 0.30f)
            return temp < 0.0f ? SurfaceStateId::Ice : SurfaceStateId::Mud;
        if (input.BaseSurface == SurfaceStateId::Mud && moisture < 0.15f)
            return SurfaceStateId::DryDirtGravel;
        return input.BaseSurface;

    case SurfaceStateId::DrySand:
    case SurfaceStateId::WetSand:
        if (std::max(moisture, shore) >= 0.30f)
            return (temp < 0.0f && moisture >= 0.45f) ? SurfaceStateId::Ice : SurfaceStateId::WetSand;
        return SurfaceStateId::DrySand;

    case SurfaceStateId::GrassFoliage:
        if (wear >= 0.75f)
        {
            if (moisture >= 0.30f)
                return temp < 0.0f ? SurfaceStateId::Ice : SurfaceStateId::Mud;
            return SurfaceStateId::DryDirtGravel;
        }
        if (hollow >= 0.45f && moisture >= 0.40f)
            return temp < 0.0f ? SurfaceStateId::Ice : SurfaceStateId::WetPuddle;
        return SurfaceStateId::GrassFoliage;

    default:
        return input.BaseSurface;
    }
}

// ---------------------------------------------------------------------------
// SurfaceSkidMarkPool
// ---------------------------------------------------------------------------

SurfaceSkidMarkPool::SurfaceSkidMarkPool(uint32 capacity)
    : m_Capacity(std::max(capacity, 1u))
{
    m_Slots.resize(m_Capacity);
}

void SurfaceSkidMarkPool::Clear()
{
    for (auto& slot : m_Slots)
        slot = {};
    m_WriteIndex = 0u;
    m_Count = 0u;
    m_TotalEmitted = 0u;
    m_ReadCursor = 0u;
}

void SurfaceSkidMarkPool::Emit(const SurfaceSkidMarkSegment& segment)
{
    if (segment.Opacity <= 0.001f)
        return;
    SurfaceSkidMarkSegment sanitized = segment;
    sanitized.Opacity = Math::Clamp01(sanitized.Opacity);
    sanitized.InitialOpacity = sanitized.Opacity;
    sanitized.AgeSeconds = 0.0f;
    sanitized.LifetimeSeconds = std::max(sanitized.LifetimeSeconds, 0.5f);
    m_Slots[m_WriteIndex] = sanitized;
    m_WriteIndex = (m_WriteIndex + 1u) % m_Capacity;
    if (m_Count < m_Capacity)
        ++m_Count;
    ++m_TotalEmitted;
}

void SurfaceSkidMarkPool::Step(float32 deltaSeconds, float32 rain01, float32 snow01, float32 snowDepthMeters)
{
    if (deltaSeconds <= 0.0f || m_Count == 0u)
        return;

    const float32 rain = Math::Clamp01(rain01);
    const float32 snow = Math::Clamp01(snow01);
    const float32 buryFactor = 0.30f * snow + 0.15f * std::min(1.0f, std::max(0.0f, snowDepthMeters) * 4.0f);

    for (uint32 i = 0u; i < m_Count; ++i)
    {
        const uint32 idx = (m_WriteIndex + m_Capacity - m_Count + i) % m_Capacity;
        SurfaceSkidMarkSegment& seg = m_Slots[idx];
        if (seg.Opacity <= 0.001f)
            continue;

        seg.AgeSeconds += deltaSeconds;
        if (seg.AgeSeconds >= seg.LifetimeSeconds)
        {
            seg.Opacity = 0.0f;
            continue;
        }

        // Rain washes dirt/mud/slush/sand streaks rapidly and gradually dulls dry rubber marks.
        float32 washRate = 0.0f;
        if (rain > 0.0f)
        {
            switch (seg.Surface)
            {
            case SurfaceStateId::DryAsphalt:
            case SurfaceStateId::Ice:
                washRate = (seg.CarryOver01 > 0.1f ? 0.35f : 0.12f) * rain;
                break;
            case SurfaceStateId::Snow:
            case SurfaceStateId::Slush:
                washRate = 0.45f * rain;
                break;
            default:
                washRate = 0.35f * rain;
                break;
            }
        }

        const float32 lifeT = Math::Clamp01(seg.AgeSeconds / seg.LifetimeSeconds);
        const float32 ageEnvelope = 1.0f - lifeT * lifeT;
        const float32 envDecay = std::exp(-(washRate + buryFactor) * deltaSeconds);
        seg.Opacity = std::min(seg.Opacity * envDecay, seg.InitialOpacity * ageEnvelope);
        if (seg.Opacity <= 0.001f)
            seg.Opacity = 0.0f;
    }
}

uint32 SurfaceSkidMarkPool::GetActiveCount() const
{
    uint32 active = 0u;
    for (uint32 i = 0u; i < m_Count; ++i)
    {
        const uint32 idx = (m_WriteIndex + m_Capacity - m_Count + i) % m_Capacity;
        if (m_Slots[idx].Opacity > 0.001f)
            ++active;
    }
    return active;
}

uint32 SurfaceSkidMarkPool::CopyActiveSegments(std::vector<SurfaceSkidMarkSegment>& outSegments) const
{
    outSegments.clear();
    outSegments.reserve(m_Count);
    for (uint32 i = 0u; i < m_Count; ++i)
    {
        const uint32 idx = (m_WriteIndex + m_Capacity - m_Count + i) % m_Capacity;
        if (m_Slots[idx].Opacity > 0.001f)
            outSegments.push_back(m_Slots[idx]);
    }
    return static_cast<uint32>(outSegments.size());
}

uint32 SurfaceSkidMarkPool::CopyActiveSegments(std::span<SurfaceSkidMarkSegment> outSegments) const
{
    uint32 written = 0u;
    for (uint32 i = 0u; i < m_Count && written < outSegments.size(); ++i)
    {
        const uint32 idx = (m_WriteIndex + m_Capacity - m_Count + i) % m_Capacity;
        if (m_Slots[idx].Opacity > 0.001f)
            outSegments[written++] = m_Slots[idx];
    }
    return written;
}

uint32 SurfaceSkidMarkPool::DrainNewSegments(std::vector<SurfaceSkidMarkSegment>& outSegments)
{
    outSegments.clear();
    const uint64 oldestAvailable = m_TotalEmitted > m_Count ? m_TotalEmitted - m_Count : 0u;
    if (m_ReadCursor < oldestAvailable)
        m_ReadCursor = oldestAvailable;
    const uint64 pending = m_TotalEmitted - m_ReadCursor;
    outSegments.reserve(static_cast<size_t>(pending));
    for (uint64 seq = m_ReadCursor; seq < m_TotalEmitted; ++seq)
    {
        const uint32 idx = static_cast<uint32>(seq % m_Capacity);
        outSegments.push_back(m_Slots[idx]);
    }
    m_ReadCursor = m_TotalEmitted;
    return static_cast<uint32>(outSegments.size());
}

uint32 SurfaceSkidMarkPool::DrainNewSegments(std::span<SurfaceSkidMarkSegment> outSegments)
{
    const uint64 oldestAvailable = m_TotalEmitted > m_Count ? m_TotalEmitted - m_Count : 0u;
    if (m_ReadCursor < oldestAvailable)
        m_ReadCursor = oldestAvailable;
    uint32 written = 0u;
    while (m_ReadCursor < m_TotalEmitted && written < outSegments.size())
    {
        const uint32 idx = static_cast<uint32>(m_ReadCursor % m_Capacity);
        outSegments[written++] = m_Slots[idx];
        ++m_ReadCursor;
    }
    return written;
}

// ---------------------------------------------------------------------------
// SurfaceDeformationField::Impl
// ---------------------------------------------------------------------------

struct SurfaceDeformationField::Impl
{
    TerrainECS::GroundDeformationBuffer Ground;
    TerrainECS::TrampledVegetationTrails Vegetation;
    Ocean::WaterRippleSimulation Ripples;
    SnowTrackField OwnedSnow;
    SnowTrackField* ExternalSnow = nullptr;
    SurfaceSkidMarkPool SkidMarks;
    SurfaceBaseResolverFn BaseResolver;

    std::vector<float32> GrassWearGrid;
    std::vector<uint8> DrySandMaskGrid;
    std::vector<CarryDeposit> CarryDeposits;
    uint32 CarryWriteIndex = 0u;
    std::vector<SurfaceFxEvent> FxEvents;
    std::vector<Renderer::WeatherContactStampGPU> WeatherStamps;
    FlatMap<uint64, SurfaceCarryOver> ActorCarry;

    Vector2 FocusXZ{};
    uint64 Revision = 1u;
    std::array<uint32, kSurfaceStateCount> StateContactCounts{};

    explicit Impl(const SurfaceDeformationConfig& cfg)
        : Ground(MakeGroundConfig(cfg)),
          Vegetation(MakeVegetationConfig(cfg)),
          OwnedSnow(cfg.SnowResolution, cfg.SnowWorldSizeMeters),
          SkidMarks(cfg.MaxSkidMarks)
    {
        const size_t texels = static_cast<size_t>(cfg.Resolution) * cfg.Resolution;
        GrassWearGrid.assign(texels, 0.0f);
        DrySandMaskGrid.assign(texels, 0u);
        Ground.UpdateFocus({});
        Vegetation.UpdateFocus({});
        Ripples.Configure(MakeRippleDesc(cfg, {}));
    }

    SnowTrackField& ActiveSnow() { return ExternalSnow ? *ExternalSnow : OwnedSnow; }
    const SnowTrackField& ActiveSnow() const { return ExternalSnow ? *ExternalSnow : OwnedSnow; }

    void RecenterIfNeeded(const SurfaceDeformationConfig& cfg, const Vector2& targetXZ)
    {
        SnowTrackField& snow = ActiveSnow();
        if (!snow.HasMarked())
        {
            const Vector2 c = snow.GetCenter();
            if (std::hypot(targetXZ.x - c.x, targetXZ.y - c.y) > cfg.SnowWorldSizeMeters * 0.35f)
                snow.RecenterSnapped(targetXZ);
        }
    }

    uint32 WorldToSlot(const SurfaceDeformationConfig& cfg, float32 worldX, float32 worldZ, bool& outInBounds) const
    {
        const float32 texelSize = Ground.GetTexelSize();
        const int64 gx = static_cast<int64>(std::floor(worldX / texelSize));
        const int64 gz = static_cast<int64>(std::floor(worldZ / texelSize));
        outInBounds = Ground.IsGlobalTexelInBounds(gx, gz);
        if (!outInBounds)
            return 0u;
        const uint32 sx = PositiveMod(gx, cfg.Resolution);
        const uint32 sz = PositiveMod(gz, cfg.Resolution);
        return sz * cfg.Resolution + sx;
    }

    float32 SampleGrassWear(const SurfaceDeformationConfig& cfg, float32 worldX, float32 worldZ) const
    {
        bool inBounds = false;
        const uint32 idx = WorldToSlot(cfg, worldX, worldZ, inBounds);
        if (!inBounds)
            return 0.0f;
        return GrassWearGrid[idx];
    }

    void AccumulateGrassWear(const SurfaceDeformationConfig& cfg, float32 worldX, float32 worldZ, float32 delta)
    {
        bool inBounds = false;
        const uint32 idx = WorldToSlot(cfg, worldX, worldZ, inBounds);
        if (!inBounds)
            return;
        GrassWearGrid[idx] = Math::Clamp01(GrassWearGrid[idx] + delta);
    }

    void SetDrySandMaskBox(const SurfaceDeformationConfig& cfg,
                           const Vector2& startXZ,
                           const Vector2& endXZ,
                           float32 halfExtent,
                           bool isDrySand)
    {
        const float32 texelSize = Ground.GetTexelSize();
        const float32 minX = std::min(startXZ.x, endXZ.x) - halfExtent;
        const float32 maxX = std::max(startXZ.x, endXZ.x) + halfExtent;
        const float32 minZ = std::min(startXZ.y, endXZ.y) - halfExtent;
        const float32 maxZ = std::max(startXZ.y, endXZ.y) + halfExtent;
        const int64 gx0 = static_cast<int64>(std::floor(minX / texelSize));
        const int64 gx1 = static_cast<int64>(std::floor(maxX / texelSize));
        const int64 gz0 = static_cast<int64>(std::floor(minZ / texelSize));
        const int64 gz1 = static_cast<int64>(std::floor(maxZ / texelSize));
        for (int64 gz = gz0; gz <= gz1; ++gz)
        {
            for (int64 gx = gx0; gx <= gx1; ++gx)
            {
                if (!Ground.IsGlobalTexelInBounds(gx, gz))
                    continue;
                const uint32 idx = PositiveMod(gz, cfg.Resolution) * cfg.Resolution + PositiveMod(gx, cfg.Resolution);
                DrySandMaskGrid[idx] = isDrySand ? 1u : 0u;
            }
        }
    }

    void RecordCarryDeposit(const SurfaceDeformationConfig& cfg,
                            const Vector2& startXZ,
                            const Vector2& endXZ,
                            float32 halfWidth,
                            const SurfaceCarryOver& carry)
    {
        if (carry.Coating01 <= 0.02f)
            return;
        CarryDeposit dep{};
        dep.StartXZ = startXZ;
        dep.EndXZ = endXZ;
        dep.HalfWidth = std::max(halfWidth, 0.05f);
        dep.SourceState = carry.SourceState;
        dep.Coating01 = Math::Clamp01(carry.Coating01);
        dep.Wetness01 = Math::Clamp01(carry.Wetness01);
        dep.AgeSeconds = 0.0f;
        dep.LifetimeSeconds = cfg.CarryDepositLifetimeSeconds;

        if (CarryDeposits.size() < cfg.MaxCarryOverDeposits)
        {
            CarryDeposits.push_back(dep);
        }
        else
        {
            CarryDeposits[CarryWriteIndex] = dep;
            CarryWriteIndex = (CarryWriteIndex + 1u) % cfg.MaxCarryOverDeposits;
        }
    }

    void PushFx(const SurfaceDeformationConfig& cfg, const SurfaceFxEvent& evt)
    {
        if (evt.Kind == SurfaceFxKind::None || evt.Intensity <= 0.001f)
            return;
        if (FxEvents.size() >= cfg.MaxFxEvents)
            FxEvents.erase(FxEvents.begin());
        FxEvents.push_back(evt);
    }

    void EnsureRippleDomain(const SurfaceDeformationConfig& cfg, const Vector2& targetXZ)
    {
        if (!cfg.AutoExpandWetMask)
            return;
        const auto& desc = Ripples.Desc();
        if (targetXZ.x >= desc.BoundsMinXZ.x && targetXZ.x <= desc.BoundsMaxXZ.x &&
            targetXZ.y >= desc.BoundsMinXZ.y && targetXZ.y <= desc.BoundsMaxXZ.y)
        {
            const float32 fx = (targetXZ.x - desc.BoundsMinXZ.x) / (desc.BoundsMaxXZ.x - desc.BoundsMinXZ.x);
            const float32 fz = (targetXZ.y - desc.BoundsMinXZ.y) / (desc.BoundsMaxXZ.y - desc.BoundsMinXZ.y);
            const uint32 cx = static_cast<uint32>(std::clamp(fx * static_cast<float32>(Ripples.Width()),
                                                             0.0f, static_cast<float32>(Ripples.Width() - 1u)));
            const uint32 cz = static_cast<uint32>(std::clamp(fz * static_cast<float32>(Ripples.Height()),
                                                             0.0f, static_cast<float32>(Ripples.Height() - 1u)));
            Ripples.SetWetCell(cx, cz, true);
        }
    }

    void StepDrySandRepose(const SurfaceDeformationConfig& cfg, float32 deltaSeconds)
    {
        if (deltaSeconds <= 0.0f)
            return;
        const float32 reposeRate = GetSurfaceStateProfile(SurfaceStateId::DrySand).ReposeRate;
        const float32 blend = Math::Clamp01(reposeRate * deltaSeconds);
        if (blend <= 0.0f)
            return;

        const uint32 res = cfg.Resolution;
        const float32 maxSlope = kDrySandReposeTan * Ground.GetTexelSize();
        const int64 ox = Ground.GetOriginTexelX();
        const int64 oz = Ground.GetOriginTexelZ();

        for (uint32 sz = 1u; sz + 1u < res; ++sz)
        {
            for (uint32 sx = 1u; sx + 1u < res; ++sx)
            {
                const int64 gx = ox + static_cast<int64>(sx);
                const int64 gz = oz + static_cast<int64>(sz);
                const uint32 maskIdx = PositiveMod(gz, res) * res + PositiveMod(gx, res);
                if (DrySandMaskGrid[maskIdx] == 0u)
                    continue;

                auto center = Ground.GetTexel(gx, gz);
                const float32 hC = center.TotalHeight();
                if (std::abs(hC) < 1e-4f)
                    continue;

                const int64 nx[4] = {gx - 1, gx + 1, gx, gx};
                const int64 nz[4] = {gz, gz, gz - 1, gz + 1};
                for (int k = 0; k < 4; ++k)
                {
                    auto nb = Ground.GetTexel(nx[k], nz[k]);
                    const float32 diff = hC - nb.TotalHeight();
                    if (std::abs(diff) <= maxSlope)
                        continue;
                    const float32 transfer = (diff - std::copysign(maxSlope, diff)) * 0.2f * blend;
                    center.Rim = std::max(0.0f, center.Rim - transfer * 0.5f);
                    center.Depth = std::min(0.0f, center.Depth - transfer * 0.5f);
                    nb.Rim = std::max(0.0f, nb.Rim + transfer * 0.5f);
                    nb.Depth = std::min(0.0f, nb.Depth + transfer * 0.5f);
                    Ground.SetTexel(nx[k], nz[k], nb);
                }
                Ground.SetTexel(gx, gz, center);
            }
        }
    }

    SurfaceWeatherInput ResolveInputAt(const SurfaceDeformationConfig& cfg,
                                       const SurfaceWeatherInput& baseWeather,
                                       const Vector2& worldXZ,
                                       bool hasOverride,
                                       const SurfaceWeatherInput& overrideWeather) const
    {
        SurfaceWeatherInput input = hasOverride ? overrideWeather
                                                : (BaseResolver ? BaseResolver(worldXZ, baseWeather) : baseWeather);
        const auto veg = Vegetation.Sample(worldXZ);
        const float32 wear = SampleGrassWear(cfg, worldXZ.x, worldXZ.y);
        input.TrampleWear01 = std::max({input.TrampleWear01, wear, veg.Strength * 0.85f});
        return input;
    }

    void UpdateCarryOverAndDeposits(const SurfaceDeformationConfig& cfg,
                                    SurfaceStateId state,
                                    const SurfaceStateProfile& profile,
                                    const Vector2& startXZ,
                                    const Vector2& endXZ,
                                    float32 halfWidth,
                                    float32 travelDist,
                                    SurfaceCarryOver& carry,
                                    bool& outDeposited)
    {
        outDeposited = false;
        if (IsCoatingSource(state))
        {
            carry.SourceState = state;
            carry.Coating01 = std::max(carry.Coating01, profile.CarryOverCoating);
            carry.Wetness01 = std::max(carry.Wetness01, profile.WaterFilm);
            carry.DecayDistanceMeters = cfg.DefaultCarryDecayMeters;
            return;
        }

        if (carry.Coating01 > 0.02f)
        {
            RecordCarryDeposit(cfg, startXZ, endXZ, halfWidth, carry);
            outDeposited = true;
            const float32 decayDist = std::max(carry.DecayDistanceMeters, 0.5f);
            const float32 decay = std::exp(-std::max(travelDist, 0.05f) / decayDist);
            carry.Coating01 *= decay;
            carry.Wetness01 *= decay;
            if (carry.Coating01 <= 0.01f)
                carry.Coating01 = 0.0f;
        }
    }

    void EmitContactSkid(const SurfaceDeformationConfig& cfg,
                         SurfaceStateId state,
                         const Vector3& startWorld,
                         const Vector3& endWorld,
                         float32 halfWidth,
                         float32 slip01,
                         float32 loadScale,
                         uint64 actorId,
                         const SurfaceCarryOver& preCarry,
                         bool carryDeposited,
                         bool& outSkidEmitted)
    {
        outSkidEmitted = false;
        const SurfaceSkidTint& tint = GetSurfaceSkidTint(state);
        const bool slipTriggered = slip01 >= tint.MinSlipThreshold && (tint.MinSlipThreshold > 0.0f || loadScale > 0.05f);
        if (!slipTriggered && !carryDeposited)
            return;

        SurfaceSkidMarkSegment seg{};
        seg.StartWorld = startWorld;
        seg.EndWorld = endWorld;
        seg.Normal = {0.0f, 1.0f, 0.0f};
        seg.Lateral = SafeLateralXZ(startWorld, endWorld);
        seg.HalfWidth = std::max(halfWidth, 0.05f);
        seg.Slip01 = Math::Clamp01(slip01);
        seg.Heat01 = state == SurfaceStateId::DryAsphalt ? Math::Clamp01((slip01 - 0.15f) * 1.3f) : 0.0f;
        seg.Wetness01 = Math::Clamp01(std::max(GetSurfaceStateProfile(state).WaterFilm,
                                               carryDeposited ? preCarry.Wetness01 : 0.0f));
        seg.CarryOver01 = carryDeposited ? preCarry.Coating01 : 0.0f;
        seg.Surface = state;
        seg.CarrySource = carryDeposited ? preCarry.SourceState : state;
        seg.ActorId = actorId;
        seg.LifetimeSeconds = cfg.SkidMarkLifetimeSeconds;

        if (carryDeposited && !slipTriggered)
        {
            const SurfaceSkidTint& carryTint = GetSurfaceSkidTint(preCarry.SourceState);
            seg.Color = carryTint.Color;
            seg.RidgeTint = carryTint.RidgeTint;
            seg.Opacity = carryTint.BaseOpacity * preCarry.Coating01 * Math::Clamp01(loadScale);
        }
        else
        {
            seg.Color = tint.Color;
            seg.RidgeTint = tint.RidgeTint;
            const float32 slipBoost = state == SurfaceStateId::DryAsphalt
                                          ? Math::Clamp01((slip01 - tint.MinSlipThreshold) * 1.4f + 0.25f)
                                          : Math::Clamp01(0.55f + 0.45f * slip01);
            seg.Opacity = tint.BaseOpacity * slipBoost * Math::Clamp01(loadScale);
        }

        if (seg.Opacity > 0.01f)
        {
            SkidMarks.Emit(seg);
            outSkidEmitted = true;
        }
    }

    uint32 EmitSurfaceFx(const SurfaceDeformationConfig& cfg,
                         SurfaceStateId state,
                         const Vector3& pos,
                         const Vector3& forwardDir,
                         float32 radius,
                         float32 speedMps,
                         float32 slip01,
                         float32 loadScale,
                         const SurfaceCarryOver& carry)
    {
        const SurfaceFxKind kind = ChooseFxKind(state, speedMps, slip01, carry);
        if (kind == SurfaceFxKind::None)
            return 0u;

        const SurfaceStateProfile& profile = GetSurfaceStateProfile(state);
        const SurfaceDustTint& dust = GetSurfaceDustTint(state);
        const float32 speedFactor = Math::Clamp01(speedMps / 14.0f);
        const float32 intensity =
            Math::Clamp01((0.25f * speedFactor + 0.55f * slip01 + 0.20f * std::min(1.0f, loadScale)) *
                          std::max(dust.EmissionScale, 0.35f));
        if (intensity <= 0.02f)
            return 0u;

        const float32 backSpeed = std::max(0.4f, 0.35f * speedMps + 1.4f * slip01);
        SurfaceFxEvent evt{};
        evt.Kind = kind;
        evt.Surface = state;
        evt.Position = pos;
        evt.Velocity = {-forwardDir.x * backSpeed, 0.45f + 0.25f * backSpeed, -forwardDir.z * backSpeed};
        evt.Tint = (carry.Coating01 > 0.25f && state == SurfaceStateId::DryAsphalt)
                       ? GetSurfaceDustTint(carry.SourceState).Color
                       : dust.Color;
        evt.EmissionScale = dust.EmissionScale;
        evt.Radius = std::max(0.08f, radius * (1.2f + 0.8f * slip01));
        evt.Intensity = intensity;
        evt.Wetness = Math::Clamp01(std::max(profile.WaterFilm, carry.Wetness01));
        evt.Slip = Math::Clamp01(slip01);
        PushFx(cfg, evt);
        return 1u;
    }
};

// ---------------------------------------------------------------------------
// SurfaceDeformationField lifecycle
// ---------------------------------------------------------------------------

SurfaceDeformationField::SurfaceDeformationField(const SurfaceDeformationConfig& config)
    : m_Config(SanitizeConfig(config)),
      m_Impl(std::make_unique<Impl>(m_Config))
{
}

SurfaceDeformationField::~SurfaceDeformationField() = default;
SurfaceDeformationField::SurfaceDeformationField(SurfaceDeformationField&&) noexcept = default;
SurfaceDeformationField& SurfaceDeformationField::operator=(SurfaceDeformationField&&) noexcept = default;

void SurfaceDeformationField::Reset(const Mathematics::Vector2& focusXZ)
{
    m_Impl->FocusXZ = focusXZ;
    m_Impl->Ground.Reset(focusXZ);
    m_Impl->Vegetation.Reset(focusXZ);
    m_Impl->Ripples.Configure(MakeRippleDesc(m_Config, focusXZ));
    m_Impl->ActiveSnow().Clear();
    m_Impl->ActiveSnow().RecenterSnapped(focusXZ);
    m_Impl->SkidMarks.Clear();
    std::fill(m_Impl->GrassWearGrid.begin(), m_Impl->GrassWearGrid.end(), 0.0f);
    std::fill(m_Impl->DrySandMaskGrid.begin(), m_Impl->DrySandMaskGrid.end(), 0u);
    m_Impl->CarryDeposits.clear();
    m_Impl->CarryWriteIndex = 0u;
    m_Impl->FxEvents.clear();
    m_Impl->WeatherStamps.clear();
    m_Impl->ActorCarry.Clear();
    m_Impl->StateContactCounts.fill(0u);
    ++m_Impl->Revision;
}

void SurfaceDeformationField::SetFocus(const Mathematics::Vector2& focusXZ)
{
    m_Impl->FocusXZ = focusXZ;
    m_Impl->Ground.UpdateFocus(focusXZ);
    m_Impl->Vegetation.UpdateFocus(focusXZ);
    m_Impl->ActiveSnow().RecenterSnapped(focusXZ);

    const float32 cell = m_Config.WorldExtentMeters / static_cast<float32>(m_Config.Resolution);
    const float32 half = m_Config.WorldExtentMeters * 0.5f;
    const float32 snapX = std::round(focusXZ.x / cell) * cell;
    const float32 snapZ = std::round(focusXZ.y / cell) * cell;
    Ocean::WaterRipplePoolDesc next = m_Impl->Ripples.Desc();
    next.BoundsMinXZ = {snapX - half, snapZ - half};
    next.BoundsMaxXZ = {snapX + half, snapZ + half};
    if (!m_Impl->Ripples.ScrollRainDomain(next))
        m_Impl->Ripples.Configure(next);
}

void SurfaceDeformationField::SetWeather(const SurfaceWeatherInput& weather)
{
    m_Weather = weather;
}

void SurfaceDeformationField::SetWeather(const Components::WeatherManager& weather,
                                         SurfaceStateId baseSurface,
                                         float32 snowDepthMeters)
{
    m_Weather = MakeSurfaceWeatherInput(weather, baseSurface, snowDepthMeters);
}

void SurfaceDeformationField::SetBaseResolver(SurfaceBaseResolverFn resolver)
{
    m_Impl->BaseResolver = std::move(resolver);
}

void SurfaceDeformationField::SetExternalSnowTrackField(SnowTrackField* externalField)
{
    m_Impl->ExternalSnow = externalField;
}

// ---------------------------------------------------------------------------
// Unified contact stamping
// ---------------------------------------------------------------------------

SurfaceContactResult SurfaceDeformationField::StampWheel(const SurfaceWheelContact& contact,
                                                         SurfaceCarryOver* carryOver)
{
    SurfaceContactResult result{};
    const Vector2 startXZ{contact.StartWorld.x, contact.StartWorld.z};
    const Vector2 endXZ{contact.EndWorld.x, contact.EndWorld.z};
    const Vector2 midXZ = (startXZ + endXZ) * 0.5f;
    const float32 segLen = (endXZ - startXZ).Length();
    const Vector3 fwd = segLen > kMinSegmentEpsilon
                            ? Vector3{(endXZ.x - startXZ.x) / segLen, 0.0f, (endXZ.y - startXZ.y) / segLen}
                            : Vector3{0.0f, 0.0f, 1.0f};

    const SurfaceWeatherInput input =
        m_Impl->ResolveInputAt(m_Config, m_Weather, midXZ, contact.HasWeatherOverride, contact.WeatherOverride);
    const SurfaceStateId state = ResolveSurfaceState(input);
    const SurfaceStateProfile& profile = GetSurfaceStateProfile(state);

    result.ResolvedState = state;
    result.Friction = profile.BaseFriction;
    result.RollingDrag = profile.RollingDrag;
    ++m_Impl->StateContactCounts[ClampStateIndex(state)];

    SurfaceCarryOver localCarry{};
    SurfaceCarryOver* activeCarry = carryOver ? carryOver
                                              : (contact.ActorId != 0u ? &m_Impl->ActorCarry.GetOrInsert(contact.ActorId)
                                                                       : &localCarry);
    const SurfaceCarryOver preCarry = *activeCarry;
    const float32 load = std::max(0.05f, contact.LoadScale);
    const float32 slip = Math::Clamp01(contact.Slip01);

    if (IsDeformableGroundState(state) && profile.MaxSinkDepth > 0.0f)
    {
        TerrainECS::WheelTrackStamp stamp{};
        stamp.StartWorldXZ = startXZ;
        stamp.EndWorldXZ = endXZ;
        stamp.HalfWidth = std::max(0.05f, contact.HalfWidth) * (1.0f + 0.30f * slip);
        stamp.Depth = profile.MaxSinkDepth * load * (1.0f + 0.35f * slip);
        stamp.RimScale = profile.RimScale;
        stamp.RimWidth = profile.RimWidth;
        stamp.Compaction = profile.CompactionGain;
        stamp.TreadAmplitude = profile.TreadAmplitude * (1.0f - 0.85f * slip);
        stamp.TreadFrequency = profile.TreadFrequency;
        stamp.RecoveryRate = profile.RecoveryRate;
        stamp.Additive = profile.AdditiveDeepening;
        const auto sr = m_Impl->Ground.StampWheelTrack(stamp);
        result.GroundStamped = sr.Applied;
        result.AppliedDepth = stamp.Depth;
        m_Impl->SetDrySandMaskBox(m_Config, startXZ, endXZ, stamp.HalfWidth + stamp.RimWidth + 0.5f,
                                  state == SurfaceStateId::DrySand);
    }

    if (state == SurfaceStateId::Snow || input.SnowDepthMeters >= 0.04f)
    {
        m_Impl->RecenterIfNeeded(m_Config, midXZ);
        const float32 snowHeight = std::max(0.10f, input.SnowDepthMeters);
        m_Impl->ActiveSnow().PressSphere(contact.StartWorld, contact.EndWorld,
                                         std::max(0.06f, contact.HalfWidth * 1.15f), snowHeight);
        result.SnowStamped = true;
        result.AppliedDepth = std::max(result.AppliedDepth, snowHeight * 0.65f);
    }

    if (IsWaterSurfaceState(state) || (state == SurfaceStateId::Mud && input.HollowDepth01 >= 0.35f))
    {
        m_Impl->EnsureRippleDomain(m_Config, midXZ);
        const float32 splashStrength = std::clamp(0.08f * load + 0.02f * contact.SpeedMps, 0.04f, 0.25f);
        result.RippleDisturbed = m_Impl->Ripples.AddFootstepTrail(startXZ.x, startXZ.y, endXZ.x, endXZ.y,
                                                                  std::max(0.18f, contact.HalfWidth * 2.0f),
                                                                  splashStrength);
        m_Impl->WeatherStamps.push_back(
            Renderer::MakeWeatherTrailStamp(midXZ, std::max(0.15f, contact.HalfWidth * 1.5f),
                                            splashStrength, 0.35f * splashStrength, 0.25f * slip));
        if (contact.SpeedMps > 2.0f)
        {
            m_Impl->WeatherStamps.push_back(
                Renderer::MakeWeatherRippleStamp(endXZ, std::max(0.20f, contact.HalfWidth * 2.2f),
                                                 splashStrength * 1.4f, splashStrength * 0.5f, 0.3f));
        }
    }

    if (state == SurfaceStateId::GrassFoliage)
    {
        TerrainECS::VegetationBodyPartingStamp veg{};
        veg.StartWorldXZ = startXZ;
        veg.EndWorldXZ = endXZ;
        veg.Radius = std::max(0.18f, contact.HalfWidth * 2.2f);
        veg.Strength = Math::Clamp01(0.65f * load + 0.25f * slip);
        veg.LeanAmount = 0.92f;
        veg.PaleAmount = Math::Clamp01(0.30f + 0.45f * slip);
        const auto vr = m_Impl->Vegetation.StampBodyParting(veg);
        result.GrassStamped = vr.Applied;
        m_Impl->AccumulateGrassWear(m_Config, midXZ.x, midXZ.y, 0.30f * load);
    }

    m_Impl->UpdateCarryOverAndDeposits(m_Config, state, profile, startXZ, endXZ, contact.HalfWidth, segLen,
                                       *activeCarry, result.CarryOverDeposited);
    result.CarryOver = *activeCarry;

    m_Impl->EmitContactSkid(m_Config, state, contact.StartWorld, contact.EndWorld, contact.HalfWidth, slip, load,
                            contact.ActorId, preCarry, result.CarryOverDeposited, result.SkidEmitted);
    result.FxEmittedCount = m_Impl->EmitSurfaceFx(m_Config, state, contact.EndWorld, fwd, contact.HalfWidth,
                                                  contact.SpeedMps, slip, load, preCarry);
    ++m_Impl->Revision;
    return result;
}

SurfaceContactResult SurfaceDeformationField::StampFootprint(const SurfaceFootprintContact& contact,
                                                             SurfaceCarryOver* carryOver)
{
    SurfaceContactResult result{};
    const Vector2 centerXZ{contact.CenterWorld.x, contact.CenterWorld.z};
    const SurfaceWeatherInput input =
        m_Impl->ResolveInputAt(m_Config, m_Weather, centerXZ, contact.HasWeatherOverride, contact.WeatherOverride);
    const SurfaceStateId state = ResolveSurfaceState(input);
    const SurfaceStateProfile& profile = GetSurfaceStateProfile(state);

    result.ResolvedState = state;
    result.Friction = profile.BaseFriction;
    result.RollingDrag = profile.RollingDrag;
    ++m_Impl->StateContactCounts[ClampStateIndex(state)];

    SurfaceCarryOver localCarry{};
    SurfaceCarryOver* activeCarry = carryOver ? carryOver
                                              : (contact.ActorId != 0u ? &m_Impl->ActorCarry.GetOrInsert(contact.ActorId)
                                                                       : &localCarry);
    const SurfaceCarryOver preCarry = *activeCarry;
    const float32 load = std::max(0.05f, contact.LoadScale);

    if (IsDeformableGroundState(state) && profile.MaxSinkDepth > 0.0f)
    {
        TerrainECS::FootprintStamp stamp{};
        stamp.CenterWorldXZ = centerXZ;
        stamp.YawRadians = contact.YawRadians;
        stamp.HalfWidth = std::max(0.06f, contact.HalfWidth);
        stamp.HalfLength = std::max(0.08f, contact.HalfLength);
        stamp.Depth = profile.MaxSinkDepth * 0.85f * load;
        stamp.RimScale = profile.RimScale;
        stamp.RimWidth = profile.RimWidth;
        stamp.Compaction = profile.CompactionGain;
        stamp.RecoveryRate = profile.RecoveryRate;
        stamp.Additive = profile.AdditiveDeepening;
        const auto sr = m_Impl->Ground.StampFootprint(stamp);
        result.GroundStamped = sr.Applied;
        result.AppliedDepth = stamp.Depth;
        m_Impl->SetDrySandMaskBox(m_Config, centerXZ, centerXZ,
                                  std::max(stamp.HalfWidth, stamp.HalfLength) + stamp.RimWidth + 0.5f,
                                  state == SurfaceStateId::DrySand);
    }

    if (state == SurfaceStateId::Snow || input.SnowDepthMeters >= 0.04f)
    {
        m_Impl->RecenterIfNeeded(m_Config, centerXZ);
        const float32 snowHeight = std::max(0.10f, input.SnowDepthMeters);
        m_Impl->ActiveSnow().PressBoot(contact.CenterWorld, contact.CenterWorld.y, contact.YawRadians,
                                       contact.LeftFoot, snowHeight);
        result.SnowStamped = true;
        result.AppliedDepth = std::max(result.AppliedDepth, snowHeight * 0.55f);
    }

    if (IsWaterSurfaceState(state))
    {
        m_Impl->EnsureRippleDomain(m_Config, centerXZ);
        const float32 strength = std::clamp(0.06f * load + 0.015f * contact.SpeedMps, 0.03f, 0.22f);
        result.RippleDisturbed =
            m_Impl->Ripples.AddSplashWorld(centerXZ.x, centerXZ.y, std::max(0.16f, contact.HalfLength * 1.4f),
                                           strength);
        m_Impl->WeatherStamps.push_back(
            Renderer::MakeWeatherRippleStamp(centerXZ, std::max(0.18f, contact.HalfLength * 1.5f),
                                             strength, strength * 0.4f, 0.15f));
    }

    if (state == SurfaceStateId::GrassFoliage)
    {
        TerrainECS::VegetationFootstepStamp veg{};
        veg.CenterWorldXZ = centerXZ;
        veg.Radius = std::max(0.16f, contact.HalfLength * 1.6f);
        veg.Strength = Math::Clamp01(0.75f * load);
        veg.LeanAmount = 0.88f;
        veg.PaleAmount = 0.35f;
        veg.TravelDirectionXZ = {std::sin(contact.YawRadians), std::cos(contact.YawRadians)};
        veg.TravelDirectionBias = 0.4f;
        const auto vr = m_Impl->Vegetation.StampFootstep(veg);
        result.GrassStamped = vr.Applied;
        m_Impl->AccumulateGrassWear(m_Config, centerXZ.x, centerXZ.y, 0.26f * load);
    }

    const Vector2 endXZ = centerXZ + Vector2{std::sin(contact.YawRadians), std::cos(contact.YawRadians)} *
                                         std::max(0.05f, contact.HalfLength * 0.8f);
    m_Impl->UpdateCarryOverAndDeposits(m_Config, state, profile, centerXZ, endXZ, contact.HalfWidth,
                                       std::max(0.35f, contact.HalfLength * 2.0f), *activeCarry,
                                       result.CarryOverDeposited);
    result.CarryOver = *activeCarry;

    const Vector3 fwd{std::sin(contact.YawRadians), 0.0f, std::cos(contact.YawRadians)};
    result.FxEmittedCount = m_Impl->EmitSurfaceFx(m_Config, state, contact.CenterWorld, fwd, contact.HalfLength,
                                                  contact.SpeedMps, 0.2f, load, preCarry);
    ++m_Impl->Revision;
    return result;
}

SurfaceContactResult SurfaceDeformationField::StampSphere(const SurfaceSphereContact& contact,
                                                          SurfaceCarryOver* carryOver)
{
    SurfaceContactResult result{};
    const Vector2 startXZ{contact.StartWorld.x, contact.StartWorld.z};
    const Vector2 endXZ{contact.EndWorld.x, contact.EndWorld.z};
    const Vector2 midXZ = (startXZ + endXZ) * 0.5f;
    const float32 segLen = (endXZ - startXZ).Length();
    const Vector3 fwd = segLen > kMinSegmentEpsilon
                            ? Vector3{(endXZ.x - startXZ.x) / segLen, 0.0f, (endXZ.y - startXZ.y) / segLen}
                            : Vector3{0.0f, 0.0f, 1.0f};

    const SurfaceWeatherInput input =
        m_Impl->ResolveInputAt(m_Config, m_Weather, midXZ, contact.HasWeatherOverride, contact.WeatherOverride);
    const SurfaceStateId state = ResolveSurfaceState(input);
    const SurfaceStateProfile& profile = GetSurfaceStateProfile(state);

    result.ResolvedState = state;
    result.Friction = profile.BaseFriction;
    result.RollingDrag = profile.RollingDrag;
    ++m_Impl->StateContactCounts[ClampStateIndex(state)];

    SurfaceCarryOver localCarry{};
    SurfaceCarryOver* activeCarry = carryOver ? carryOver
                                              : (contact.ActorId != 0u ? &m_Impl->ActorCarry.GetOrInsert(contact.ActorId)
                                                                       : &localCarry);
    const SurfaceCarryOver preCarry = *activeCarry;
    const float32 load = std::max(0.05f, contact.LoadScale);
    const float32 slip = Math::Clamp01(contact.Slip01);
    const float32 radius = std::max(0.05f, contact.Radius);

    if (IsDeformableGroundState(state) && profile.MaxSinkDepth > 0.0f)
    {
        TerrainECS::SphereDragStamp stamp{};
        stamp.StartWorldXZ = startXZ;
        stamp.EndWorldXZ = endXZ;
        stamp.Radius = radius;
        stamp.PenetrationDepth = std::min(radius, std::max(0.01f, contact.PenetrationDepth * load));
        stamp.RimScale = profile.RimScale;
        stamp.RimWidth = profile.RimWidth;
        stamp.Compaction = profile.CompactionGain;
        stamp.RecoveryRate = profile.RecoveryRate;
        stamp.Additive = profile.AdditiveDeepening;
        const auto sr = m_Impl->Ground.StampSphereDrag(stamp);
        result.GroundStamped = sr.Applied;
        result.AppliedDepth = stamp.PenetrationDepth;
        m_Impl->SetDrySandMaskBox(m_Config, startXZ, endXZ, radius + stamp.RimWidth + 0.5f,
                                  state == SurfaceStateId::DrySand);
    }

    if (state == SurfaceStateId::Snow || input.SnowDepthMeters >= 0.04f)
    {
        m_Impl->RecenterIfNeeded(m_Config, midXZ);
        const float32 snowHeight = std::max(0.10f, input.SnowDepthMeters);
        m_Impl->ActiveSnow().PressSphere(contact.StartWorld, contact.EndWorld, radius, snowHeight);
        result.SnowStamped = true;
        result.AppliedDepth = std::max(result.AppliedDepth, snowHeight * 0.65f);
    }

    if (IsWaterSurfaceState(state))
    {
        m_Impl->EnsureRippleDomain(m_Config, midXZ);
        const float32 strength = std::clamp(0.10f * load + 0.02f * contact.SpeedMps, 0.05f, 0.25f);
        result.RippleDisturbed =
            m_Impl->Ripples.AddFootstepTrail(startXZ.x, startXZ.y, endXZ.x, endXZ.y, radius * 1.25f, strength);
        m_Impl->WeatherStamps.push_back(
            Renderer::MakeWeatherFoamStamp(endXZ, radius * 1.3f, 0.35f, strength));
    }

    if (state == SurfaceStateId::GrassFoliage)
    {
        TerrainECS::VegetationBodyPartingStamp veg{};
        veg.StartWorldXZ = startXZ;
        veg.EndWorldXZ = endXZ;
        veg.Radius = radius;
        veg.Strength = Math::Clamp01(0.8f * load);
        veg.LeanAmount = 0.95f;
        veg.PaleAmount = 0.4f;
        const auto vr = m_Impl->Vegetation.StampBodyParting(veg);
        result.GrassStamped = vr.Applied;
        m_Impl->AccumulateGrassWear(m_Config, midXZ.x, midXZ.y, 0.32f * load);
    }

    m_Impl->UpdateCarryOverAndDeposits(m_Config, state, profile, startXZ, endXZ, radius, segLen,
                                       *activeCarry, result.CarryOverDeposited);
    result.CarryOver = *activeCarry;

    m_Impl->EmitContactSkid(m_Config, state, contact.StartWorld, contact.EndWorld, radius * 0.7f, slip, load,
                            contact.ActorId, preCarry, result.CarryOverDeposited, result.SkidEmitted);
    result.FxEmittedCount = m_Impl->EmitSurfaceFx(m_Config, state, contact.EndWorld, fwd, radius,
                                                  contact.SpeedMps, slip, load, preCarry);
    ++m_Impl->Revision;
    return result;
}

// ---------------------------------------------------------------------------
// Simulation step & queries
// ---------------------------------------------------------------------------

void SurfaceDeformationField::Step(float32 deltaSeconds)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;

    m_Impl->Ground.StepRecovery(deltaSeconds);
    m_Impl->StepDrySandRepose(m_Config, deltaSeconds);
    m_Impl->Vegetation.StepRecovery(deltaSeconds);
    m_Impl->Ripples.Step(deltaSeconds);

    SnowTrackField& snow = m_Impl->ActiveSnow();
    if (snow.HasMarked())
    {
        const float32 snowHeight = std::max(0.10f, m_Weather.SnowDepthMeters);
        snow.StepSlump(1u, snowHeight);
        if (m_Weather.Snow01 > 0.01f)
            snow.StepBury(0.015f * m_Weather.Snow01 * deltaSeconds, m_Weather.WindDirection);
    }

    m_Impl->SkidMarks.Step(deltaSeconds, m_Weather.Rain01, m_Weather.Snow01, m_Weather.SnowDepthMeters);

    const float32 rainWash = 0.25f * Math::Clamp01(m_Weather.Rain01);
    const float32 snowBury = 0.20f * Math::Clamp01(m_Weather.Snow01);
    for (auto& dep : m_Impl->CarryDeposits)
    {
        if (dep.Coating01 <= 0.001f)
            continue;
        dep.AgeSeconds += deltaSeconds;
        if (dep.AgeSeconds >= dep.LifetimeSeconds)
        {
            dep.Coating01 = 0.0f;
            dep.Wetness01 = 0.0f;
            continue;
        }
        const float32 decay = std::exp(-(rainWash + snowBury) * deltaSeconds);
        const float32 ageFade = 1.0f - Math::Clamp01(dep.AgeSeconds / dep.LifetimeSeconds);
        dep.Coating01 = std::min(dep.Coating01 * decay, ageFade);
        dep.Wetness01 *= decay;
    }

    ++m_Impl->Revision;
}

SurfaceSampleResult SurfaceDeformationField::SampleWorld(float32 worldX, float32 worldZ) const
{
    SurfaceSampleResult out{};
    const Vector2 worldXZ{worldX, worldZ};
    const SurfaceWeatherInput input = m_Impl->ResolveInputAt(m_Config, m_Weather, worldXZ, false, {});
    out.State = ResolveSurfaceState(input);
    const SurfaceStateProfile& profile = GetSurfaceStateProfile(out.State);
    out.Friction = profile.BaseFriction;
    out.RollingDrag = profile.RollingDrag;

    const auto ground = m_Impl->Ground.Sample(worldXZ);
    out.GroundDepth = ground.Depth;
    out.GroundRim = ground.Rim;
    out.GroundHeight = ground.Height;
    out.GroundCompaction = ground.Compaction;
    out.Normal = ground.Normal;

    const SnowTrackCell snow = m_Impl->ActiveSnow().SampleWorld(worldX, worldZ);
    out.SnowHeightDelta = snow.HeightDelta;
    out.SnowCompaction = snow.Compaction;

    out.RippleHeight = m_Impl->Ripples.SampleHeightWorld(worldX, worldZ);
    if (std::abs(out.RippleHeight) > 1e-5f)
        out.Normal = m_Impl->Ripples.SampleNormalWorld(worldX, worldZ);

    const auto veg = m_Impl->Vegetation.Sample(worldXZ);
    out.GrassTrampleStrength = veg.Strength;
    out.GrassWear01 = input.TrampleWear01;

    const SurfaceCarryOver carry = QueryCarryOverAt(worldX, worldZ);
    out.CarryOverCoating01 = carry.Coating01;
    out.CarryOverWetness01 = carry.Wetness01;
    out.CarryOverSourceState = carry.SourceState;
    return out;
}

SurfaceCarryOver SurfaceDeformationField::QueryCarryOverAt(float32 worldX, float32 worldZ) const
{
    SurfaceCarryOver best{};
    const Vector2 pt{worldX, worldZ};
    for (const auto& dep : m_Impl->CarryDeposits)
    {
        if (dep.Coating01 <= best.Coating01)
            continue;
        const float32 distSq = PointToSegmentDistanceSq2D(pt, dep.StartXZ, dep.EndXZ);
        const float32 r = dep.HalfWidth * 1.5f;
        if (distSq <= r * r)
        {
            best.SourceState = dep.SourceState;
            best.Coating01 = dep.Coating01;
            best.Wetness01 = dep.Wetness01;
            best.DecayDistanceMeters = m_Config.DefaultCarryDecayMeters;
        }
    }
    return best;
}

SurfaceCarryOver SurfaceDeformationField::GetActorCarryOver(uint64 actorId) const
{
    if (const auto* found = m_Impl->ActorCarry.Find(actorId))
        return *found;
    return {};
}

void SurfaceDeformationField::ClearActorCarryOver(uint64 actorId)
{
    m_Impl->ActorCarry.Erase(actorId);
}

uint32 SurfaceDeformationField::DrainFxEvents(std::vector<SurfaceFxEvent>& outEvents)
{
    outEvents.swap(m_Impl->FxEvents);
    m_Impl->FxEvents.clear();
    return static_cast<uint32>(outEvents.size());
}

uint32 SurfaceDeformationField::DrainFxEvents(std::span<SurfaceFxEvent> outEvents)
{
    const uint32 count = static_cast<uint32>(std::min(outEvents.size(), m_Impl->FxEvents.size()));
    for (uint32 i = 0u; i < count; ++i)
        outEvents[i] = m_Impl->FxEvents[i];
    if (count > 0u)
        m_Impl->FxEvents.erase(m_Impl->FxEvents.begin(), m_Impl->FxEvents.begin() + count);
    return count;
}

uint32 SurfaceDeformationField::DrainWeatherContactStamps(std::vector<Renderer::WeatherContactStampGPU>& outStamps)
{
    outStamps.swap(m_Impl->WeatherStamps);
    m_Impl->WeatherStamps.clear();
    return static_cast<uint32>(outStamps.size());
}

SurfaceSkidMarkPool& SurfaceDeformationField::GetSkidMarksMutable()
{
    return m_Impl->SkidMarks;
}

const SurfaceSkidMarkPool& SurfaceDeformationField::GetSkidMarks() const
{
    return m_Impl->SkidMarks;
}

TerrainECS::GroundDeformationBuffer& SurfaceDeformationField::GetGroundBufferMutable()
{
    return m_Impl->Ground;
}

const TerrainECS::GroundDeformationBuffer& SurfaceDeformationField::GetGroundBuffer() const
{
    return m_Impl->Ground;
}

TerrainECS::TrampledVegetationTrails& SurfaceDeformationField::GetVegetationTrailsMutable()
{
    return m_Impl->Vegetation;
}

const TerrainECS::TrampledVegetationTrails& SurfaceDeformationField::GetVegetationTrails() const
{
    return m_Impl->Vegetation;
}

Ocean::WaterRippleSimulation& SurfaceDeformationField::GetWaterRipplesMutable()
{
    return m_Impl->Ripples;
}

const Ocean::WaterRippleSimulation& SurfaceDeformationField::GetWaterRipples() const
{
    return m_Impl->Ripples;
}

SnowTrackField& SurfaceDeformationField::GetSnowTrackFieldMutable()
{
    return m_Impl->ActiveSnow();
}

const SnowTrackField& SurfaceDeformationField::GetSnowTrackField() const
{
    return m_Impl->ActiveSnow();
}

SurfaceDeformationSnapshot SurfaceDeformationField::GetSnapshot() const
{
    SurfaceDeformationSnapshot snap{};
    snap.Revision = m_Impl->Revision;
    snap.FocusXZ = m_Impl->FocusXZ;
    snap.GroundResolution = m_Impl->Ground.GetResolution();
    snap.WorldExtentMeters = m_Config.WorldExtentMeters;
    snap.SnowResolution = m_Impl->ActiveSnow().GetResolution();
    snap.SnowWorldSizeMeters = m_Impl->ActiveSnow().GetWorldSize();
    snap.RipplePeakAmplitude = m_Impl->Ripples.PeakAmplitude();
    snap.ActiveSkidMarkCount = m_Impl->SkidMarks.GetActiveCount();
    uint32 activeCarry = 0u;
    for (const auto& dep : m_Impl->CarryDeposits)
    {
        if (dep.Coating01 > 0.001f)
            ++activeCarry;
    }
    snap.ActiveCarryDepositCount = activeCarry;
    snap.PendingFxEventCount = static_cast<uint32>(m_Impl->FxEvents.size());
    snap.DefaultResolvedState = ResolveSurfaceState(m_Weather);
    snap.StateContactCounts = m_Impl->StateContactCounts;
    return snap;
}

} // namespace GameEngine::Engine
