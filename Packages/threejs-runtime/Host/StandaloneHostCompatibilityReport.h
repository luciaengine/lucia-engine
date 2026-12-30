#pragma once

#include "StandaloneHostOptions.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

/// Overall compatibility status evaluated from GPU features, fallbacks, and runtime errors.
enum class CompatibilityVerdict : uint8_t
{
    Ok = 0,
    Limited = 1,
    Blocked = 2,
    Failed = 3
};

/// Single GPU feature negotiation record.
struct CompatibilityFeatureRecord
{
    std::string Name;
    bool Required = false;
    bool Requested = true;
    bool Granted = false;
};

/// Single GPU limit record.
struct CompatibilityLimitRecord
{
    std::string Name;
    uint64_t Requested = 0;
    uint64_t Granted = 0;
};

/// Deduplicated diagnostic message with occurrence count.
struct CompatibilityMessageRecord
{
    std::string Message;
    uint32_t Count = 1;
};

/// Privacy-scrubbed compatibility report summarizing GPU capabilities, fallbacks, and diagnostics.
class StandaloneHostCompatibilityReport
{
public:
    /// Redacts home paths, email addresses, URL credentials, and URL query strings.
    static std::string ScrubSensitiveText(std::string_view text);

    /// Returns the lowercase canonical string for a compatibility verdict.
    static std::string_view VerdictToString(CompatibilityVerdict verdict);

    void SetRendererSelection(const HostRendererSelection& selection);
    void SetDeviceInfo(std::string_view apiName,
                       std::string_view gpuName,
                       uint64_t dedicatedMemoryBytes,
                       bool hardwareRayQuery);
    void SetStartupPipelineMs(double firstPipelinesMs, uint64_t pipelineCacheHits);
    void RecordFeature(std::string_view name, bool required, bool requested, bool granted);
    void RecordLimit(std::string_view name, uint64_t requested, uint64_t granted);
    void AddWarning(std::string_view message);
    void AddError(std::string_view message, bool fatal = false);

    CompatibilityVerdict EvaluateVerdict() const;
    std::string FormatText() const;
    std::string FormatJson() const;

    const std::vector<CompatibilityMessageRecord>& Warnings() const { return m_Warnings; }
    const std::vector<CompatibilityMessageRecord>& Errors() const { return m_Errors; }
    const std::vector<CompatibilityFeatureRecord>& Features() const { return m_Features; }
    const std::vector<CompatibilityLimitRecord>& Limits() const { return m_Limits; }

private:
    static void AppendDeduplicated(std::vector<CompatibilityMessageRecord>& target, std::string_view message);

    HostRendererSelection m_Selection{};
    std::string m_ApiName;
    std::string m_GpuName;
    uint64_t m_DedicatedMemoryBytes = 0;
    bool m_HardwareRayQuery = false;
    double m_FirstPipelinesMs = 0.0;
    uint64_t m_PipelineCacheHits = 0;
    bool m_HasFatalError = false;
    std::vector<CompatibilityFeatureRecord> m_Features;
    std::vector<CompatibilityLimitRecord> m_Limits;
    std::vector<CompatibilityMessageRecord> m_Warnings;
    std::vector<CompatibilityMessageRecord> m_Errors;
};

} // namespace GameEngine::ThreeJsRuntime
