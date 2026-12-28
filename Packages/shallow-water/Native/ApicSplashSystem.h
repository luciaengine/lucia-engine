#pragma once

#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Ocean
{
class ShallowWaterSimulation;
struct ShallowWaterImpact;
} // namespace GameEngine::Ocean

namespace GameEngine::ShallowWater
{

struct SplashSystemParameters
{
    int WetnessWidth = 32;
    int WetnessHeight = 32;
    float WetnessCellSize = 0.25f;
    Mathematics::Vector2 WetnessOriginXZ{-4.0f, -4.0f};

    float WaterLevelY = 0.0f;
    float FluidDensity = 1000.0f;
    float GravityY = -9.81f;
    float AirDrag = 0.15f;

    std::size_t MaxDroplets = 2048u;
    std::uint32_t DefaultCrownDropletCount = 24u;
    float SplashVolumeFraction = 0.35f;
    float UpwardMomentumTransfer = 0.6f;
    float HorizontalMomentumTransfer = 0.4f;
    float MaxDropletAge = 4.0f;

    // 3D APIC velocity coherence across airborne splash crown droplets.
    bool EnableApicCoherence = true;
    float ApicCoherenceBlend = 0.15f;
    float ApicCellSize = 0.18f;
    int ApicGridResolution = 16;

    // Wet-film evaporation decay and gravity-driven slope rivulet advection.
    float WetnessEvaporationRate = 0.08f;
    float WetnessMinThreshold = 1.0e-7f;
    float MaxWetness = 0.05f;
    float RivuletFlowRate = 0.5f;
    float RivuletRetentionThreshold = 0.0f;
    float RivuletChannelStrength = 4.0f;
};

struct SplashImpactDesc
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{0.0f, -3.0f, 0.0f};
    float Mass = 1.0f;
    float Radius = 0.2f;
    float ImpulseMagnitude = 0.0f; // 0 derives impulse from Mass * Velocity.
    float DisplacedVolume = 0.0f;  // 0 derives displaced volume from sphere volume * SplashVolumeFraction.
    std::uint32_t DropletCount = 0u;
    float CrownAngleRad = 0.95f;
    float PhaseOffsetRad = 0.0f;
};

struct SplashCrownDroplet
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
    Mathematics::Matrix3x3 AffineVelocity{glm::mat3(0.0f)};
    float Mass = 0.0f;
    float Volume = 0.0f;
    float Radius = 0.005f;
    float Age = 0.0f;
    float AzimuthRad = 0.0f;
};

struct SplashImpactSummary
{
    std::uint32_t DropletsEmitted = 0u;
    float TargetVolume = 0.0f;
    float EjectedVolume = 0.0f;
    float EjectedMass = 0.0f;
    Mathematics::Vector3 TargetMomentum{};
    Mathematics::Vector3 EjectedMomentum{};
};

struct SplashDiagnostics
{
    std::size_t ActiveDropletCount = 0u;
    float TotalAirborneVolume = 0.0f;
    float TotalAirborneMass = 0.0f;
    float TotalEmittedVolume = 0.0f;
    float TotalReenteredVolume = 0.0f;
    float TotalDepositedWetVolume = 0.0f;
    float TotalEvaporatedVolume = 0.0f;
    float TotalWetnessVolume = 0.0f;
    float MaxWetness = 0.0f;
    float OverflowRunoffVolume = 0.0f;
    Mathematics::Vector3 AirborneMomentum{};
};

/// Single-threaded APIC 3D splash crown, wet-film evaporation, and gravity-driven rivulet system
/// coupling cleanly with shallow-water heightfields.
class ApicSplashSystem
{
public:
    explicit ApicSplashSystem(const SplashSystemParameters& params = {});

    void Configure(const SplashSystemParameters& params);
    const SplashSystemParameters& GetParameters() const { return m_Params; }

    void Reset();
    void ClearDroplets();
    void ClearWetness();

    void SetTerrainHeight(int cellX, int cellZ, float height);
    void SetTerrainHeightfield(std::span<const float> heights);
    float GetTerrainHeight(int cellX, int cellZ) const;
    float SampleTerrainHeight(float worldX, float worldZ) const;

    /// Emits azimuthally distributed ballistic splash crown droplets with volume and linear
    /// momentum conservation.
    SplashImpactSummary TriggerImpact(const SplashImpactDesc& impact);

    /// Adapts an Ocean::ShallowWaterImpact event into a splash crown centered at waterWorldOrigin.
    SplashImpactSummary TriggerImpactFromShallowWater(const Ocean::ShallowWaterImpact& impact,
                                                      const Ocean::ShallowWaterSimulation& shallowWater,
                                                      const Mathematics::Vector3& waterWorldOrigin = {});

    /// Deposits a normalized radial wetness film (volume in cubic meters) onto the surface map.
    float DepositWetness(const Mathematics::Vector3& worldPosition, float volume, float radius);

    /// Advances airborne droplets (optional APIC coherence, drag, gravity, re-entry), wet-film
    /// evaporation decay, and conservative gravity-driven slope rivulet advection.
    void Step(float dt,
              Ocean::ShallowWaterSimulation* shallowWater = nullptr,
              const Mathematics::Vector3& waterWorldOrigin = {});

    void DecayWetness(float dt);
    void AdvectRivulets(float dt);

    float GetWetness(int cellX, int cellZ) const;
    float SampleWetness(float worldX, float worldZ) const;
    Mathematics::Vector2 GetFlowVelocity(int cellX, int cellZ) const;
    Mathematics::Vector2 SampleFlowVelocity(float worldX, float worldZ) const;

    std::span<const float> GetWetnessField() const { return m_Wetness; }
    std::span<const Mathematics::Vector2> GetFlowVelocityField() const { return m_FlowVelocity; }
    const std::vector<SplashCrownDroplet>& GetDroplets() const { return m_Droplets; }
    SplashDiagnostics ComputeDiagnostics() const;

private:
    struct ApicNode
    {
        Mathematics::Vector3 Momentum{};
        float Mass = 0.0f;
    };

    std::size_t CellIndex(int cellX, int cellZ) const;
    std::size_t ApicNodeIndex(int cellX, int cellY, int cellZ) const;
    bool IsInsideWetnessGrid(int cellX, int cellZ) const;
    bool IsInsideShallowWaterFootprint(float localX,
                                       float localZ,
                                       const Ocean::ShallowWaterSimulation& shallowWater) const;
    void ApplyApicCoherence();
    void StepDroplets(float dt,
                      Ocean::ShallowWaterSimulation* shallowWater,
                      const Mathematics::Vector3& waterWorldOrigin);

    SplashSystemParameters m_Params{};
    std::vector<SplashCrownDroplet> m_Droplets;
    std::vector<ApicNode> m_ApicGrid;
    std::vector<float> m_TerrainHeight;
    std::vector<float> m_Wetness;
    std::vector<float> m_WetnessScratch;
    std::vector<Mathematics::Vector2> m_FlowVelocity;

    float m_TotalEmittedVolume = 0.0f;
    float m_TotalReenteredVolume = 0.0f;
    float m_TotalDepositedWetVolume = 0.0f;
    float m_TotalEvaporatedVolume = 0.0f;
    float m_OverflowRunoffVolume = 0.0f;
};

} // namespace GameEngine::ShallowWater
