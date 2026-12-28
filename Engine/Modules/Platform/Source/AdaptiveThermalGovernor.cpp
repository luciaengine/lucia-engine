#include "Platform/AdaptiveThermalGovernor.h"

#include "Mathematics/Interpolation.h"
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <string_view>
#include <unistd.h>
#endif

namespace GameEngine::Platform
{

#if defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)
namespace Detail
{
bool SampleAppleThermalPlatform(ThermalSample& outSample) noexcept;
} // namespace Detail
#endif

namespace
{

// Half-space unsigned comparison avoids signed overflow UB across 32-bit generation wraparound.
bool IsGenerationNewer(std::uint32_t candidate, std::uint32_t reference) noexcept
{
    constexpr std::uint32_t kHalfSpace = 0x80000000u;
    const std::uint32_t delta = candidate - reference;
    return delta != 0u && delta < kHalfSpace;
}

ThermalLevel LevelFromEscalationIndex(std::size_t index) noexcept
{
    return static_cast<ThermalLevel>(static_cast<std::uint8_t>(index + 1u));
}

float EffectiveThreshold(float baseThreshold, float bias) noexcept
{
    return std::max(0.0f, baseThreshold - std::max(0.0f, bias));
}

ThermalLevel ClassifyScalar(float value,
                            float elevatedThreshold,
                            float highThreshold,
                            float emergencyThreshold,
                            float bias) noexcept
{
    if (value >= EffectiveThreshold(emergencyThreshold, bias))
        return ThermalLevel::Emergency;
    if (value >= EffectiveThreshold(highThreshold, bias))
        return ThermalLevel::High;
    if (value >= EffectiveThreshold(elevatedThreshold, bias))
        return ThermalLevel::Elevated;
    return ThermalLevel::Nominal;
}

float ExitThresholdForLevel(ThermalLevel currentLevel,
                            float elevatedThreshold,
                            float highThreshold,
                            float emergencyThreshold,
                            float bias,
                            float hysteresis) noexcept
{
    float baseThreshold = elevatedThreshold;
    if (currentLevel == ThermalLevel::High)
        baseThreshold = highThreshold;
    else if (currentLevel == ThermalLevel::Emergency)
        baseThreshold = emergencyThreshold;
    return std::max(0.0f, EffectiveThreshold(baseThreshold, bias) - std::max(0.0f, hysteresis));
}

#if defined(__linux__) && !defined(__EMSCRIPTEN__)

bool BuildSysfsPath(char (&outBuffer)[512],
                    std::string_view directoryPrefix,
                    std::string_view entryName,
                    std::string_view attributeSuffix) noexcept
{
    constexpr std::size_t kMaxLength = sizeof(outBuffer) - 1u;
    const std::size_t prefixSize = directoryPrefix.size();
    const std::size_t entrySize = entryName.size();
    const std::size_t suffixSize = attributeSuffix.size();
    if (prefixSize > kMaxLength || suffixSize > kMaxLength - prefixSize ||
        entrySize > kMaxLength - prefixSize - suffixSize)
    {
        return false;
    }
    if (prefixSize > 0u)
        std::memcpy(outBuffer, directoryPrefix.data(), prefixSize);
    if (entrySize > 0u)
        std::memcpy(outBuffer + prefixSize, entryName.data(), entrySize);
    if (suffixSize > 0u)
        std::memcpy(outBuffer + prefixSize + entrySize, attributeSuffix.data(), suffixSize);
    outBuffer[prefixSize + entrySize + suffixSize] = '\0';
    return true;
}

std::size_t ReadPosixSmallFile(const char* path, char* outBuffer, std::size_t capacity) noexcept
{
    if (path == nullptr || outBuffer == nullptr || capacity <= 1u)
        return 0u;
    const int descriptor = ::open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0)
        return 0u;

