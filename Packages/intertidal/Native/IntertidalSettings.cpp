// Ported from jeantimex/Intertidal web/src/settings.ts and web/src/sim/sim.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalSettings.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Intertidal
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegreeToRad = kPi / 180.0f;

constexpr float kDefaultLightHeightDeg = 51.3f;
constexpr std::array<float, 3> kScatterDefault{0.03f, 0.31f, 0.335f};
constexpr std::array<float, 3> kAbsorbDefault{17.0f, 7.0f, 6.2f};
constexpr std::array<float, 3> kSunColor{4.95f, 4.75f, 4.4f};
constexpr std::array<float, 3> kAirAbsorption{0.045f, 0.105f, 0.21f};
constexpr std::array<float, 3> kNightSky{0.3f, 0.34f, 0.46f};
constexpr std::array<float, 3> kDuskShift{0.1f, -0.04f, -0.12f};
constexpr std::array<float, 3> kDuskGlow{1.5f, 0.62f, 0.22f};

constexpr float kSunriseDeg = -110.0f;
constexpr float kSunsetDeg = 110.0f;
constexpr float kNoonHeightDeg = 55.0f;

constexpr std::array<IntertidalQualitySpec, 5> kQualitySpecs{{
    {"lite", 0.02f, 1.0f / 60.0f, 0.45e6f, 0.4e6f, 18u, 0.01f},
    {"low", 0.016f, 1.0f / 120.0f, 0.8e6f, 0.7e6f, 22u, 0.0075f},
    {"medium", 0.012f, 1.0f / 120.0f, 1.9e6f, 1.4e6f, 28u, 0.005f},
    {"high", 0.0095f, 1.0f / 240.0f, 3.7e6f, 2.0e6f, 36u, 0.005f},
    {"ultra", 0.008f, 1.0f / 240.0f, 6.0e6f, 2.6e6f, 44u, 0.005f},
}};

