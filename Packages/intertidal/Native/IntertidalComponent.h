#pragma once

#include "IntertidalSettings.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

struct IntertidalWater
{
    bool Enabled = true;
    bool RenderInSceneView = true;
    bool Paused = false;
    bool DayCycle = false;

    Intertidal::IntertidalMode Mode = Intertidal::IntertidalMode::SceneIntersection;
    Intertidal::IntertidalSolver Solver = Intertidal::IntertidalSolver::Adaptive;
    Intertidal::IntertidalQuality Quality = Intertidal::IntertidalQuality::Medium;
    Intertidal::IntertidalViewMode ViewMode = Intertidal::IntertidalViewMode::Beauty;

    float SplitRatio = 0.36f;
    float PlaybackSpeed = 1.0f;
    float ResolutionScale = 0.0f; // 0 = auto pace

    // Scene intersection settings.
    float BoundaryFeather = 0.18f;
    float SeabedDepth = 0.20f;
    float ObstaclePadding = 0.0f;
    bool IncludeFoamOnObstacles = true;

    // Non-serialized one-shot Inspector action nonces.
    std::uint32_t StepRequestNonce = 0u;
    std::uint32_t RestartRequestNonce = 0u;

    // Water look (sRGB 0..1 matching upstream #1a8d9a default).
    float WaterColorR = 0x1a / 255.0f;
    float WaterColorG = 0x8d / 255.0f;
    float WaterColorB = 0x9a / 255.0f;
    float WaterClarity = 1.0f;
    float WaterRipples = 1.0f;
    float WaterReflections = 1.0f;

    // Light.
    bool UseSceneLighting = true;
    float LightDirectionDeg = -25.8f;
    float LightHeightDeg = 51.3f;
    float LightSun = 1.0f;
    float LightSky = 1.0f;

    // Liquid motion.
    bool UseSceneWind = false;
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
    float FoamColorR = 0xe2 / 255.0f;
    float FoamColorG = 0xe9 / 255.0f;
    float FoamColorB = 0xee / 255.0f;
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

    // Non-serialized runtime stir impulse (driven by C# scripts or gameplay).
    float StirPosX = 0.0f;
    float StirPosY = 0.0f;
    float StirPosZ = 0.0f;
    float StirVelX = 0.0f;
    float StirVelY = 0.0f;
    float StirVelZ = 0.0f;
    float StirRadius = 0.07f;
    float StirStrength = 0.0f;
    std::uint32_t StirNonce = 0u;

    // Whole-ocean controls (Mode == WholeOcean).
    float OceanHorizonMeters = 2500.0f;
    float OpenSeaWaveHeight = 1.0f;
    float UnderwaterFogDensity = 0.08f;
    bool FollowCamera = false;
    bool EnableUnderwater = true;

    Intertidal::IntertidalSettings ToSettings() const noexcept
    {
        Intertidal::IntertidalSettings s{};
        s.WaterColor = {WaterColorR, WaterColorG, WaterColorB};
        s.WaterClarity = WaterClarity;
        s.WaterRipples = WaterRipples;
        s.WaterReflections = WaterReflections;
        s.UseSceneLighting = UseSceneLighting;
        s.LightDirectionDeg = LightDirectionDeg;
        s.LightHeightDeg = LightHeightDeg;
        s.LightSun = LightSun;
        s.LightSky = LightSky;
        s.MotionWaves = MotionWaves;
        s.MotionApic = MotionApic;
        s.MotionStiffness = MotionStiffness;
        s.MotionViscosity = MotionViscosity;
        s.EmissionAmount = EmissionAmount;
        s.EmissionOpenSea = EmissionOpenSea;
        s.EmissionShear = EmissionShear;
        s.EmissionSpeed = EmissionSpeed;
        s.FoamColor = {FoamColorR, FoamColorG, FoamColorB};
        s.FoamCoverage = FoamCoverage;
        s.FoamSize = FoamSize;
        s.FoamBubbles = FoamBubbles;
        s.FoamCohesion = FoamCohesion;
        s.FoamLifetime = FoamLifetime;
        s.FoamSpread = FoamSpread;
        s.BubblesBrightness = BubblesBrightness;
        s.BubblesRise = BubblesRise;
        s.BubblesLifetime = BubblesLifetime;
        s.SprayAmount = SprayAmount;
        s.SpraySize = SpraySize;
        s.SprayDrag = SprayDrag;
        return s;
    }

    void ApplySettings(const Intertidal::IntertidalSettings& s) noexcept
    {
        WaterColorR = s.WaterColor.x;
        WaterColorG = s.WaterColor.y;
        WaterColorB = s.WaterColor.z;
        WaterClarity = s.WaterClarity;
        WaterRipples = s.WaterRipples;
        WaterReflections = s.WaterReflections;
        UseSceneLighting = s.UseSceneLighting;
        LightDirectionDeg = s.LightDirectionDeg;
        LightHeightDeg = s.LightHeightDeg;
        LightSun = s.LightSun;
        LightSky = s.LightSky;
        MotionWaves = s.MotionWaves;
        MotionApic = s.MotionApic;
        MotionStiffness = s.MotionStiffness;
        MotionViscosity = s.MotionViscosity;
        EmissionAmount = s.EmissionAmount;
        EmissionOpenSea = s.EmissionOpenSea;
        EmissionShear = s.EmissionShear;
        EmissionSpeed = s.EmissionSpeed;
        FoamColorR = s.FoamColor.x;
        FoamColorG = s.FoamColor.y;
        FoamColorB = s.FoamColor.z;
        FoamCoverage = s.FoamCoverage;
        FoamSize = s.FoamSize;
        FoamBubbles = s.FoamBubbles;
        FoamCohesion = s.FoamCohesion;
        FoamLifetime = s.FoamLifetime;
        FoamSpread = s.FoamSpread;
        BubblesBrightness = s.BubblesBrightness;
        BubblesRise = s.BubblesRise;
        BubblesLifetime = s.BubblesLifetime;
        SprayAmount = s.SprayAmount;
        SpraySize = s.SpraySize;
        SprayDrag = s.SprayDrag;
    }
};

static_assert(std::is_trivially_copyable_v<IntertidalWater>,
              "IntertidalWater must remain trivially copyable for ECS default bytes");
static_assert(sizeof(IntertidalWater) == 236u,
              "Keep Packages/intertidal/Runtime/IntertidalWater.cs Size in sync");
static_assert(offsetof(IntertidalWater, StirPosX) == 184u,
              "Keep C# StirPosX offset in sync");
static_assert(offsetof(IntertidalWater, StirNonce) == 216u,
              "Keep C# StirNonce offset in sync");
static_assert(offsetof(IntertidalWater, OceanHorizonMeters) == 220u,
              "Keep C# OceanHorizonMeters offset in sync");
static_assert(offsetof(IntertidalWater, FollowCamera) == 232u,
              "Keep C# FollowCamera offset in sync");

} // namespace GameEngine::Components
