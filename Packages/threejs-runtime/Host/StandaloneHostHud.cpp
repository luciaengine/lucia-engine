#include "StandaloneHostHud.h"

#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

double ClampEmaAlpha(double alpha)
{
    if (!std::isfinite(alpha) || alpha <= 0.0)
        return 0.15;
    return std::min(alpha, 1.0);
}

} // namespace

StandaloneHostHud::StandaloneHostHud(const StandaloneHostHudConfig& config)
    : m_Config(config)
{
    m_Config.EmaAlpha = ClampEmaAlpha(m_Config.EmaAlpha);
    m_Config.WindowCapacity = std::max<size_t>(1u, m_Config.WindowCapacity);
    m_FrameWindow.resize(m_Config.WindowCapacity, 0.0);
    m_SortScratch.reserve(m_Config.WindowCapacity);
}

void StandaloneHostHud::SetEnabled(bool enabled)
{
    m_Config.Enabled = enabled;
}

void StandaloneHostHud::SetRendererInfo(HostRendererMode activeRenderer, std::string gpuName)
{
    m_ActiveRenderer = activeRenderer;
    m_GpuName = std::move(gpuName);
}

void StandaloneHostHud::RecordFrame(double frameMs,
                                    uint32_t drawCount,
                                    uint64_t gpuAllocatedBytes,
                                    uint64_t gpuBudgetBytes)
{
    if (!std::isfinite(frameMs) || frameMs < 0.0)
        return;

    m_LastFrameMs = frameMs;
    if (m_FrameCount == 0u)
        m_EmaFrameMs = frameMs;
    else
        m_EmaFrameMs = m_EmaFrameMs * (1.0 - m_Config.EmaAlpha) + frameMs * m_Config.EmaAlpha;

    ++m_FrameCount;
    m_DrawCount = drawCount;
    m_GpuAllocatedBytes = gpuAllocatedBytes;
    m_GpuBudgetBytes = gpuBudgetBytes;

    m_FrameWindow[m_WriteCursor] = frameMs;
    m_WriteCursor = (m_WriteCursor + 1u) % m_FrameWindow.size();
    if (m_SampleCount < m_FrameWindow.size())
        ++m_SampleCount;
}

void StandaloneHostHud::Reset()
{
    m_FrameCount = 0;
    m_LastFrameMs = 0.0;
    m_EmaFrameMs = 0.0;
    m_DrawCount = 0;
    m_GpuAllocatedBytes = 0;
    m_GpuBudgetBytes = 0;
    m_WriteCursor = 0;
    m_SampleCount = 0;
    std::fill(m_FrameWindow.begin(), m_FrameWindow.end(), 0.0);
}

double StandaloneHostHud::ComputeP95FrameMs() const
{
    if (m_SampleCount == 0u)
        return 0.0;

    m_SortScratch.assign(m_FrameWindow.begin(), m_FrameWindow.begin() + static_cast<std::ptrdiff_t>(m_SampleCount));
    std::sort(m_SortScratch.begin(), m_SortScratch.end());

    // Nearest-rank 95th percentile over the filled window.
    const size_t rank = (m_SampleCount * 95u + 99u) / 100u;
    const size_t clampedIndex = (rank > 0u) ? std::min(rank - 1u, m_SampleCount - 1u) : 0u;
    return m_SortScratch[clampedIndex];
}

StandaloneHostHudSnapshot StandaloneHostHud::GetSnapshot() const
{
    StandaloneHostHudSnapshot snapshot{};
    snapshot.FrameCount = m_FrameCount;
    snapshot.LastFrameMs = m_LastFrameMs;
    snapshot.EmaFrameMs = m_EmaFrameMs;
    snapshot.P95FrameMs = ComputeP95FrameMs();
    snapshot.Fps = (m_EmaFrameMs > 0.001) ? (1000.0 / m_EmaFrameMs) : 0.0;
    snapshot.DrawCount = m_DrawCount;
    snapshot.GpuAllocatedBytes = m_GpuAllocatedBytes;
    snapshot.GpuBudgetBytes = m_GpuBudgetBytes;
    snapshot.GpuName = m_GpuName;
    snapshot.ActiveRenderer = m_ActiveRenderer;
    return snapshot;
}

std::string StandaloneHostHud::FormatOverlayText() const
{
    const StandaloneHostHudSnapshot snapshot = GetSnapshot();
    std::string text(HostRendererModeDisplayName(snapshot.ActiveRenderer));
    if (snapshot.FrameCount == 0u)
    {
        text += " | warming up";
    }
    else
    {
        text += " | " + FormatFixed(snapshot.EmaFrameMs, 1) + " ms (p95 " +
                FormatFixed(snapshot.P95FrameMs, 1) + " ms, " +
                FormatFixed(snapshot.Fps, 1) + " fps)";
    }

    text += " | " + FormatGroupedInteger(snapshot.DrawCount) + (snapshot.DrawCount == 1u ? " draw" : " draws");
    text += " | VRAM " + FormatByteSize(snapshot.GpuAllocatedBytes);
    if (snapshot.GpuBudgetBytes > 0u)
        text += " / " + FormatByteSize(snapshot.GpuBudgetBytes);
    if (!snapshot.GpuName.empty())
        text += " | " + snapshot.GpuName;
    return text;
}

} // namespace GameEngine::ThreeJsRuntime
