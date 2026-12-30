#include "Diagnostics/ProfilingHints.h"

#include <algorithm>
#include <sstream>

namespace GameEngine::Editor
{

std::vector<ProfilingHint> AnalyzeProfilingHints(const FrameProfileSummary& summary)
{
    std::vector<ProfilingHint> hints;
    const double budget = std::max(1.0, summary.TargetBudgetMs);

    if (summary.FrameMs > budget)
    {
        const bool gpuBound = summary.GpuFrameMs >= summary.CpuFrameMs * 1.15;
        const bool cpuBound = summary.CpuFrameMs >= summary.GpuFrameMs * 1.15;
        std::ostringstream oss;
        oss << "Frame time " << summary.FrameMs << " ms exceeds " << budget << " ms target budget.";
        if (gpuBound)
        {
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Critical, "gpu-bound", oss.str(),
                "Reduce expensive fragment/post passes or lower render scale / shadow resolution."});
        }
        else if (cpuBound)
        {
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Critical, "cpu-bound", oss.str(),
                "Profile ECS/script systems, batch draw submission, or defer main-thread asset loads."});
        }
        else
        {
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Warning, "balanced-over-budget", oss.str(),
                "Both CPU and GPU exceed budget; inspect top render passes and simulation ticks."});
        }
    }

    if (summary.TotalDrawCalls > 2000u)
    {
        hints.push_back(ProfilingHint{
            ProfilingHintSeverity::Warning, "draw-calls",
            "High draw call count (" + std::to_string(summary.TotalDrawCalls) + ").",
            "Enable GPU instancing, merge static material batches, or inspect culling coverage."});
    }

    // Highlight any single pass consuming >= 25% of frame budget.
    std::vector<PassTimingSample> sorted = summary.Passes;
    std::sort(sorted.begin(), sorted.end(), [](const PassTimingSample& a, const PassTimingSample& b) {
        return std::max(a.GpuMs, a.CpuMs) > std::max(b.GpuMs, b.CpuMs);
    });
    for (const auto& pass : sorted)
    {
        const double cost = std::max(pass.GpuMs, pass.CpuMs);
        if (cost >= budget * 0.25)
        {
            std::ostringstream msg;
            msg << "Pass '" << pass.PassName << "' consumes " << cost << " ms ("
                << static_cast<int>(cost / budget * 100.0) << "% of budget).";
            hints.push_back(ProfilingHint{
                ProfilingHintSeverity::Warning, "hot-pass", msg.str(),
                "Check resolution scaling, culling, or quality tier caps for '" + pass.PassName + "'."});
        }
    }

    return hints;
}

} // namespace GameEngine::Editor
