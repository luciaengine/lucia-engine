// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#pragma once

#include "Audio/ProceduralAudioSynth.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Audio
{

/// Mirrors GameEngine::Physics::SurfaceKind (0..10) so Audio stays decoupled from Physics.
enum class VehicleSurfaceKind : uint8
{
    DryAsphalt = 0,
    DryDirtGravel = 1,
    WetPuddle = 2,
    Mud = 3,
    Snow = 4,
    Slush = 5,
    Ice = 6,
    DrySand = 7,
    WetSand = 8,
    GrassFoliage = 9,
    ShallowWater = 10,
    Count = 11
};

/// Real-time vehicle synthesis control frame pushed from simulation ticks.
struct VehicleAudioFrame
{
    float32 Rpm = 935.0f;
    float32 Load = 0.0f;
    int32 Gear = 1;
    float32 Boost = 0.0f;
    float32 Nitro = 0.0f;
    float32 Lift = 0.0f;
    float32 AfterfireStrength = 0.0f;
    float32 SpeedNormalized = 0.0f;
    float32 Skid = 0.0f;
    float32 Articulation = 0.0f;
    float32 Impact = 0.0f;
    float32 AmbientEnclosure = 0.0f;
    float32 PuddleDepth = 0.0f;
    float32 RumbleLow = 0.0f;
    float32 RumbleHigh = 0.0f;
    VehicleSurfaceKind Surface = VehicleSurfaceKind::DryAsphalt;
    bool Audible = true;
};

/// Dependency-free procedural inline-six engine, turbo, afterfire, and 11-surface tire synthesizer.
class VehicleAudioSynth
{
public:
    explicit VehicleAudioSynth(uint32 sampleRate = kProceduralSynthSampleRate);

    void Reset();
    void SetFrame(const VehicleAudioFrame& frame);
    uint32 GetSampleRate() const noexcept { return m_SampleRate; }

    /// Writes interleaved stereo PCM samples (left, right, ...) of length `2 * frameCount`.
    void RenderStereoInterleaved(std::span<float32> interleavedOut);

    /// Writes planar stereo PCM samples; renders `min(leftOut.size(), rightOut.size())` frames.
    void RenderStereoPlanar(std::span<float32> leftOut, std::span<float32> rightOut);

private:
    struct ResonanceFilter
    {
        float32 B = 0.0f;
        float32 C = 0.0f;
        float32 D = 0.0f;
        float32 X1 = 0.0f;
        float32 X2 = 0.0f;
        float32 Y1 = 0.0f;
        float32 Y2 = 0.0f;

        void Configure(float32 sampleRate, float32 frequencyHz, float32 qFactor) noexcept;
        void Reset() noexcept;
        float32 Process(float32 input) noexcept;
    };

    float32 NextNoise() noexcept;
    void ConfigureFilters() noexcept;
    void RenderFrame(float32& outLeft, float32& outRight) noexcept;

    uint32 m_SampleRate = kProceduralSynthSampleRate;
    VehicleAudioFrame m_Target{};
    bool m_HasTarget = false;
    int32 m_LastGear = 1;
    uint32 m_Seed = 918273u;
    uint32 m_Cylinder = 0u;
    float32 m_TimeSinceUpdate = 0.0f;

    float32 m_Master = 0.0f;
    float32 m_Gas = 0.0f;
    float32 m_Rpm = 935.0f;
    float32 m_Speed = 0.0f;
    float32 m_Charge = 0.0f;
    float32 m_Nitro = 0.0f;
    float32 m_Squeal = 0.0f;
    float32 m_Gravel = 0.0f;
    float32 m_Spray = 0.0f;
    float32 m_Road = 0.0f;
    float32 m_Woods = 0.0f;
    float32 m_SurfaceMud = 0.0f;
    float32 m_SurfaceSnow = 0.0f;
    float32 m_SurfaceSlush = 0.0f;
    float32 m_SurfaceIce = 0.0f;
    float32 m_SurfaceDrySand = 0.0f;
    float32 m_SurfaceWetSand = 0.0f;
    float32 m_SurfaceGrass = 0.0f;
    float32 m_SurfaceWater = 0.0f;

    float32 m_Phase = 0.0f;
    float32 m_Turbine = 0.0f;
    float32 m_Whine = 0.0f;
    float32 m_Scrub = 0.0f;
    float32 m_Late = 0.0f;
    float32 m_PulseA = 0.0f;
    float32 m_PulseB = 0.0f;
    float32 m_Throat = 0.0f;
    float32 m_Pipe = 0.0f;
    float32 m_Hiss = 0.0f;
    float32 m_Chamber = 0.0f;
    float32 m_Intake = 0.0f;
    float32 m_BackPressure = 0.0f;
    float32 m_Spark = 0.0f;
    float32 m_Release = 0.0f;
    float32 m_Hit = 0.0f;
    float32 m_Clunk = 0.0f;
    float32 m_AirL = 0.0f;
    float32 m_AirR = 0.0f;
    float32 m_Spin = 0.0f;
    float32 m_Hunt = 0.0f;
    float32 m_Dc = 0.0f;
    float32 m_Surge = 0.0f;
    float32 m_FlutterPhase = 0.0f;
    float32 m_DuctLow = 0.0f;
    float32 m_DuctBand = 0.0f;
    float32 m_KickL = 0.0f;
    float32 m_KickR = 0.0f;
    float32 m_SquelchPhase = 0.0f;
    float32 m_WakeLow = 0.0f;
    float32 m_CrustBurst = 0.0f;

    std::vector<float32> m_DelayBuffer;
    uint32 m_DelayCursor = 0u;
    uint32 m_DelayLeft = 0u;
    uint32 m_DelayRight = 0u;
    uint32 m_DelayTail = 0u;

    ResonanceFilter m_Shell;
    ResonanceFilter m_Collector;
    ResonanceFilter m_Bore;
    ResonanceFilter m_Valves;
    ResonanceFilter m_Chest;
    ResonanceFilter m_Plenum;
    ResonanceFilter m_Overrun;
    ResonanceFilter m_Wastegate;
    ResonanceFilter m_Rubber;
    ResonanceFilter m_Rattle;
    ResonanceFilter m_StoneL;
    ResonanceFilter m_StoneR;
    ResonanceFilter m_MudFilter;
    ResonanceFilter m_SnowFilter;
    ResonanceFilter m_SlushFilter;
    ResonanceFilter m_IceFilter;
    ResonanceFilter m_SandDryFilter;
    ResonanceFilter m_SandWetFilter;
    ResonanceFilter m_GrassFilter;
    ResonanceFilter m_WaterFilter;
};

} // namespace GameEngine::Audio
