#pragma once

// Clean-room 2D interactive terrain-hugging ground fog solver featuring analytic
// radial burst impulses, directional drag wakes, divergence-free curl-noise
// ambient drift, semi-Lagrangian advection, Jacobi incompressible pressure
// projection, vertical displacement advection, and terrain-relative height-fog
// raymarching against scene depth.
// Design reference: https://blueprintbin.com/interactive-ground-fog (MIT, clean-room).

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <vector>

namespace GameEngine::HeightFog
{

struct InteractiveGroundFogConfig
{
    uint32_t gridWidth = 64;
    uint32_t gridHeight = 64;

    Mathematics::Vector2 worldMin{-32.0f, -32.0f};
    Mathematics::Vector2 worldMax{32.0f, 32.0f};

    float baseDensity = 0.65f;
    float densityRelaxRate = 0.35f;
    float velocityDamping = 0.92f;
    float heightDisplacementDamping = 1.6f;
    float densityDiffusion = 0.04f;

    float maxSpeed = 25.0f;
    float maxDensity = 4.0f;
    float maxDisplacement = 6.0f;

    float curlNoiseStrength = 0.75f;
    float curlNoiseScale = 0.12f;
    float curlNoiseSpeed = 0.35f;
    Mathematics::Vector2 ambientWind{0.15f, 0.05f};

    uint32_t pressureIterations = 24;

    float fogBaseHeight = 0.0f;
    float fogLayerThickness = 2.5f;
    float fogHeightFalloff = 1.15f;
    float extinction = 0.18f;
    float scatteringAlbedo = 0.9f;

    Mathematics::Vector3 fogColor{0.78f, 0.84f, 0.90f};
    Mathematics::Vector3 lightColor{1.0f, 0.92f, 0.80f};
    Mathematics::Vector3 lightDirection{0.35f, 0.72f, 0.60f};
    float anisotropy = 0.45f;

    uint32_t raymarchSteps = 24;
    float maxRayDistance = 120.0f;
};

struct GroundFogRadialBurst
{
    Mathematics::Vector2 worldPosition{0.0f, 0.0f};
    float radius = 4.0f;
    float velocityStrength = 12.0f;
    float densityClearing = 0.85f;
    float verticalLift = 2.2f;
};

struct GroundFogDragWake
{
    Mathematics::Vector2 worldPosition{0.0f, 0.0f};
    Mathematics::Vector2 velocity{0.0f, 0.0f};
    float radius = 2.0f;
    float strength = 1.0f;
    float densityClearing = 0.55f;
    float verticalLift = 0.9f;
};

struct GroundFogCellSample
{
    Mathematics::Vector2 velocity{0.0f, 0.0f};
    float density = 0.0f;
    float heightOffset = 0.0f;
    float terrainHeight = 0.0f;
};

struct GroundFogDivergenceStats
{
    float maxAbsDivergence = 0.0f;
    float rmsDivergence = 0.0f;
    float meanDivergence = 0.0f;
};

struct GroundFogRayResult
{
    Mathematics::Vector3 inScattering{0.0f, 0.0f, 0.0f};
    float transmittance = 1.0f;
    float opticalDepth = 0.0f;
};

class InteractiveGroundFogSolver
{
public:
    explicit InteractiveGroundFogSolver(const InteractiveGroundFogConfig& config = {});

    void Reset();
    void SetConfig(const InteractiveGroundFogConfig& config);
    [[nodiscard]] const InteractiveGroundFogConfig& GetConfig() const { return m_Config; }

    [[nodiscard]] uint32_t GetWidth() const { return m_Width; }
    [[nodiscard]] uint32_t GetHeight() const { return m_Height; }
    [[nodiscard]] float GetCellSizeX() const { return m_CellSizeX; }
    [[nodiscard]] float GetCellSizeZ() const { return m_CellSizeZ; }
    [[nodiscard]] float GetSimulationTime() const { return m_Time; }

    // Supplies a terrain heightfield sampled at each grid cell center.
    // Input size must equal width * height; otherwise returns false.
    bool SetTerrainHeights(const std::vector<float>& heights);
    void SetFlatTerrainHeight(float height);

    // Analytic impulse emitters (queued and applied deterministically on next Step,
    // or applied immediately via the Immediate variants).
    void EnqueueRadialBurst(const GroundFogRadialBurst& burst);
    void EnqueueDragWake(const GroundFogDragWake& wake);
    void ApplyRadialBurstImmediate(const GroundFogRadialBurst& burst);
    void ApplyDragWakeImmediate(const GroundFogDragWake& wake);

