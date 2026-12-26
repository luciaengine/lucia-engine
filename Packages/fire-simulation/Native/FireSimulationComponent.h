#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class FireSimulationPreset : std::uint8_t
{
    Campfire = 0,
    BrushFire = 1,
    WindDrivenSpread = 2,
    DampContainment = 3,
};

struct FireSimulation
{
    bool Enabled = true;
    FireSimulationPreset Preset = FireSimulationPreset::Campfire;

    // Cellular fire spread grid parameters
    std::uint32_t GridWidth = 48u;
    std::uint32_t GridHeight = 48u;
    float CellSize = 0.5f;
    std::uint32_t Seed = 1337u;

    float WindX = 0.8f;
    float WindZ = 0.0f;
    float HeatDiffusionRate = 1.6f;
    float WindHeatBias = 1.4f;
    float HeatCoolingRate = 0.35f;
    float IgnitionTemperature = 0.55f;
    float BurnRate = 0.16f;
    float BurnHeatRelease = 2.8f;

    // Moisture, smoke & ember parameters
    float MoistureCoolingFactor = 2.2f;
    float MoistureEvaporationRate = 0.28f;
    float ExtinguishMoistureThreshold = 0.65f;
    float SmokeEmissionRate = 1.6f;
    float SmokeDissipationRate = 0.25f;
    float EmberSpawnChance = 0.015f;
    float EmberHeatImpulse = 0.95f;

    // Volumetric flame rendering parameters
    float HalfExtentX = 0.55f;
    float FlameHalfHeight = 1.3f;
    float HalfExtentZ = 0.55f;
    float WindShearX = 0.12f;
    float WindShearZ = 0.0f;
    float NoiseScale = 2.6f;
    float WarpStrength = 0.55f;
    float RiseSpeed = 1.9f;
    float DensityScale = 2.4f;
    float AbsorptionCoeff = 1.15f;
    float EmissionIntensity = 3.2f;
    float MinKelvin = 900.0f;
    float MaxKelvin = 3800.0f;
    float CoreTaperPower = 1.65f;
    std::uint32_t RaySteps = 32u;
    float FlameIntensity = 1.0f;
};

static_assert(std::is_trivially_copyable_v<FireSimulation>,
              "FireSimulation must remain trivially copyable for ECS");
static_assert(sizeof(FireSimulation) <= 512,
              "FireSimulation must stay compact (<= 512 bytes) for ECS chunks");

} // namespace GameEngine::Components
