// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#pragma once

#include "Mathematics/Vector2.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Engine::Renderer
{

struct RaindropFxParticle
{
    Mathematics::Vector2 Position{0.0f, 0.0f};
    Mathematics::Vector2 Velocity{0.0f, 0.0f};
    Mathematics::Vector2 Spread{0.0f, 0.0f};
    Mathematics::Vector2 LastTrailPos{0.0f, 0.0f};
    float Mass = 0.0f;
    float Density = 1.0f;
    float Resistance = 0.0f;
    float Shifting = 0.0f;
    float NextTrailDist = 0.05f;
    float NextRandomTime = 0.0f;
    float Age = 0.0f;
    uint32_t Id = 0u;
    uint32_t ParentId = 0u;
    bool Destroyed = false;
    bool IsTrail = false;
};

struct alignas(16) GpuLensRaindrop
{
    float PosX = 0.0f;
    float PosY = 0.0f;
    float RadiusX = 0.0f;
    float RadiusY = 0.0f;
    float DirX = 0.0f;
    float DirY = 1.0f;
    float Age = 0.0f;
    float SizeNorm = 0.5f;
};
static_assert(sizeof(GpuLensRaindrop) == 32, "GpuLensRaindrop must match camera_rain_field.vert");

struct CameraLensMotionInput
{
    // World down projected onto camera (right, -up); +y is screen downward.
    Mathematics::Vector2 GravityScreen{0.0f, 1.0f};
    // Camera forward dot world up in [-1, 1]; +1 looks straight up into rain.
    float PitchUp = 0.0f;
    // Screen-space inertial acceleration from camera pan/tilt angular velocity.
    Mathematics::Vector2 RotationalKick{0.0f, 0.0f};
    // Clockwise roll angular velocity around camera forward in rad/s.
    float RollRate = 0.0f;
    // Forward speed along camera view axis in m/s (drives radial airflow).
    float ForwardSpeed = 0.0f;
    // Lateral velocity projected onto camera (right, -up) in m/s.
    Mathematics::Vector2 LateralVel{0.0f, 0.0f};
    // World wind projected onto camera (right, -up) in m/s.
    Mathematics::Vector2 WorldWindScreen{0.0f, 0.0f};
    float AspectRatio = 16.0f / 9.0f;
    float Intensity = 0.0f;
    float DropSizeScale = 1.0f;
    // Optical magnification multiplier from camera focal length and film/sensor height.
    float OpticalScale = 1.0f;
    // Fisheye front-element dome curvature in [0, 1] for radial shedding.
    float FisheyeStrength = 0.0f;
};

struct CameraLensRainOptics
{
    float OpticalScale = 1.0f;         // Angular magnification of drops on the front glass
    float CocFraction = 0.0f;          // Physical CoC diameter as a fraction of sensor height
    float CocRadius = 0.0f;            // Soft-clamped CoC radius in viewport-height units
    float Defocus = 0.0f;              // Normalized [0, 1] bokeh defocus amount
    float OpacityRetention = 1.0f;     // Pupil-coverage translucency (energy-conserving fade)
    float MicroSprayVisibility = 1.0f; // Small droplets dissolve faster than large drops
    float VeilHaze = 0.0f;             // Subtle front-element veiling glare under heavy defocus
    float CatsEyeStrength = 0.0f;      // Off-axis corner optical vignetting at wide apertures
    float WideCornerStretch = 0.0f;    // Off-axis rectilinear drop magnification below ~22 mm eq.
};

// Computes physically grounded front-element optics from camera focal length (mm),
// film/sensor height (mm), aperture (f-stop), and focus distance (m).
CameraLensRainOptics ComputeCameraLensRainOptics(float focalLengthMm,
                                                 float sensorHeightMm,
                                                 float apertureFStop,
                                                 float focusDistanceMeters);

// Computes lens raindrop size multiplier from camera focal length (mm) and film/sensor height (mm).
// Normalized to 1.0 at 60 deg vertical FOV on a 24 mm full-frame gate (f/H = 0.866025).
float ComputeCameraLensRainOpticalScale(float focalLengthMm, float sensorHeightMm);

// Computes front-element raindrop defocus in [0, 1] from focal length (mm),
// film/sensor height (mm), and aperture (f-stop). 0 = crisp wide lens, 1 = creamy telephoto bokeh.
float ComputeCameraLensRainDefocus(float focalLengthMm, float sensorHeightMm, float apertureFStop);

class RaindropFxSimulator
{
public:
    RaindropFxSimulator() = default;

    void Reset();
    void Seed(uint32_t seed);

    void AddParticle(const RaindropFxParticle& particle);
    const std::vector<RaindropFxParticle>& Particles() const { return m_Particles; }
    std::vector<RaindropFxParticle>& MutableParticles() { return m_Particles; }

    void StepWindow(float dt, float intensity, float speedScale, float dropSizeScale);
    void BakeWindowFieldRGBA8(std::vector<uint8_t>& outRgba, uint32_t width, uint32_t height, float dt);

    void StepCameraLens(float dt, const CameraLensMotionInput& in);
    void PackGpuLensDrops(std::vector<GpuLensRaindrop>& outDrops, uint32_t maxCount) const;

    // Exposed for deterministic testing of particle collision and merging.
    void ResolveWindowCollisions();
    void ResolveCameraLensCollisions(float aspectRatio);

private:
    struct MicroBead
    {
        float X = 0.0f;
        float Y = 0.0f;
        float Radius = 0.0f;
    };

    float NextRand();
    float RandRange(float lo, float hi);
    Mathematics::Vector2 ParticleSize(const RaindropFxParticle& d) const;
    float MergeDistance(const RaindropFxParticle& d, float colliderScale) const;
    void MergeParticles(RaindropFxParticle& winner, const RaindropFxParticle& loser);
    void TrySpawnWindowDrops(float dt, float intensity, float dropSizeScale);
    void TrySpawnLensDrops(float dt, const CameraLensMotionInput& in);
    void TrySplitTrail(RaindropFxParticle& d, float minMass, float trailSizeLo, float trailSizeHi,
                       float trailDistLo, float trailDistHi, float trailDensity, float trailSpreadScale,
                       float initialVelScale, std::vector<RaindropFxParticle>& spawned);
    void RemoveDestroyed();
    void EnsureMistAndMicroBeads(uint32_t width, uint32_t height);

    std::vector<RaindropFxParticle> m_Particles;
    std::vector<std::vector<uint32_t>> m_Grid;
    std::vector<float> m_HeightScratch;
    std::vector<float> m_GradXScratch;
    std::vector<float> m_GradYScratch;
    std::vector<float> m_Mist;
    std::vector<MicroBead> m_MicroBeads;
    uint32_t m_MistWidth = 0u;
    uint32_t m_MistHeight = 0u;
    uint32_t m_RngState = 0x6D2B79F5u;
    uint32_t m_NextId = 1u;
    float m_TotalTime = 0.0f;
    float m_SpawnAccum = 0.0f;
    float m_WindowWetness = 0.85f;
    float m_OpticalScale = 1.0f;
    float m_DropSizeScale = 1.0f;
    Mathematics::Vector2 m_LastGravityDir{0.0f, 1.0f};
};

} // namespace GameEngine::Engine::Renderer
