#include "StandaloneHostCompatibilityReport.h"

#include "Types/FormatNumber.h"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

bool IsPathSegmentEnd(char c)
{
    return c == '/' || c == '\\' || std::isspace(static_cast<unsigned char>(c)) || c == '"' || c == '\'' ||
           c == ')' || c == ']' || c == ',' || c == ';' || c == ':';
}

bool IsEmailChar(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '+' || c == '-' || c == '%';
}

bool MatchesCaseInsensitiveAt(std::string_view text, size_t pos, std::string_view prefix)
{
    if (pos + prefix.size() > text.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(text[pos + i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i])))
        {
            return false;
        }
    }
    return true;
}

std::string ScrubHomePaths(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size())
    {
        if (input.compare(i, 7, "/Users/") == 0 || input.compare(i, 6, "/home/") == 0)
        {
            const size_t prefixLen = (input[i + 1] == 'U') ? 7u : 6u;
            out.append(input.data() + i, prefixLen);
            out.append("<user>");
            i += prefixLen;
            while (i < input.size() && !IsPathSegmentEnd(input[i]))
                ++i;
            continue;
        }

        // Windows drive-letter Users path (e.g. C:\Users\name or C:/Users/name).
        if (i + 9 <= input.size() && std::isalpha(static_cast<unsigned char>(input[i])) && input[i + 1] == ':' &&
            (input[i + 2] == '\\' || input[i + 2] == '/') && MatchesCaseInsensitiveAt(input, i + 3, "Users") &&
            (input[i + 8] == '\\' || input[i + 8] == '/'))
        {
            out.append(input.data() + i, 9u);
            out.append("<user>");
            i += 9u;
            while (i < input.size() && !IsPathSegmentEnd(input[i]))
                ++i;
            continue;
        }

        out.push_back(input[i]);
        ++i;
    }
    return out;
}

