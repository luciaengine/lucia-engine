#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace GameEngine::Platform
{

/// Escalating thermal severity levels emitted by AdaptiveThermalGovernor.
enum class ThermalLevel : std::uint8_t
{
    Nominal = 0,
    Elevated = 1,
    High = 2,
    Emergency = 3,
};

/// Render-scale and frame-rate caps recommended for a single ThermalLevel.
struct ThermalPolicy
{
    /// Maximum recommended dynamic render scale in [0, 1].
    float RenderScaleCap = 1.0f;

    /// Maximum recommended frame rate in frames per second; 0 means uncapped.
    std::uint32_t FpsCap = 0u;
};

/// Configuration thresholds, dwell windows, and output policies for AdaptiveThermalGovernor.
struct ThermalGovernorConfig
{
    /// Predictive thermal headroom thresholds (0.0 = cool, 1.0 = throttling limit, >1.0 = over limit).
    float HeadroomElevatedThreshold = 0.72f;
    float HeadroomHighThreshold = 0.88f;
    float HeadroomEmergencyThreshold = 0.98f;
    float HeadroomHysteresis = 0.08f;

    /// Predictive GPU frame-time drift ratio thresholds (0.0 = baseline, 0.25 = +25% drift).
    float GpuDriftElevatedThreshold = 0.15f;
    float GpuDriftHighThreshold = 0.30f;
    float GpuDriftEmergencyThreshold = 0.50f;
    float GpuDriftHysteresis = 0.06f;

    /// Raw SoC/CPU/GPU temperature thresholds in degrees Celsius.
    float SocTempElevatedCelsius = 80.0f;
    float SocTempHighCelsius = 90.0f;
    float SocTempEmergencyCelsius = 97.0f;
    float SocTempHysteresisCelsius = 5.0f;

    /// Threshold reductions applied while discharging on battery or under battery saver mode.
    float BatteryHeadroomBias = 0.05f;
    float BatterySaverHeadroomBias = 0.08f;
    float BatteryGpuDriftBias = 0.03f;
    float BatterySaverGpuDriftBias = 0.05f;
    float BatterySocTempBiasCelsius = 3.0f;
    float BatterySaverSocTempBiasCelsius = 5.0f;

    /// Independent confirmation rules for discrete OS thermal status vs predictive signals.
    std::uint32_t DiscreteConfirmGenerations = 2u;
    double DiscreteEscalationDwellSeconds = 1.0;

    std::uint32_t PredictiveConfirmGenerations = 3u;
    double PredictiveEscalationDwellSeconds = 2.0;

    /// Cooldown confirmation required before stepping down one ThermalLevel.
    std::uint32_t CooldownConfirmGenerations = 3u;
    double CooldownDwellSeconds = 4.0;

    ThermalPolicy NominalPolicy{1.00f, 0u};
    ThermalPolicy ElevatedPolicy{0.85f, 60u};
    ThermalPolicy HighPolicy{0.70f, 45u};
    ThermalPolicy EmergencyPolicy{0.55f, 30u};
};

/// One telemetry snapshot fed to AdaptiveThermalGovernor::Update().
struct ThermalSample
{
    /// Monotonic caller timestamp in seconds. Non-finite values are rejected; rollbacks reset dwell.
    double TimestampSeconds = 0.0;

    /// Wrapping 32-bit sample generation. Identical values indicate cached OS readings.
    std::uint32_t Generation = 0u;

    /// Discrete OS thermal status when HasOsThermalStatus is true.
    ThermalLevel OsThermalStatus = ThermalLevel::Nominal;
    bool HasOsThermalStatus = false;

    /// Predictive normalized thermal headroom (0.0 = cool, 1.0 = throttling limit).
    float ThermalHeadroom = 0.0f;
    bool HasThermalHeadroom = false;

    /// Normalized GPU frame-time drift ratio relative to baseline (0.0 = no drift).
    float GpuDriftRatio = 0.0f;
    bool HasGpuDriftRatio = false;

    /// Maximum CPU/GPU/SoC temperature in degrees Celsius when HasSocTemperature is true.
    float SocTemperatureCelsius = 0.0f;
    bool HasSocTemperature = false;

    bool OnBattery = false;
    bool BatterySaverEnabled = false;

    /// System battery charge fraction in [0, 1] when HasBatteryFraction is true.
    float BatteryFraction = 1.0f;
    bool HasBatteryFraction = false;
};

/// Output produced by AdaptiveThermalGovernor without modifying rendering globals.
struct ThermalRecommendation
{
    ThermalLevel Level = ThermalLevel::Nominal;
    float RenderScaleCap = 1.0f;
    std::uint32_t FpsCap = 0u;
    bool BatteryBiasActive = false;
    bool DiscreteChannelTriggered = false;
    bool PredictiveChannelTriggered = false;
};

/// Deterministic thermal and battery governor state machine. Not internally synchronized; call from
/// a single owning thread or protect externally.
class AdaptiveThermalGovernor
{
  public:
    explicit AdaptiveThermalGovernor(const ThermalGovernorConfig& config = {}) noexcept;

    /// Advances the state machine with `sample` and returns the updated policy recommendation.
    [[nodiscard]] ThermalRecommendation Update(const ThermalSample& sample) noexcept;

    /// Resets thermal level, dwell channels, cooldown state, clock tracking, and diagnostic counts.
    void Reset() noexcept;

    [[nodiscard]] ThermalLevel GetLevel() const noexcept { return m_CurrentLevel; }
    [[nodiscard]] ThermalRecommendation GetRecommendation() const noexcept;
    [[nodiscard]] std::uint64_t GetClockRollbackCount() const noexcept { return m_ClockRollbackCount; }
    [[nodiscard]] std::uint64_t GetInvalidSampleCount() const noexcept { return m_InvalidSampleCount; }
    [[nodiscard]] const ThermalGovernorConfig& GetConfig() const noexcept { return m_Config; }

  private:
    static constexpr std::size_t kEscalationLevelCount = 3u;

    struct LevelDwell
    {
        bool Active = false;
        std::uint32_t ConfirmedGenerations = 0u;
        std::uint32_t LastGeneration = 0u;
        double DwellSeconds = 0.0;
        double LastTimestampSeconds = 0.0;
    };

    struct ChannelState
    {
        std::array<LevelDwell, kEscalationLevelCount> Levels{};
        ThermalLevel LastObservedLevel = ThermalLevel::Nominal;
        bool HasObserved = false;
    };

    void ResetDwellAndCooldown() noexcept;
    [[nodiscard]] ThermalPolicy PolicyForLevel(ThermalLevel level) const noexcept;
    [[nodiscard]] ThermalLevel EvaluatePredictiveLevel(const ThermalSample& sample,
                                                       bool hasHeadroom,
                                                       bool hasGpuDrift,
                                                       bool hasSocTemp,
                                                       float headroomBias,
                                                       float gpuDriftBias,
                                                       float socTempBias) const noexcept;
    [[nodiscard]] bool PredictiveAllowsCooldown(const ThermalSample& sample,
                                                bool hasHeadroom,
                                                bool hasGpuDrift,
                                                bool hasSocTemp,
                                                float headroomBias,
                                                float gpuDriftBias,
                                                float socTempBias) const noexcept;
    [[nodiscard]] ThermalLevel UpdateChannel(ChannelState& channel,
                                             ThermalLevel rawLevel,
                                             std::uint32_t generation,
                                             double timestampSeconds,
                                             std::uint32_t requiredGenerations,
                                             double requiredDwellSeconds) noexcept;

    ThermalGovernorConfig m_Config{};
    ThermalLevel m_CurrentLevel = ThermalLevel::Nominal;
    ChannelState m_DiscreteChannel{};
    ChannelState m_PredictiveChannel{};
    LevelDwell m_Cooldown{};
    double m_LastTimestampSeconds = 0.0;
    bool m_HasLastTimestamp = false;
    bool m_BatteryBiasActive = false;
    bool m_DiscreteChannelTriggered = false;
    bool m_PredictiveChannelTriggered = false;
    std::uint64_t m_ClockRollbackCount = 0u;
    std::uint64_t m_InvalidSampleCount = 0u;
};

/// Reads available OS thermal and battery signals into `outSample` with a steady-clock timestamp.
/// Returns true when at least one platform signal was successfully read.
[[nodiscard]] bool SamplePlatformThermal(ThermalSample& outSample) noexcept;

} // namespace GameEngine::Platform