    std::size_t totalRead = 0u;
    while (totalRead + 1u < capacity)
    {
        const ssize_t count = ::read(descriptor, outBuffer + totalRead, capacity - 1u - totalRead);
        if (count > 0)
        {
            totalRead += static_cast<std::size_t>(count);
            continue;
        }
        if (count < 0 && errno == EINTR)
            continue;
        break;
    }
    ::close(descriptor);
    outBuffer[totalRead] = '\0';
    return totalRead;
}

bool IsComputeThermalZoneType(std::string_view zoneType) noexcept
{
    constexpr std::string_view kExcludedTokens[] = {
        "nvme", "wifi", "iwlwifi", "bat", "chg", "charger", "ambient",
    };
    for (const std::string_view excluded : kExcludedTokens)
    {
        if (ContainsIgnoreCase(zoneType, excluded))
            return false;
    }

    constexpr std::string_view kIncludedTokens[] = {
        "cpu", "gpu", "soc", "apu", "x86_pkg_temp", "k10temp", "coretemp", "amdgpu",
        "tcpu", "tsens", "package", "die", "cluster", "bigcore", "littlecore", "edge", "junction",
    };
    for (const std::string_view included : kIncludedTokens)
    {
        if (ContainsIgnoreCase(zoneType, included))
            return true;
    }
    return false;
}

bool SampleLinuxThermalZones(ThermalSample& outSample) noexcept
{
    DIR* directory = ::opendir("/sys/class/thermal");
    if (directory == nullptr)
        return false;

    constexpr std::int64_t kMinValidMillidegrees = -40000;
    constexpr std::int64_t kMaxValidMillidegrees = 150000;
    bool foundAny = false;
    std::int64_t maxMillidegrees = kMinValidMillidegrees;

    while (const dirent* entry = ::readdir(directory))
    {
        const std::string_view entryName(entry->d_name);
        if (!entryName.starts_with("thermal_zone"))
            continue;

        char typePath[512];
        if (!BuildSysfsPath(typePath, "/sys/class/thermal/", entryName, "/type"))
            continue;

        char typeBuffer[128];
        const std::size_t typeBytes = ReadPosixSmallFile(typePath, typeBuffer, sizeof(typeBuffer));
        if (typeBytes == 0u)
            continue;

        const std::string_view zoneType = TrimWhitespaceView(std::string_view(typeBuffer, typeBytes));
        if (!IsComputeThermalZoneType(zoneType))
            continue;

        char tempPath[512];
        if (!BuildSysfsPath(tempPath, "/sys/class/thermal/", entryName, "/temp"))
            continue;

        char tempBuffer[64];
        const std::size_t tempBytes = ReadPosixSmallFile(tempPath, tempBuffer, sizeof(tempBuffer));
        if (tempBytes == 0u)
            continue;

        const auto parsedTemp = ParseInt(TrimWhitespaceView(std::string_view(tempBuffer, tempBytes)));
        if (!parsedTemp.has_value() || *parsedTemp <= kMinValidMillidegrees ||
            *parsedTemp > kMaxValidMillidegrees)
        {
            continue;
        }

        if (!foundAny || *parsedTemp > maxMillidegrees)
        {
            maxMillidegrees = *parsedTemp;
            foundAny = true;
        }
    }

    ::closedir(directory);
    if (!foundAny)
        return false;

    outSample.SocTemperatureCelsius = static_cast<float>(maxMillidegrees) * 0.001f;
    outSample.HasSocTemperature = true;
    return true;
}

bool SampleLinuxBattery(ThermalSample& outSample) noexcept
{
    DIR* directory = ::opendir("/sys/class/power_supply");
    if (directory == nullptr)
        return false;

    bool foundBattery = false;
    bool anyDischarging = false;
    bool hasFraction = false;
    float minFraction = 1.0f;

    while (const dirent* entry = ::readdir(directory))
    {
        const std::string_view entryName(entry->d_name);
        if (entryName == "." || entryName == "..")
            continue;

        char typePath[512];
        if (!BuildSysfsPath(typePath, "/sys/class/power_supply/", entryName, "/type"))
            continue;

        char typeBuffer[64];
        const std::size_t typeBytes = ReadPosixSmallFile(typePath, typeBuffer, sizeof(typeBuffer));
        if (typeBytes == 0u)
            continue;

        const std::string_view supplyType = TrimWhitespaceView(std::string_view(typeBuffer, typeBytes));
        if (!EqualsIgnoreCase(supplyType, "Battery"))
            continue;

        // Ignore peripheral batteries (controllers, mice, headsets) that report scope "Device".
        char scopePath[512];
        if (BuildSysfsPath(scopePath, "/sys/class/power_supply/", entryName, "/scope"))
        {
            char scopeBuffer[64];
            const std::size_t scopeBytes = ReadPosixSmallFile(scopePath, scopeBuffer, sizeof(scopeBuffer));
            if (scopeBytes > 0u)
            {
                const std::string_view scopeText =
                    TrimWhitespaceView(std::string_view(scopeBuffer, scopeBytes));
                if (EqualsIgnoreCase(scopeText, "Device"))
                    continue;
            }
        }

        foundBattery = true;

        char statusPath[512];
        if (BuildSysfsPath(statusPath, "/sys/class/power_supply/", entryName, "/status"))
        {
            char statusBuffer[64];
            const std::size_t statusBytes = ReadPosixSmallFile(statusPath, statusBuffer, sizeof(statusBuffer));
            if (statusBytes > 0u)
            {
                const std::string_view statusText =
                    TrimWhitespaceView(std::string_view(statusBuffer, statusBytes));
                if (EqualsIgnoreCase(statusText, "Discharging"))
                    anyDischarging = true;
            }
        }

        char capacityPath[512];
        if (BuildSysfsPath(capacityPath, "/sys/class/power_supply/", entryName, "/capacity"))
        {
            char capacityBuffer[64];
            const std::size_t capacityBytes =
                ReadPosixSmallFile(capacityPath, capacityBuffer, sizeof(capacityBuffer));
            if (capacityBytes > 0u)
            {
                const auto parsedPercent =
                    ParseInt(TrimWhitespaceView(std::string_view(capacityBuffer, capacityBytes)));
                if (parsedPercent.has_value() && *parsedPercent >= 0 && *parsedPercent <= 100)
                {
                    const float fraction = Math::Clamp01(static_cast<float>(*parsedPercent) * 0.01f);
                    minFraction = hasFraction ? std::min(minFraction, fraction) : fraction;
                    hasFraction = true;
                }
            }
        }
    }

    ::closedir(directory);
    if (!foundBattery)
        return false;

    outSample.OnBattery = anyDischarging;
    if (hasFraction)
    {
        outSample.BatteryFraction = minFraction;
        outSample.HasBatteryFraction = true;
    }
    return true;
}

#endif // __linux__ && !__EMSCRIPTEN__

} // namespace

