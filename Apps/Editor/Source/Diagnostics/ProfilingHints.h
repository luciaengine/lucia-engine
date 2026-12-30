#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Editor
{

struct PassTimingSample
{
    std::string PassName;
    double GpuMs = 0.0;
    double CpuMs = 0.0;
    uint32_t DrawCalls = 0u;
};

struct ProfilingHint;

struct FrameProfileSummary
{
    double FrameMs = 0.0;
    double CpuFrameMs = 0.0;
    double GpuFrameMs = 0.0;
    uint32_t TotalDrawCalls = 0u;
    uint32_t TextureBinds = 0u;
    double TargetBudgetMs = 16.67;
    std::vector<PassTimingSample> Passes;

    std::vector<ProfilingHint> Analyze() const;
};

enum class ProfilingHintSeverity : uint8_t
{
    Info = 0,
    Warning,
    Critical,
};

struct ProfilingHint
{
    ProfilingHintSeverity Severity = ProfilingHintSeverity::Info;
    std::string Category;
    std::string Message;
    std::string Remediation;
};

/// Analyzes frame and per-pass timing metrics to emit prioritized bottleneck findings for the UI and MCP agents.
std::vector<ProfilingHint> AnalyzeProfilingHints(const FrameProfileSummary& summary);

} // namespace GameEngine::Editor
