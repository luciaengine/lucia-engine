#pragma once

// Provenance: Adapted from dxu/water-shader-lab (docs/waves.js,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Components/Rendering/ShallowWater.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <array>
#include <cstdint>
#include <vector>

namespace JobSystem { class WorkStealingThreadPool; }

namespace GameEngine::Ocean
{

inline constexpr uint32_t kShallowWaterMinResolution = 65u;
inline constexpr uint32_t kShallowWaterMaxResolution = 481u;
inline constexpr uint32_t kShallowWaterMaxImpacts = 10u;
inline constexpr uint32_t kShallowWaterSwellCount = 3u;

// Ambient undisturbed swell modes: (kx, kz, omega, amplitude).
inline const std::array<Mathematics::Vector4, kShallowWaterSwellCount> kShallowWaterSwells{{
    {3.6f, 4.7f, -3.05f, 0.0074f},
    {8.2f, -3.9f, -4.08f, 0.0041f},
    {-6.2f, 15.3f, 5.74f, 0.00162f},
}};

struct ShallowWaterSimDesc
{
    Components::ShallowWaterShape Shape = Components::ShallowWaterShape::Ellipse;
    Mathematics::Vector2 HalfExtents{4.5f, 4.5f};
    uint32_t Resolution = 161u;
    float WaveSpeed = 1.48f;
    float SwellAmplitude = 1.0f;
    float FoamDecay = 0.934f;
};

struct ShallowWaterBowData
{
    bool Active = false;
    float Nx = 0.0f;
    float Nz = 0.0f;
    float Vx = 0.0f;
    float Vz = 0.0f;
};

struct ShallowWaterImpact
{
    uint64_t Id = 0u;
    float X = 0.0f;
    float Z = 0.0f;
    float Power = 1.0f;
    float Phase = 0.0f;
    bool Entry = false;
    float Age = 0.0f;
    float Radius = 0.059f;
    float Speed = 1.07f;
    float Period = 0.24f;
    bool Rebounded = false;
    ShallowWaterBowData Bow{};
};

// Nine-point isotropic Laplacian shallow-water heightfield solver with breaking
// splash crests, Worthington return jets, rebound impulse pairs, and foam aeration.
class ShallowWaterSimulation
{
public:
    static constexpr float kTickSeconds = 1.0f / 60.0f;
    static constexpr float kSubstepSeconds = 1.0f / 120.0f;
    static constexpr float kMaxFrameDelta = 0.05f;
    static constexpr float kMaxK = 0.48f;

    bool Configure(const ShallowWaterSimDesc& desc);
    void Clear();
    bool DisplaceDrop(float x, float z, float size, float strength);

    bool IsConfigured() const { return m_Stride > 0u; }
    const ShallowWaterSimDesc& Desc() const { return m_Desc; }
    uint32_t Resolution() const { return m_Stride; }
    uint32_t Segments() const { return m_Segments; }
    float SpacingX() const { return m_SpacingX; }
    float SpacingZ() const { return m_SpacingZ; }
    float Time() const { return m_Time; }
    uint64_t Revision() const { return m_Revision; }
    bool IsQuiescent() const { return m_Quiescent; }

    void Push(float localX, float localZ, float radius, float speed, float air = 0.0f);
    ShallowWaterImpact Impact(float localX, float localZ, float power, float entryRadius, float phase);
    void MoveBody(float localX, float localZ, float radius, float vx, float vz, float vy, bool entering);

    // Advances fixed 60 Hz ticks (two substeps per tick). Returns number of ticks stepped.
    uint32_t Step(float deltaSeconds);
    // Steps exactly one 60 Hz tick (two substeps). Used by fixed-step tests and synchronized spray stepping.
    void StepTick(float dt = kTickSeconds, JobSystem::WorkStealingThreadPool* pool = nullptr);

    // Samples combined height (limited wave + crest lip + ambient swells) in local meters.
    float SampleLocal(float localX, float localZ) const;
    // Fast height-only query used by spray/droplet hot loops (skips foam and finite-difference slope).
    float SampleWaveHeightOnlyLocal(float localX, float localZ) const;
    // Samples combined height and local world slope (dh/dx, dh/dz) for buoyancy queries.
    void SampleHeightAndSlopeLocal(float localX, float localZ, float& outHeight, float& outDx, float& outDz) const;
    // Packs (height, foam, dh/dx, dh/dz) as IEEE 754 binary16 RGBA texels.
    void PackHalfFloatRGBA(std::vector<uint16_t>& outRgba16f,
                           JobSystem::WorkStealingThreadPool* pool = nullptr) const;

    bool IsImpactExpired(uint64_t id) const;
    float PeakEnergy() const { return m_PeakEnergy; }
    float PeakFoam() const { return m_PeakFoam; }
    const std::vector<ShallowWaterImpact>& ActiveImpacts() const { return m_Impacts; }

    static float LimitedHeight(float h);

private:
    void AdvanceSubstep(JobSystem::WorkStealingThreadPool* pool);
    void BreakCrest(const ShallowWaterImpact& impact);
    float DisplayHeightAtCell(size_t index) const;
    void UpdateQuiescence(JobSystem::WorkStealingThreadPool* pool);

    ShallowWaterSimDesc m_Desc{};
    uint32_t m_Stride = 0u;
    uint32_t m_Segments = 0u;
    float m_Half = 0.0f;
    float m_SpacingX = 0.01875f;
    float m_SpacingZ = 0.01875f;
    float m_K = 0.0f;
    float m_Time = 0.0f;
    float m_Accumulator = 0.0f;
    float m_PeakEnergy = 0.0f;
    float m_PeakFoam = 0.0f;
    uint64_t m_Revision = 1u;
    uint64_t m_NextImpactId = 1u;
    bool m_Quiescent = true;
    bool m_HasCrest = false;

    std::vector<float> m_Now;
    std::vector<float> m_Last;
    std::vector<float> m_Crest;
    std::vector<float> m_Foam;
    std::vector<float> m_Retention;
    std::vector<ShallowWaterImpact> m_Impacts;
};

} // namespace GameEngine::Ocean