float SmoothstepRamp(float low, float high, float value) noexcept
{
    const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float ChannelToLinear(float srgb) noexcept
{
    const float c = std::clamp(srgb, 0.0f, 1.0f);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

std::array<float, 3> ColorRatio(const Mathematics::Vector3& srgb,
                                const Mathematics::Vector3& defaultSrgb) noexcept
{
    const Mathematics::Vector3 picked = SrgbToLinear(srgb);
    const Mathematics::Vector3 usual = SrgbToLinear(defaultSrgb);
    return {
        picked.x / std::max(usual.x, 1e-6f),
        picked.y / std::max(usual.y, 1e-6f),
        picked.z / std::max(usual.z, 1e-6f),
    };
}

// Kasten and Young 1989 air mass approximation; height in degrees.
float AirMass(float heightDeg) noexcept
{
    const float elev = std::max(heightDeg, 0.0f);
    return 1.0f / (std::sin(elev * kDegreeToRad) +
                   0.50572f * std::pow(elev + 6.07995f, -1.6364f));
}

float SceneBrightness(float heightDeg) noexcept
{
    return 0.45f * SmoothstepRamp(-6.0f, 32.0f, heightDeg) +
           0.55f * SmoothstepRamp(0.0f, 5.0f, heightDeg) *
               std::exp(-0.105f * AirMass(heightDeg)) *
               std::sin(std::max(heightDeg, 0.0f) * kDegreeToRad);
}

} // namespace

const IntertidalQualitySpec& GetQualitySpec(IntertidalQuality quality) noexcept
{
    const auto idx = static_cast<std::size_t>(quality);
    return kQualitySpecs[std::min(idx, kQualitySpecs.size() - 1u)];
}

const char* ModeName(IntertidalMode mode) noexcept
{
    switch (mode)
    {
    case IntertidalMode::SceneIntersection: return "Scene Intersection";
    case IntertidalMode::BasaltCove: return "Basalt Cove";
    case IntertidalMode::WholeOcean: return "Whole Ocean";
    }
    return "Scene Intersection";
}

const char* SolverName(IntertidalSolver solver) noexcept
{
    switch (solver)
    {
    case IntertidalSolver::Adaptive:
        return "adaptive";
    case IntertidalSolver::Apic:
        return "apic";
    case IntertidalSolver::Sph:
        return "sph";
    }
    return "adaptive";
}

const char* ViewModeName(IntertidalViewMode mode) noexcept
{
    switch (mode)
    {
    case IntertidalViewMode::Beauty:
        return "Beauty";
    case IntertidalViewMode::Clay:
        return "Clay";
    case IntertidalViewMode::Particles:
        return "Particles";
    case IntertidalViewMode::Wetness:
        return "Wetness";
    case IntertidalViewMode::Mesh:
        return "Mesh";
    }
    return "Beauty";
}

float WaveGainForSolver(IntertidalSolver solver) noexcept
{
    switch (solver)
    {
    case IntertidalSolver::Adaptive:
        return 1.45f;
    case IntertidalSolver::Apic:
        return 1.25f;
    case IntertidalSolver::Sph:
        return 1.6f;
    }
    return 1.45f;
}

float FoamLifeForSolver(IntertidalSolver solver) noexcept
{
    return (solver == IntertidalSolver::Sph) ? 0.5f : 1.0f;
}

Mathematics::Vector3 SrgbToLinear(const Mathematics::Vector3& srgb) noexcept
{
    return {ChannelToLinear(srgb.x), ChannelToLinear(srgb.y), ChannelToLinear(srgb.z)};
}

std::array<float, 16> BuildLookBlock(const IntertidalSettings& settings) noexcept
{
    const IntertidalSettings defaults{};
    const auto picked = ColorRatio(settings.WaterColor, defaults.WaterColor);
    const float mean = std::max((picked[0] + picked[1] + picked[2]) / 3.0f, 1e-3f);
    const float clarity = std::max(settings.WaterClarity, 1e-3f);

    std::array<float, 3> absorb{};
    std::array<float, 3> scatter{};
    std::array<float, 3> paleTint{};
    for (std::size_t i = 0; i < 3; ++i)
    {
        const float shift = std::clamp(std::pow(std::max(picked[i] / mean, 1e-3f), -0.5f), 0.4f, 2.5f);
        absorb[i] = (kAbsorbDefault[i] * shift) / clarity;
        scatter[i] = kScatterDefault[i] * picked[i] * (absorb[i] / kAbsorbDefault[i]);
        paleTint[i] = std::clamp(((5.0f * kScatterDefault[i] * 0.75f) / kAbsorbDefault[i]) * (picked[i] - 1.0f),
                                 -0.3f, 0.35f);
    }

    const auto foamTint = ColorRatio(settings.FoamColor, defaults.FoamColor);
    return {
        scatter[0], scatter[1], scatter[2], settings.WaterRipples,
        absorb[0], absorb[1], absorb[2], settings.WaterReflections,
        foamTint[0], foamTint[1], foamTint[2], settings.FoamCoverage,
        paleTint[0], paleTint[1], paleTint[2], settings.BubblesBrightness,
    };
}

std::array<float, 20> BuildLightBlock(const IntertidalSettings& settings) noexcept
{
    float sunDirX = 0.0f;
    float sunDirY = 0.0f;
    float sunDirZ = 0.0f;
    float heightDeg = settings.LightHeightDeg;
    float heightRad = heightDeg * kDegreeToRad;
    float sunGain = settings.LightSun;
    float skyGain = settings.LightSky;
    std::array<float, 3> sunTint{1.0f, 1.0f, 1.0f};
    std::array<float, 3> skyTint{1.0f, 1.0f, 1.0f};

    if (settings.UseSceneLighting)
    {
        const Mathematics::Vector3 sunDir =
            settings.SceneSunDirectionZUp.NormalizeOr({0.0f, 0.625f, 0.780f});
        sunDirX = sunDir.x;
        sunDirY = sunDir.y;
        sunDirZ = sunDir.z;
        heightRad = std::asin(std::clamp(sunDir.z, -1.0f, 1.0f));
        heightDeg = heightRad / kDegreeToRad;
        sunGain = std::max(0.0f, settings.SceneSunScale) * settings.LightSun;
        skyGain = std::max(0.0f, settings.SceneSkyScale) * settings.LightSky;
        sunTint = {
            std::max(0.0f, settings.SceneSunTint.x),
            std::max(0.0f, settings.SceneSunTint.y),
            std::max(0.0f, settings.SceneSunTint.z),
        };
        skyTint = {
            std::max(0.0f, settings.SceneSkyTint.x),
            std::max(0.0f, settings.SceneSkyTint.y),
            std::max(0.0f, settings.SceneSkyTint.z),
        };
    }
    else
    {
        const float azimuthRad = settings.LightDirectionDeg * kDegreeToRad;
        const float level = std::cos(heightRad);
        sunDirX = std::sin(azimuthRad) * level;
        sunDirY = std::cos(azimuthRad) * level;
        sunDirZ = std::sin(heightRad);
    }

    const float risen = SmoothstepRamp(0.0f, 5.0f, heightDeg);
    const float extraAir = AirMass(heightDeg) - AirMass(kDefaultLightHeightDeg);

    const float day = SmoothstepRamp(-6.0f, 32.0f, heightDeg) /
                      SmoothstepRamp(-6.0f, 32.0f, kDefaultLightHeightDeg);
    const float lowSun = 1.0f - SmoothstepRamp(4.0f, 30.0f, heightDeg);
    const float slant = 0.35f + (0.65f * std::sin(heightRad)) / std::sin(kDefaultLightHeightDeg * kDegreeToRad);
    const float exposure =
        std::min(std::pow(SceneBrightness(kDefaultLightHeightDeg) / std::max(SceneBrightness(heightDeg), 1e-3f),
                          0.45f),
                 2.2f);

    std::array<float, 3> sun{};
    std::array<float, 3> sky{};
    std::array<float, 3> sunInWater{};
    std::array<float, 3> dusk{};
    const float duskGate = lowSun * SmoothstepRamp(-1.0f, 6.0f, heightDeg) * sunGain;

    for (std::size_t i = 0; i < 3; ++i)
    {
        const float sunShare = std::exp(-kAirAbsorption[i] * extraAir) * risen * sunGain;
        const float skyShare = (kNightSky[i] + (1.0f - kNightSky[i]) * day) *
                               (1.0f + lowSun * day * kDuskShift[i]) * skyGain;
        sun[i] = sunShare * exposure * kSunColor[i] * sunTint[i];
        sky[i] = skyShare * exposure * skyTint[i];
        sunInWater[i] = sunShare * exposure * slant * sunTint[i];
        dusk[i] = kDuskGlow[i] * duskGate * sunTint[i];
    }

    return {
        sunDirX, sunDirY, sunDirZ, 0.0f,
        sun[0], sun[1], sun[2], 0.0f,
        sky[0], sky[1], sky[2], 0.0f,
        sunInWater[0], sunInWater[1], sunInWater[2], 0.0f,
        dusk[0], dusk[1], dusk[2], 0.0f,
    };
}

std::array<float, 16> BuildMotionBlock(const IntertidalSettings& settings) noexcept
{
    const float calm = 1.0f - std::min(settings.MotionWaves, 1.0f);
    return {
        settings.EmissionOpenSea,
        settings.SprayAmount,
        settings.EmissionShear,
        settings.EmissionSpeed,
        settings.FoamLifetime,
        settings.FoamSpread,
        settings.BubblesLifetime,
        settings.BubblesRise,
        settings.SprayDrag,
        settings.MotionApic,
        settings.FoamCohesion,
        calm,
        settings.FoamBubbles,
        settings.MotionStiffness,
        settings.MotionViscosity,
        0.0f, // Substep duration filled by IntertidalSim.
    };
}

SunAngles SunAt(float timeOfDay) noexcept
{
    const float t = std::clamp(timeOfDay, 0.0f, 1.0f);
    return {
        kSunriseDeg + (kSunsetDeg - kSunriseDeg) * t,
        kNoonHeightDeg * std::sin(kPi * t),
    };
}

float DayOf(float directionDeg) noexcept
{
    return std::clamp((directionDeg - kSunriseDeg) / (kSunsetDeg - kSunriseDeg), 0.02f, 0.98f);
}

} // namespace GameEngine::Intertidal