std::string ScrubUrlCredentialsAndQueries(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size())
    {
        if (input.compare(i, 3, "://") == 0)
        {
            out.append("://");
            i += 3;
            const size_t urlStart = i;
            size_t urlEnd = i;
            while (urlEnd < input.size() && !std::isspace(static_cast<unsigned char>(input[urlEnd])) &&
                   input[urlEnd] != '"' && input[urlEnd] != '\'' && input[urlEnd] != ')' && input[urlEnd] != ']')
            {
                ++urlEnd;
            }
            const std::string_view urlBody = input.substr(urlStart, urlEnd - urlStart);
            const size_t atPos = urlBody.find('@');
            const size_t slashPos = urlBody.find('/');
            size_t bodyStart = 0;
            if (atPos != std::string_view::npos && (slashPos == std::string_view::npos || atPos < slashPos))
            {
                out.append("<redacted>@");
                bodyStart = atPos + 1;
            }
            const std::string_view remainder = urlBody.substr(bodyStart);
            const size_t qPos = remainder.find('?');
            if (qPos != std::string_view::npos)
            {
                out.append(remainder.substr(0, qPos));
                out.append("?<redacted>");
                const size_t hashPos = remainder.find('#', qPos);
                if (hashPos != std::string_view::npos)
                    out.append(remainder.substr(hashPos));
            }
            else
            {
                out.append(remainder);
            }
            i = urlEnd;
            continue;
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

std::string ScrubEmails(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    size_t i = 0;
    while (i < input.size())
    {
        if (IsEmailChar(input[i]))
        {
            size_t end = i;
            while (end < input.size() && IsEmailChar(input[end]))
                ++end;
            if (end < input.size() && input[end] == '@' && end > i)
            {
                size_t domEnd = end + 1;
                bool hasDot = false;
                while (domEnd < input.size() && (IsEmailChar(input[domEnd]) && input[domEnd] != '+' && input[domEnd] != '%'))
                {
                    if (input[domEnd] == '.')
                        hasDot = true;
                    ++domEnd;
                }
                if (hasDot && domEnd > end + 3 && input[domEnd - 1] != '.')
                {
                    out.append("<email>");
                    i = domEnd;
                    continue;
                }
            }
            out.append(input.data() + i, end - i);
            i = end;
            continue;
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

} // namespace

std::string StandaloneHostCompatibilityReport::ScrubSensitiveText(std::string_view text)
{
    std::string scrubbed = ScrubHomePaths(text);
    scrubbed = ScrubUrlCredentialsAndQueries(scrubbed);
    scrubbed = ScrubEmails(scrubbed);
    return scrubbed;
}

std::string_view StandaloneHostCompatibilityReport::VerdictToString(CompatibilityVerdict verdict)
{
    switch (verdict)
    {
    case CompatibilityVerdict::Ok: return "ok";
    case CompatibilityVerdict::Limited: return "limited";
    case CompatibilityVerdict::Blocked: return "blocked";
    case CompatibilityVerdict::Failed: return "failed";
    }
    return "failed";
}

void StandaloneHostCompatibilityReport::SetRendererSelection(const HostRendererSelection& selection)
{
    m_Selection = selection;
    m_Selection.Reason = ScrubSensitiveText(selection.Reason);
}

void StandaloneHostCompatibilityReport::SetDeviceInfo(std::string_view apiName,
                                                      std::string_view gpuName,
                                                      uint64_t dedicatedMemoryBytes,
                                                      bool hardwareRayQuery)
{
    m_ApiName = ScrubSensitiveText(apiName);
    m_GpuName = ScrubSensitiveText(gpuName);
    m_DedicatedMemoryBytes = dedicatedMemoryBytes;
    m_HardwareRayQuery = hardwareRayQuery;
}

void StandaloneHostCompatibilityReport::SetStartupPipelineMs(double firstPipelinesMs, uint64_t pipelineCacheHits)
{
    m_FirstPipelinesMs = firstPipelinesMs;
    m_PipelineCacheHits = pipelineCacheHits;
}

void StandaloneHostCompatibilityReport::RecordFeature(std::string_view name, bool required, bool requested, bool granted)
{
    m_Features.push_back(CompatibilityFeatureRecord{ScrubSensitiveText(name), required, requested, granted});
}

void StandaloneHostCompatibilityReport::RecordLimit(std::string_view name, uint64_t requested, uint64_t granted)
{
    m_Limits.push_back(CompatibilityLimitRecord{ScrubSensitiveText(name), requested, granted});
}

void StandaloneHostCompatibilityReport::AppendDeduplicated(std::vector<CompatibilityMessageRecord>& target,
                                                           std::string_view message)
{
    const std::string clean = ScrubSensitiveText(message);
    if (clean.empty())
        return;
    for (CompatibilityMessageRecord& existing : target)
    {
        if (existing.Message == clean)
        {
            ++existing.Count;
            return;
        }
    }
    target.push_back(CompatibilityMessageRecord{clean, 1u});
}

void StandaloneHostCompatibilityReport::AddWarning(std::string_view message)
{
    AppendDeduplicated(m_Warnings, message);
}

void StandaloneHostCompatibilityReport::AddError(std::string_view message, bool fatal)
{
    if (fatal)
        m_HasFatalError = true;
    AppendDeduplicated(m_Errors, message);
}

CompatibilityVerdict StandaloneHostCompatibilityReport::EvaluateVerdict() const
{
    if (m_HasFatalError || !m_Selection.BackendAvailable)
        return CompatibilityVerdict::Failed;

    for (const CompatibilityFeatureRecord& feature : m_Features)
    {
        if (feature.Required && feature.Requested && !feature.Granted)
            return CompatibilityVerdict::Blocked;
    }

    if (m_Selection.UsedFallback || !m_Warnings.empty() || !m_Errors.empty())
        return CompatibilityVerdict::Limited;

    for (const CompatibilityFeatureRecord& feature : m_Features)
    {
        if (!feature.Required && feature.Requested && !feature.Granted)
            return CompatibilityVerdict::Limited;
    }
    return CompatibilityVerdict::Ok;
}

std::string StandaloneHostCompatibilityReport::FormatText() const
{
    const CompatibilityVerdict verdict = EvaluateVerdict();
    std::string out;
    out += "Compatibility Verdict: " + std::string(VerdictToString(verdict)) + "\n";
    out += "Requested Renderer: " + std::string(HostRendererModeToString(m_Selection.RequestedMode)) + "\n";
    out += "Active Renderer: " + std::string(HostRendererModeToString(m_Selection.ActiveMode));
    if (m_Selection.UsedFallback)
        out += " (fallback: " + m_Selection.Reason + ")";
    out += "\n";
    if (!m_ApiName.empty() || !m_GpuName.empty())
    {
        out += "Device: " + m_ApiName + (m_GpuName.empty() ? "" : (" / " + m_GpuName)) +
               " | VRAM " + FormatByteSize(m_DedicatedMemoryBytes) +
               " | RayQuery " + (m_HardwareRayQuery ? "yes" : "no") + "\n";
    }
    if (!m_Features.empty())
    {
        out += "Features:\n";
        for (const auto& f : m_Features)
        {
            out += "  - " + f.Name + ": " + (f.Granted ? "granted" : "missing") +
                   (f.Required ? " (required)" : " (optional)") + "\n";
        }
    }
    if (!m_Warnings.empty())
    {
        out += "Warnings:\n";
        for (const auto& w : m_Warnings)
            out += "  - [" + std::to_string(w.Count) + "x] " + w.Message + "\n";
    }
    if (!m_Errors.empty())
    {
        out += "Errors:\n";
        for (const auto& e : m_Errors)
            out += "  - [" + std::to_string(e.Count) + "x] " + e.Message + "\n";
    }
    return out;
}

std::string StandaloneHostCompatibilityReport::FormatJson() const
{
    nlohmann::json doc;
    doc["verdict"] = VerdictToString(EvaluateVerdict());
    doc["renderer"] = {
        {"requested", HostRendererModeToString(m_Selection.RequestedMode)},
        {"active", HostRendererModeToString(m_Selection.ActiveMode)},
        {"usedFallback", m_Selection.UsedFallback},
        {"backendAvailable", m_Selection.BackendAvailable},
        {"reason", m_Selection.Reason},
    };
    doc["device"] = {
        {"api", m_ApiName},
        {"gpu", m_GpuName},
        {"dedicatedMemoryBytes", m_DedicatedMemoryBytes},
        {"hardwareRayQuery", m_HardwareRayQuery},
    };
    doc["startup"] = {
        {"firstPipelinesMs", m_FirstPipelinesMs},
        {"pipelineCacheHits", m_PipelineCacheHits},
    };

    nlohmann::json features = nlohmann::json::array();
    for (const auto& f : m_Features)
    {
        features.push_back({
            {"name", f.Name},
            {"required", f.Required},
            {"requested", f.Requested},
            {"granted", f.Granted},
        });
    }
    doc["features"] = std::move(features);

    nlohmann::json limits = nlohmann::json::array();
    for (const auto& l : m_Limits)
    {
        limits.push_back({
            {"name", l.Name},
            {"requested", l.Requested},
            {"granted", l.Granted},
        });
    }
    doc["limits"] = std::move(limits);

    nlohmann::json warnings = nlohmann::json::array();
    for (const auto& w : m_Warnings)
        warnings.push_back({{"message", w.Message}, {"count", w.Count}});
    doc["warnings"] = std::move(warnings);

    nlohmann::json errors = nlohmann::json::array();
    for (const auto& e : m_Errors)
        errors.push_back({{"message", e.Message}, {"count", e.Count}});
    doc["errors"] = std::move(errors);

    return doc.dump(2);
}

} // namespace GameEngine::ThreeJsRuntime