AdaptiveThermalGovernor::AdaptiveThermalGovernor(const ThermalGovernorConfig& config) noexcept
    : m_Config(config)
{
}

void AdaptiveThermalGovernor::Reset() noexcept
{
    m_CurrentLevel = ThermalLevel::Nominal;
    ResetDwellAndCooldown();
    m_LastTimestampSeconds = 0.0;
    m_HasLastTimestamp = false;
    m_BatteryBiasActive = false;
    m_DiscreteChannelTriggered = false;
    m_PredictiveChannelTriggered = false;
    m_ClockRollbackCount = 0u;
    m_InvalidSampleCount = 0u;
}

void AdaptiveThermalGovernor::ResetDwellAndCooldown() noexcept
{
    m_DiscreteChannel = ChannelState{};
    m_PredictiveChannel = ChannelState{};
    m_Cooldown = LevelDwell{};
}

ThermalPolicy AdaptiveThermalGovernor::PolicyForLevel(ThermalLevel level) const noexcept
{
    switch (level)
    {
    case ThermalLevel::Nominal:
        return m_Config.NominalPolicy;
    case ThermalLevel::Elevated:
        return m_Config.ElevatedPolicy;
    case ThermalLevel::High:
        return m_Config.HighPolicy;
    case ThermalLevel::Emergency:
        return m_Config.EmergencyPolicy;
    }
    return m_Config.NominalPolicy;
}

