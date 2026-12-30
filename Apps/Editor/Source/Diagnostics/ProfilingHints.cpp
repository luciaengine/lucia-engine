#include "Diagnostics/ProfilingHints.h"

#include "Types/FormatNumber.h"

#include <algorithm>

namespace GameEngine::Editor
{

std::vector<ProfilingHint> FrameProfileSummary::Analyze() const
{
    std::vector<ProfilingHint> hints;
    const double budget = std::max(1.0, TargetBudgetMs);

    if (FrameMs > budget)
    {
        const bool gpuBound = GpuFrameMs >= CpuFrameMs * 1.15;
        const bool cpuBound = CpuFrameMs >= GpuFrameMs * 1.15;
        const std::string message =
            "Frame time " + FormatFixed(FrameMs, 2) + " ms exceeds " + FormatFixed(budget, 2) + " ms target budget.";
        if (gpuBound)
        {
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Critical, "gpu-bound", message,
                "Reduce expensive fragment/post passes or lower render scale / shadow resolution."});
        }
        else if (cpuBound)
        {
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Critical, "cpu-bound", message,
                "Profile ECS/script systems, batch draw submission, or defer main-thread asset loads."});
        }
        else
        {
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Warning, "balanced-over-budget", message,
                "Both CPU and GPU exceed budget; inspect top render passes and simulation ticks."});
        }
    }

    if (TotalDrawCalls > 2000u)
    {
        hints.push_back(ProfilingHint{
            ProfilingHintSeverity::Warning, "draw-calls",
            "High draw call count (" + std::to_string(TotalDrawCalls) + ").",
            "Enable GPU instancing, merge static material batches, or inspect culling coverage."});
    }

    // Highlight any single pass consuming >= 25% of frame budget.
    std::vector<PassTimingSample> sorted = Passes;
    std::sort(sorted.begin(), sorted.end(), [](const PassTimingSample& a, const PassTimingSample& b) {
        return std::max(a.GpuMs, a.CpuMs) > std::max(b.GpuMs, b.CpuMs);
    });
    for (const auto& pass : sorted)
    {
        const double cost = std::max(pass.GpuMs, pass.CpuMs);
        if (cost >= budget * 0.25)
        {
            const std::string message =
                "Pass '" + pass.PassName + "' consumes " + FormatFixed(cost, 2) + " ms (" +
                std::to_string(static_cast<int>(cost / budget * 100.0)) + "% of budget).";
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Warning, "hot-pass", message,
                "Check resolution scaling, culling, or quality tier caps for '" + pass.PassName + "'."});
        }
    }

    return hints;
}

std::vector<ProfilingHint> AnalyzeProfilingHints(const FrameProfileSummary& summary)
{
    return summary.Analyze();
}

} // namespace GameEngine::Editor
