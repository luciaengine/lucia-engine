// Ported from jeantimex/Intertidal web/src/settings.ts and web/src/sim/sim.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "Mathematics/Vector3.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace GameEngine::Intertidal
{

enum class IntertidalMode : std::uint8_t
{
    SceneIntersection = 0,
    BasaltCove = 1,
    WholeOcean = 2
};

enum class IntertidalSolver : std::uint8_t
{
    Adaptive = 0,
    Apic = 1,
    Sph = 2
};

enum class IntertidalQuality : std::uint8_t
{
    Lite = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    Ultra = 4
};

enum class IntertidalViewMode : std::uint8_t
{
    Beauty = 0,
    Clay = 1,
    Particles = 2,
    Wetness = 3,
    Mesh = 4
};

struct IntertidalQualitySpec
{
    const char* Name = "medium";
    float Dx = 0.012f;
    float Dt = 1.0f / 120.0f;
    float Particles = 1.9e6f;
    float Whitewater = 1.4e6f;
    std::uint32_t Sweeps = 28u;
    float RockVoxel = 0.005f;
};

struct IntertidalSettings
{
    // Water look (sRGB 0..1 matching upstream #1a8d9a default).
    Mathematics::Vector3 WaterColor{0x1a / 255.0f, 0x8d / 255.0f, 0x9a / 255.0f};
    float WaterClarity = 1.0f;
    float WaterRipples = 1.0f;
    float WaterReflections = 1.0f;

    // Light (degrees, multipliers, plus optional native Lucia scene sync).
    bool UseSceneLighting = false;
    Mathematics::Vector3 SceneSunDirectionZUp{0.0f, 0.625f, 0.780f};
    Mathematics::Vector3 SceneSunTint{1.0f, 1.0f, 1.0f};
    float SceneSunScale = 1.0f;
    Mathematics::Vector3 SceneSkyTint{1.0f, 1.0f, 1.0f};
    float SceneSkyScale = 1.0f;
    float LightDirectionDeg = -25.8f;
    float LightHeightDeg = 51.3f;
    float LightSun = 1.0f;
    float LightSky = 1.0f;

    // Liquid motion.
    float MotionWaves = 1.0f;
    float MotionApic = 1.0f;
    float MotionStiffness = 5.0f;
    float MotionViscosity = 3.0f;

    // Whitewater emission.
    float EmissionAmount = 1.0f;
    float EmissionOpenSea = 1.0f;
    float EmissionShear = 1.0f;
    float EmissionSpeed = 1.0f;

    // Foam (sRGB 0..1 matching upstream #e2e9ee default).
    Mathematics::Vector3 FoamColor{0xe2 / 255.0f, 0xe9 / 255.0f, 0xee / 255.0f};
    float FoamCoverage = 1.0f;
    float FoamSize = 1.0f;
    float FoamBubbles = 1.0f;
    float FoamCohesion = 1.0f;
    float FoamLifetime = 1.0f;
    float FoamSpread = 1.0f;

    // Bubbles.
    float BubblesBrightness = 1.0f;
    float BubblesRise = 1.0f;
    float BubblesLifetime = 1.0f;

    // Spray.
    float SprayAmount = 1.0f;
    float SpraySize = 1.0f;
    float SprayDrag = 1.0f;
};

struct SunAngles
{
    float DirectionDeg = -25.8f;
    float HeightDeg = 51.3f;
};

inline constexpr std::array<float, 3> kDomainSizeMeters{2.076f, 1.74f, 0.876f};
inline constexpr float kSeaLevelMeters = 0.34f;
inline constexpr float kFilmSpeed = 0.5f;
inline constexpr float kDayLengthSeconds = 60.0f;
inline constexpr std::uint32_t kMaxStepsPerFrame = 4u;
inline constexpr float kWarmupSeconds = 1.6f;
inline constexpr std::uint32_t kWarmupBatch = 12u;

const IntertidalQualitySpec& GetQualitySpec(IntertidalQuality quality) noexcept;
const char* ModeName(IntertidalMode mode) noexcept;
const char* SolverName(IntertidalSolver solver) noexcept;
const char* ViewModeName(IntertidalViewMode mode) noexcept;
float WaveGainForSolver(IntertidalSolver solver) noexcept;
float FoamLifeForSolver(IntertidalSolver solver) noexcept;

Mathematics::Vector3 SrgbToLinear(const Mathematics::Vector3& srgb) noexcept;

// Matches lookBlock() in web/src/settings.ts (16 floats, 64 bytes).
std::array<float, 16> BuildLookBlock(const IntertidalSettings& settings) noexcept;

// Matches lightBlock() in web/src/settings.ts (20 floats, 80 bytes).
std::array<float, 20> BuildLightBlock(const IntertidalSettings& settings) noexcept;

// Matches motionBlock() in web/src/settings.ts (16 floats, 64 bytes).
std::array<float, 16> BuildMotionBlock(const IntertidalSettings& settings) noexcept;

SunAngles SunAt(float timeOfDay) noexcept;
float DayOf(float directionDeg) noexcept;

} // namespace GameEngine::Intertidal