ThermalRecommendation AdaptiveThermalGovernor::GetRecommendation() const noexcept
{
    const ThermalPolicy policy = PolicyForLevel(m_CurrentLevel);
    ThermalRecommendation recommendation;
    recommendation.Level = m_CurrentLevel;
    recommendation.RenderScaleCap = Math::Clamp01(policy.RenderScaleCap);
    recommendation.FpsCap = policy.FpsCap;
    recommendation.BatteryBiasActive = m_BatteryBiasActive;
    recommendation.DiscreteChannelTriggered = m_DiscreteChannelTriggered;
    recommendation.PredictiveChannelTriggered = m_PredictiveChannelTriggered;
    return recommendation;
}

ThermalLevel AdaptiveThermalGovernor::EvaluatePredictiveLevel(const ThermalSample& sample,
                                                              bool hasHeadroom,
                                                              bool hasGpuDrift,
                                                              bool hasSocTemp,
                                                              float headroomBias,
                                                              float gpuDriftBias,
                                                              float socTempBias) const noexcept
{
    ThermalLevel maxLevel = ThermalLevel::Nominal;
    if (hasHeadroom)
    {
        maxLevel = std::max(maxLevel, ClassifyScalar(sample.ThermalHeadroom,
                                                     m_Config.HeadroomElevatedThreshold,
                                                     m_Config.HeadroomHighThreshold,
                                                     m_Config.HeadroomEmergencyThreshold,
                                                     headroomBias));
    }
    if (hasGpuDrift)
    {
        maxLevel = std::max(maxLevel, ClassifyScalar(sample.GpuDriftRatio,
                                                     m_Config.GpuDriftElevatedThreshold,
                                                     m_Config.GpuDriftHighThreshold,
                                                     m_Config.GpuDriftEmergencyThreshold,
                                                     gpuDriftBias));
    }
    if (hasSocTemp)
    {
        maxLevel = std::max(maxLevel, ClassifyScalar(sample.SocTemperatureCelsius,
                                                     m_Config.SocTempElevatedCelsius,
                                                     m_Config.SocTempHighCelsius,
                                                     m_Config.SocTempEmergencyCelsius,
                                                     socTempBias));
    }
    return maxLevel;
}

bool AdaptiveThermalGovernor::PredictiveAllowsCooldown(const ThermalSample& sample,
                                                       bool hasHeadroom,
                                                       bool hasGpuDrift,
                                                       bool hasSocTemp,
                                                       float headroomBias,
                                                       float gpuDriftBias,
                                                       float socTempBias) const noexcept
{
    if (hasHeadroom)
    {
        const float exitHeadroom = ExitThresholdForLevel(m_CurrentLevel,
                                                         m_Config.HeadroomElevatedThreshold,
                                                         m_Config.HeadroomHighThreshold,
                                                         m_Config.HeadroomEmergencyThreshold,
                                                         headroomBias,
                                                         m_Config.HeadroomHysteresis);
        if (sample.ThermalHeadroom > exitHeadroom)
            return false;
    }
    if (hasGpuDrift)
    {
        const float exitDrift = ExitThresholdForLevel(m_CurrentLevel,
                                                      m_Config.GpuDriftElevatedThreshold,
                                                      m_Config.GpuDriftHighThreshold,
                                                      m_Config.GpuDriftEmergencyThreshold,
                                                      gpuDriftBias,
                                                      m_Config.GpuDriftHysteresis);
        if (sample.GpuDriftRatio > exitDrift)
            return false;
    }
    if (hasSocTemp)
    {
        const float exitTemp = ExitThresholdForLevel(m_CurrentLevel,
                                                     m_Config.SocTempElevatedCelsius,
                                                     m_Config.SocTempHighCelsius,
                                                     m_Config.SocTempEmergencyCelsius,
                                                     socTempBias,
                                                     m_Config.SocTempHysteresisCelsius);
        if (sample.SocTemperatureCelsius > exitTemp)
            return false;
    }
    return true;
}

