#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Ocean
{

struct WaterRipplePoolDesc
{
    /// World XZ bounds of the pool/pond/puddle domain in meters.
    Mathematics::Vector2 BoundsMinXZ{-4.0f, -4.0f};
    Mathematics::Vector2 BoundsMaxXZ{4.0f, 4.0f};
    /// Grid resolution along X and Z (clamped to [kMinResolution, kMaxResolution]).
    uint32_t Width = 128u;
    uint32_t Height = 128u;
    /// Shallow-water wave propagation speed in meters per second.
    float WaveSpeed = 1.6f;
    /// Exponential amplitude damping rate (1/s); higher values settle faster.
    float Damping = 1.4f;
    /// Hard clamp on wave displacement magnitude in meters for numerical safety.
    float MaxAmplitude = 0.25f;
};

/// Bounded 2D shallow-water ripple solver for calm pools, ponds, fountains, and puddles.
/// Supports arbitrary wet/dry cell masks (reflecting waves off irregular pool walls and columns),
/// CFL-safe substepping, splash/footstep injection, quiescence detection, and RGBA8 normal+height baking.
class WaterRippleSimulation
{
public:
    static constexpr uint32_t kMinResolution = 8u;
    static constexpr uint32_t kMaxResolution = 1024u;

    bool Configure(const WaterRipplePoolDesc& desc);
    void Clear();
    bool ScrollRainDomain(const WaterRipplePoolDesc& next);
    bool DisplaceDrop(float x, float z, float size, float strength);

    /// Replaces the per-cell wet mask (size must equal Width * Height; non-zero = wet, 0 = dry wall/obstacle).
    bool SetWetMask(std::span<const uint8_t> wetMask);
    void SetWetCell(uint32_t x, uint32_t z, bool wet);
    bool IsWetCell(uint32_t x, uint32_t z) const;
    bool IsWetWorld(float worldX, float worldZ) const;

    /// Injects a smooth raised-cosine splash impulse centered at (worldX, worldZ).
    /// Returns true if at least one wet cell was perturbed.
    bool AddSplashWorld(float worldX, float worldZ, float radiusMeters, float strength);

    /// Injects spaced impulses along a wading/footstep segment in world XZ.
    /// Returns true if at least one wet cell was perturbed.
    bool AddFootstepTrail(float fromX, float fromZ, float toX, float toZ, float radiusMeters, float strength);

    /// Advances the damped 2D wave equation by deltaSeconds using CFL-safe substeps.
    /// Returns the number of substeps executed (0 when quiescent or deltaSeconds <= 0).
    uint32_t Step(float deltaSeconds);

    /// Bilinear height lookup in meters at (worldX, worldZ); 0 outside bounds or on dry cells.
    float SampleHeightWorld(float worldX, float worldZ) const;

    /// Unit +Y-up surface normal derived from central height differences at (worldX, worldZ).
    Mathematics::Vector3 SampleNormalWorld(float worldX, float worldZ, float normalStrength = 1.0f) const;

    /// Packs tangent/world normal (RGB mapped from [-1,1] to [0,255]) and normalized height (A)
    /// into row-major RGBA8_UNORM texels for direct GPU texture upload.
    void BakeNormalHeightRGBA8(std::vector<uint8_t>& outRgba, float normalStrength = 1.0f) const;

    /// Peak absolute displacement across all wet cells (meters).
    float PeakAmplitude() const { return m_PeakAmplitude; }
    bool IsQuiescent(float epsilon = 1e-5f) const { return m_PeakAmplitude <= epsilon; }
    bool IsConfigured() const { return m_Width > 0 && m_Height > 0; }
    uint32_t Width() const { return m_Width; }
    uint32_t Height() const { return m_Height; }
    const WaterRipplePoolDesc& Desc() const { return m_Desc; }

private:
    void StepSingleSubstep(float subDt);
    float CellHeight(uint32_t x, uint32_t z) const;

    WaterRipplePoolDesc m_Desc{};
    uint32_t m_Width = 0u;
    uint32_t m_Height = 0u;
    float m_CellSizeX = 1.0f;
    float m_CellSizeZ = 1.0f;
    float m_PeakAmplitude = 0.0f;
    std::vector<uint8_t> m_WetMask;
    std::vector<float> m_Prev;
    std::vector<float> m_Curr;
    std::vector<float> m_Next;
};

} // namespace GameEngine::Ocean