    // Advances the fluid simulation by deltaTime seconds (clamped for stability).
    void Step(float deltaTime);

    // Performs standalone divergence computation + Jacobi incompressible projection.
    // Useful for verifying projection convergence directly in tests or custom loops.
    void ProjectIncompressible(uint32_t iterations);

    // Evaluates deterministic divergence-free 2D curl noise at world XZ and time t.
    [[nodiscard]] Mathematics::Vector2 SampleCurlNoiseVelocity(float worldX, float worldZ, float timeSeconds) const;

    // Bilinearly samples simulation fields at world XZ coordinates.
    [[nodiscard]] GroundFogCellSample SampleState(float worldX, float worldZ) const;

    // Evaluates terrain-hugging fog density at a 3D world position.
    [[nodiscard]] float SampleDensityAtWorldPos(const Mathematics::Vector3& worldPosition) const;

    // Evaluates terrain-relative height-fog raymarch from rayOrigin along rayDir up to sceneDepthDistance.
    [[nodiscard]] GroundFogRayResult EvaluateRaymarch(
        const Mathematics::Vector3& rayOrigin,
        const Mathematics::Vector3& rayDirection,
        float sceneDepthDistance,
        uint32_t stepCountOverride = 0u) const;

    [[nodiscard]] GroundFogDivergenceStats ComputeDivergenceStats() const;
    [[nodiscard]] float ComputeTotalDensityMass() const;
    [[nodiscard]] float ComputeKineticEnergy() const;

    // Direct cell accessors for inspection and diagnostics.
    [[nodiscard]] float GetVelocityX(uint32_t x, uint32_t z) const { return m_VelocityX[Index(x, z)]; }
    [[nodiscard]] float GetVelocityZ(uint32_t x, uint32_t z) const { return m_VelocityZ[Index(x, z)]; }
    [[nodiscard]] float GetDensity(uint32_t x, uint32_t z) const { return m_Density[Index(x, z)]; }
    [[nodiscard]] float GetHeightOffset(uint32_t x, uint32_t z) const { return m_HeightOffset[Index(x, z)]; }
    [[nodiscard]] float GetDivergence(uint32_t x, uint32_t z) const { return m_Divergence[Index(x, z)]; }
    [[nodiscard]] float GetPressure(uint32_t x, uint32_t z) const { return m_Pressure[Index(x, z)]; }
    [[nodiscard]] float GetTerrainHeight(uint32_t x, uint32_t z) const { return m_TerrainHeight[Index(x, z)]; }

    void SetVelocityForTest(uint32_t x, uint32_t z, float vx, float vz);

private:
    [[nodiscard]] size_t Index(uint32_t x, uint32_t z) const
    {
        return static_cast<size_t>(z) * static_cast<size_t>(m_Width) + static_cast<size_t>(x);
    }
    [[nodiscard]] Mathematics::Vector2 CellToWorld(uint32_t x, uint32_t z) const;
    [[nodiscard]] Mathematics::Vector2 WorldToGridContinuous(float worldX, float worldZ) const;
    [[nodiscard]] float SampleBilinear(const std::vector<float>& field, float gridX, float gridZ) const;

    void ApplyCurlAmbientDrift(float deltaTime);
    void ApplyBurstInternal(const GroundFogRadialBurst& burst);
    void ApplyWakeInternal(const GroundFogDragWake& wake);
    void AdvectVelocities(float deltaTime);
    void AdvectScalars(float deltaTime);
    void EnforceBoundaryConditions();
    void ComputeDivergenceField();
    void ClampFields();

    InteractiveGroundFogConfig m_Config{};
    uint32_t m_Width = 64;
    uint32_t m_Height = 64;
    float m_CellSizeX = 1.0f;
    float m_CellSizeZ = 1.0f;
    float m_Time = 0.0f;

    std::vector<float> m_VelocityX;
    std::vector<float> m_VelocityZ;
    std::vector<float> m_ScratchX;
    std::vector<float> m_ScratchZ;
    std::vector<float> m_Divergence;
    std::vector<float> m_Pressure;
    std::vector<float> m_PressureScratch;
    std::vector<float> m_Density;
    std::vector<float> m_DensityScratch;
    std::vector<float> m_HeightOffset;
    std::vector<float> m_HeightScratch;
    std::vector<float> m_TerrainHeight;

    std::vector<GroundFogRadialBurst> m_PendingBursts;
    std::vector<GroundFogDragWake> m_PendingWakes;
};

} // namespace GameEngine::HeightFog