ThermalLevel AdaptiveThermalGovernor::UpdateChannel(ChannelState& channel,
                                                    ThermalLevel rawLevel,
                                                    std::uint32_t generation,
                                                    double timestampSeconds,
                                                    std::uint32_t requiredGenerations,
                                                    double requiredDwellSeconds) noexcept
{
    channel.HasObserved = true;
    channel.LastObservedLevel = rawLevel;

    const std::uint32_t minGenerations = std::max(1u, requiredGenerations);
    const double minDwell = std::max(0.0, requiredDwellSeconds);
    ThermalLevel confirmedLevel = ThermalLevel::Nominal;

    for (std::size_t levelIndex = 0u; levelIndex < kEscalationLevelCount; ++levelIndex)
    {
        const ThermalLevel candidateLevel = LevelFromEscalationIndex(levelIndex);
        LevelDwell& dwell = channel.Levels[levelIndex];
        if (rawLevel < candidateLevel)
        {
            dwell = LevelDwell{};
            continue;
        }

        if (!dwell.Active)
        {
            dwell.Active = true;
            dwell.ConfirmedGenerations = 1u;
            dwell.LastGeneration = generation;
            dwell.DwellSeconds = 0.0;
            dwell.LastTimestampSeconds = timestampSeconds;
        }
        else if (IsGenerationNewer(generation, dwell.LastGeneration))
        {
            dwell.DwellSeconds += timestampSeconds - dwell.LastTimestampSeconds;
            dwell.LastTimestampSeconds = timestampSeconds;
            dwell.LastGeneration = generation;
            if (dwell.ConfirmedGenerations < std::numeric_limits<std::uint32_t>::max())
                ++dwell.ConfirmedGenerations;
        }

        if (dwell.ConfirmedGenerations >= minGenerations && dwell.DwellSeconds >= minDwell)
            confirmedLevel = candidateLevel;
    }

    return confirmedLevel;
}

