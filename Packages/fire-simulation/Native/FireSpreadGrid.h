#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <vector>

namespace GameEngine::FireSimulation
{

enum class FireCellState : std::uint8_t
{
    Unburnt = 0,
    Burning = 1,
    BurnedOut = 2
};

struct FireSpreadConfig
{
    std::uint32_t Width = 64u;
    std::uint32_t Height = 64u;
    float CellSize = 0.5f;
    Mathematics::Vector3 Origin{0.0f, 0.0f, 0.0f};
    float FixedStepSeconds = 1.0f / 60.0f;

    Mathematics::Vector2 WindVelocity{1.5f, 0.0f};
    float HeatDiffusionRate = 1.8f;
    float WindHeatBias = 2.4f;
    float HeatCoolingRate = 0.35f;
    float IgnitionTemperature = 0.55f;

    float BurnRate = 0.22f;
    float BurnHeatRelease = 2.8f;

    float MoistureCoolingFactor = 2.2f;
    float MoistureEvaporationRate = 0.28f;
    float ExtinguishMoistureThreshold = 0.65f;

    float SmokeEmissionRate = 1.6f;
    float SmokeDissipationRate = 0.25f;

    float EmberSpawnChance = 0.025f;
    float EmberMinDistanceCells = 2.0f;
    float EmberMaxDistanceCells = 7.0f;
    float EmberHeatImpulse = 0.95f;
    std::uint32_t Seed = 1337u;

    std::uint32_t MaxFlameInstances = 512u;
    std::uint32_t MaxSmokeInstances = 512u;
    std::uint32_t MaxEmberInstances = 256u;
};

struct FireCell
{
    float Heat = 0.0f;
    float Fuel = 1.0f;
    float Moisture = 0.0f;
    float Smoke = 0.0f;
    float BurnIntensity = 0.0f;
    FireCellState State = FireCellState::Unburnt;
};

struct FireInstance
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    float Scale = 1.0f;
    float Intensity = 0.0f;
    float Temperature = 0.0f;
    float Phase = 0.0f;
};

struct EmberHopEvent
{
    std::uint32_t SourceX = 0u;
    std::uint32_t SourceY = 0u;
    std::uint32_t TargetX = 0u;
    std::uint32_t TargetY = 0u;
    Mathematics::Vector3 StartWorld{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 EndWorld{0.0f, 0.0f, 0.0f};
    float HeatDelivered = 0.0f;
    std::uint64_t Tick = 0u;
};

struct FireSpreadStats
{
    std::uint32_t BurningCellCount = 0u;
    std::uint32_t BurnedOutCellCount = 0u;
    float TotalFuel = 0.0f;
    float TotalHeat = 0.0f;
    float TotalSmoke = 0.0f;
    std::uint64_t TotalEmberHops = 0u;
    std::uint64_t TickCount = 0u;
};

// Fixed-timestep double-buffered cellular fire-spread grid with heat diffusion,
// wind-biased convection, fuel consumption, moisture quenching, semi-Lagrangian
// smoke advection, deterministic hashed ember hops, and bounded instance export.
class FireSpreadGrid
{
public:
    static constexpr float kMaxHeat = 2.5f;
    static constexpr float kMaxSmoke = 2.0f;
    static constexpr std::uint32_t kMaxSubstepsPerAdvance = 8u;

    explicit FireSpreadGrid(const FireSpreadConfig& config = FireSpreadConfig{});

    void Reset(const FireSpreadConfig& config);
    void SetConfig(const FireSpreadConfig& config);
    void FillUniform(float fuel, float moisture);
    void FillDefaultFuelBed();

    void SetWind(const Mathematics::Vector2& windVelocity);
    void SetFuel(std::uint32_t x, std::uint32_t y, float fuel);
    void SetMoisture(std::uint32_t x, std::uint32_t y, float moisture);
    void SetSmoke(std::uint32_t x, std::uint32_t y, float smoke);
    void SetHeat(std::uint32_t x, std::uint32_t y, float heat);
    void IgniteCell(std::uint32_t x, std::uint32_t y, float heat = 1.2f);
    void IgniteRadius(float centerX, float centerY, float radiusCells, float heat = 1.2f);
    void ApplyWaterRadius(float centerX, float centerY, float radiusCells, float moistureAmount);

    void Advance(float deltaSeconds);
    void StepFixed();

    void ExtractRenderInstances(std::vector<FireInstance>& outFlames,
                                std::vector<FireInstance>& outSmoke,
                                std::vector<EmberHopEvent>& outEmbers) const;

    FireSpreadStats ComputeStats() const;
    FireCell GetCell(std::uint32_t x, std::uint32_t y) const;
    Mathematics::Vector3 CellCenterWorld(std::uint32_t x, std::uint32_t y) const;

    const FireSpreadConfig& GetConfig() const { return m_Config; }
    std::uint32_t GetWidth() const { return m_Config.Width; }
    std::uint32_t GetHeight() const { return m_Config.Height; }
    std::uint64_t GetTickCount() const { return m_TickCount; }
    std::uint64_t GetTotalEmberHops() const { return m_TotalEmberHops; }
    const std::vector<EmberHopEvent>& GetLastEmberEvents() const { return m_LastEmberEvents; }

    static std::uint32_t HashState(std::uint32_t seed, std::uint64_t tick,
                                   std::uint32_t x, std::uint32_t y, std::uint32_t salt);

private:
    bool IsValidCell(std::uint32_t x, std::uint32_t y) const;
    std::size_t IndexOf(std::uint32_t x, std::uint32_t y) const;
    float SampleSmokeBilinear(float x, float y) const;
    void SanitizeConfig();

    FireSpreadConfig m_Config{};
    std::vector<FireCell> m_Front;
    std::vector<FireCell> m_Back;
    std::vector<EmberHopEvent> m_LastEmberEvents;
    float m_Accumulator = 0.0f;
    std::uint64_t m_TickCount = 0u;
    std::uint64_t m_TotalEmberHops = 0u;
};

} // namespace GameEngine::FireSimulation