ThermalRecommendation AdaptiveThermalGovernor::Update(const ThermalSample& sample) noexcept
{
    if (!std::isfinite(sample.TimestampSeconds))
    {
        ++m_InvalidSampleCount;
        return GetRecommendation();
    }

    if (m_HasLastTimestamp && sample.TimestampSeconds < m_LastTimestampSeconds)
    {
        ++m_ClockRollbackCount;
        ResetDwellAndCooldown();
        m_LastTimestampSeconds = sample.TimestampSeconds;
        m_HasLastTimestamp = true;
        return GetRecommendation();
    }

    m_LastTimestampSeconds = sample.TimestampSeconds;
    m_HasLastTimestamp = true;

    bool hasDiscrete = false;
    ThermalLevel discreteLevel = ThermalLevel::Nominal;
    if (sample.HasOsThermalStatus)
    {
        const auto rawStatus = static_cast<std::uint8_t>(sample.OsThermalStatus);
        if (rawStatus <= static_cast<std::uint8_t>(ThermalLevel::Emergency))
        {
            hasDiscrete = true;
            discreteLevel = sample.OsThermalStatus;
        }
        else
        {
            ++m_InvalidSampleCount;
        }
    }

    bool hasHeadroom = false;
    if (sample.HasThermalHeadroom)
    {
        if (std::isfinite(sample.ThermalHeadroom))
            hasHeadroom = true;
        else
            ++m_InvalidSampleCount;
    }

    bool hasGpuDrift = false;
    if (sample.HasGpuDriftRatio)
    {
        if (std::isfinite(sample.GpuDriftRatio))
            hasGpuDrift = true;
        else
            ++m_InvalidSampleCount;
    }

    bool hasSocTemp = false;
    if (sample.HasSocTemperature)
    {
        if (std::isfinite(sample.SocTemperatureCelsius))
            hasSocTemp = true;
        else
            ++m_InvalidSampleCount;
    }

    if (sample.HasBatteryFraction && !std::isfinite(sample.BatteryFraction))
        ++m_InvalidSampleCount;

    const bool hasPredictive = hasHeadroom || hasGpuDrift || hasSocTemp;
    if (!hasDiscrete && !hasPredictive)
        return GetRecommendation();

    const bool batteryBiasActive = sample.OnBattery || sample.BatterySaverEnabled;
    m_BatteryBiasActive = batteryBiasActive;

    const float headroomBias =
        (sample.OnBattery ? m_Config.BatteryHeadroomBias : 0.0f) +
        (sample.BatterySaverEnabled ? m_Config.BatterySaverHeadroomBias : 0.0f);
    const float gpuDriftBias =
        (sample.OnBattery ? m_Config.BatteryGpuDriftBias : 0.0f) +
        (sample.BatterySaverEnabled ? m_Config.BatterySaverGpuDriftBias : 0.0f);
    const float socTempBias =
        (sample.OnBattery ? m_Config.BatterySocTempBiasCelsius : 0.0f) +
        (sample.BatterySaverEnabled ? m_Config.BatterySaverSocTempBiasCelsius : 0.0f);

    ThermalLevel confirmedDiscrete = ThermalLevel::Nominal;
    if (hasDiscrete)
    {
        confirmedDiscrete = UpdateChannel(m_DiscreteChannel,
                                          discreteLevel,
                                          sample.Generation,
                                          sample.TimestampSeconds,
                                          m_Config.DiscreteConfirmGenerations,
                                          m_Config.DiscreteEscalationDwellSeconds);
    }

    ThermalLevel confirmedPredictive = ThermalLevel::Nominal;
    if (hasPredictive)
    {
        const ThermalLevel predictiveRawLevel = EvaluatePredictiveLevel(sample,
                                                                        hasHeadroom,
                                                                        hasGpuDrift,
                                                                        hasSocTemp,
                                                                        headroomBias,
                                                                        gpuDriftBias,
                                                                        socTempBias);
        confirmedPredictive = UpdateChannel(m_PredictiveChannel,
                                            predictiveRawLevel,
                                            sample.Generation,
                                            sample.TimestampSeconds,
                                            m_Config.PredictiveConfirmGenerations,
                                            m_Config.PredictiveEscalationDwellSeconds);
    }

    const ThermalLevel highestConfirmed = std::max(confirmedDiscrete, confirmedPredictive);
    if (highestConfirmed > m_CurrentLevel)
    {
        m_CurrentLevel = highestConfirmed;
        m_Cooldown = LevelDwell{};
    }
    else if (m_CurrentLevel > ThermalLevel::Nominal)
    {
        const bool discreteAllowsCooldown = hasDiscrete
                                                ? (discreteLevel < m_CurrentLevel)
                                                : (!m_DiscreteChannel.HasObserved ||
                                                   m_DiscreteChannel.LastObservedLevel < m_CurrentLevel);
        const bool predictiveAllowsCooldown =
            hasPredictive
                ? PredictiveAllowsCooldown(sample,
                                           hasHeadroom,
                                           hasGpuDrift,
                                           hasSocTemp,
                                           headroomBias,
                                           gpuDriftBias,
                                           socTempBias)
                : (!m_PredictiveChannel.HasObserved ||
                   m_PredictiveChannel.LastObservedLevel < m_CurrentLevel);

        if (discreteAllowsCooldown && predictiveAllowsCooldown)
        {
            if (!m_Cooldown.Active)
            {
                m_Cooldown.Active = true;
                m_Cooldown.ConfirmedGenerations = 1u;
                m_Cooldown.LastGeneration = sample.Generation;
                m_Cooldown.DwellSeconds = 0.0;
                m_Cooldown.LastTimestampSeconds = sample.TimestampSeconds;
            }
            else if (IsGenerationNewer(sample.Generation, m_Cooldown.LastGeneration))
            {
                m_Cooldown.DwellSeconds += sample.TimestampSeconds - m_Cooldown.LastTimestampSeconds;
                m_Cooldown.LastTimestampSeconds = sample.TimestampSeconds;
                m_Cooldown.LastGeneration = sample.Generation;
                if (m_Cooldown.ConfirmedGenerations < std::numeric_limits<std::uint32_t>::max())
                    ++m_Cooldown.ConfirmedGenerations;
            }

            const std::uint32_t minCooldownGenerations = std::max(1u, m_Config.CooldownConfirmGenerations);
            const double minCooldownDwell = std::max(0.0, m_Config.CooldownDwellSeconds);
            if (m_Cooldown.ConfirmedGenerations >= minCooldownGenerations &&
                m_Cooldown.DwellSeconds >= minCooldownDwell)
            {
                m_CurrentLevel = static_cast<ThermalLevel>(static_cast<std::uint8_t>(m_CurrentLevel) - 1u);
                m_Cooldown = LevelDwell{};
            }
        }
        else
        {
            m_Cooldown = LevelDwell{};
        }
    }

    if (m_CurrentLevel == ThermalLevel::Nominal)
    {
        m_DiscreteChannelTriggered = false;
        m_PredictiveChannelTriggered = false;
    }
    else
    {
        m_DiscreteChannelTriggered =
            m_DiscreteChannel.HasObserved && m_DiscreteChannel.LastObservedLevel >= m_CurrentLevel;
        m_PredictiveChannelTriggered =
            m_PredictiveChannel.HasObserved && m_PredictiveChannel.LastObservedLevel >= m_CurrentLevel;
    }

    // Keep attribution consistent if both channels report lower than current during cooldown dwell.
    if (highestConfirmed == m_CurrentLevel && m_CurrentLevel > ThermalLevel::Nominal)
    {
        m_DiscreteChannelTriggered = confirmedDiscrete == m_CurrentLevel;
        m_PredictiveChannelTriggered = confirmedPredictive == m_CurrentLevel;
    }

    return GetRecommendation();
}

bool SamplePlatformThermal(ThermalSample& outSample) noexcept
{
    static std::atomic<std::uint32_t> s_NextGeneration{0u};
    outSample = ThermalSample{};
    outSample.TimestampSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();

    bool sampled = false;
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    // Direct POSIX sysfs reads cover desktop Linux and readable mobile zones; callers on API 30+
    // mobile targets may supply discrete status/headroom via Update() from native thermal managers.
    const bool hasThermal = SampleLinuxThermalZones(outSample);
    const bool hasBattery = SampleLinuxBattery(outSample);
    sampled = hasThermal || hasBattery;
#elif defined(__APPLE__) && !defined(GE_PLATFORM_MOBILE)
    sampled = Detail::SampleAppleThermalPlatform(outSample);
#elif defined(_WIN32)
    SYSTEM_POWER_STATUS powerStatus{};
    if (::GetSystemPowerStatus(&powerStatus) != FALSE)
    {
        outSample.OnBattery = powerStatus.ACLineStatus == 0;
        outSample.BatterySaverEnabled = (powerStatus.SystemStatusFlag & 1u) != 0u;
        if (powerStatus.BatteryLifePercent <= 100u)
        {
            outSample.BatteryFraction = Math::Clamp01(static_cast<float>(powerStatus.BatteryLifePercent) * 0.01f);
            outSample.HasBatteryFraction = true;
        }
        sampled = true;
    }
#endif

    if (sampled)
        outSample.Generation = s_NextGeneration.fetch_add(1u, std::memory_order_relaxed) + 1u;
    return sampled;
}

} // namespace GameEngine::Platform
