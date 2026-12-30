#include "StandaloneHostHud.h"

#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <nlohmann/json.hpp>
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

void StandaloneHostHud::RecordBenchmarkSample(const HostBenchmarkSample& sample)
{
    if (!std::isfinite(sample.FrameMs) || sample.FrameMs < 0.0)
        return;
    m_BenchFramesMs.push_back(sample.FrameMs);
    m_SumFrameMs += sample.FrameMs;
    if (std::isfinite(sample.SubmitMs) && sample.SubmitMs >= 0.0)
        m_SumSubmitMs += sample.SubmitMs;
    if (std::isfinite(sample.PresentMs) && sample.PresentMs >= 0.0)
        m_SumPresentMs += sample.PresentMs;
    if (std::isfinite(sample.GpuWaitMs) && sample.GpuWaitMs >= 0.0)
        m_SumGpuWaitMs += sample.GpuWaitMs;
    m_TotalAcquireAttempts += sample.AcquireAttempts;
}

void StandaloneHostHud::RecordSuspendedFrame()
{
    ++m_SuspendedFrames;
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
    m_BenchFramesMs.clear();
    m_SuspendedFrames = 0;
    m_TotalAcquireAttempts = 0;
    m_SumFrameMs = 0.0;
    m_SumSubmitMs = 0.0;
    m_SumPresentMs = 0.0;
    m_SumGpuWaitMs = 0.0;
}

HostBenchmarkSummary StandaloneHostHud::GetBenchmarkSummary() const
{
    HostBenchmarkSummary s{};
    s.FrameCount = static_cast<uint64_t>(m_BenchFramesMs.size());
    s.SuspendedFrames = m_SuspendedFrames;
    s.TotalAcquireAttempts = m_TotalAcquireAttempts;
    if (m_BenchFramesMs.empty())
        return s;

    std::vector<double> sorted = m_BenchFramesMs;
    std::sort(sorted.begin(), sorted.end());
    auto pct = [&sorted](size_t p) -> double {
        const size_t rank = (sorted.size() * p + 99u) / 100u;
        const size_t idx = (rank > 0u) ? std::min(rank - 1u, sorted.size() - 1u) : 0u;
        return sorted[idx];
    };

    const double count = static_cast<double>(sorted.size());
    s.MeanMs = m_SumFrameMs / count;
    s.P50Ms = pct(50u);
    s.P95Ms = pct(95u);
    s.P99Ms = pct(99u);
    s.MeanFps = (s.MeanMs > 0.001) ? (1000.0 / s.MeanMs) : 0.0;
    s.MeanSubmitMs = m_SumSubmitMs / count;
    s.MeanPresentMs = m_SumPresentMs / count;
    s.MeanGpuWaitMs = m_SumGpuWaitMs / count;
    return s;
}

std::string StandaloneHostHud::FormatBenchmarkSummaryJson(std::string_view modeName) const
{
    const HostBenchmarkSummary s = GetBenchmarkSummary();
    nlohmann::json doc;
    doc["mode"] = modeName;
    doc["renderer"] = HostRendererModeToString(m_ActiveRenderer);
    doc["gpu"] = m_GpuName;
    doc["frames"] = s.FrameCount;
    doc["suspendedFrames"] = s.SuspendedFrames;
    doc["totalAcquireAttempts"] = s.TotalAcquireAttempts;
    doc["meanMs"] = s.MeanMs;
    doc["p50Ms"] = s.P50Ms;
    doc["p95Ms"] = s.P95Ms;
    doc["p99Ms"] = s.P99Ms;
    doc["meanFps"] = s.MeanFps;
    doc["meanSubmitMs"] = s.MeanSubmitMs;
    doc["meanPresentMs"] = s.MeanPresentMs;
    doc["meanGpuWaitMs"] = s.MeanGpuWaitMs;
    return doc.dump(2);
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

bool ConvertRgba8ToBgra8(const uint8_t* srcRgba,
                         uint8_t* dstBgra,
                         uint32_t width,
                         uint32_t height,
                         size_t srcRowPitchBytes,
                         size_t dstRowPitchBytes)
{
    if (srcRgba == nullptr || dstBgra == nullptr || width == 0u || height == 0u)
        return false;
    if (static_cast<size_t>(width) > std::numeric_limits<size_t>::max() / 4u)
        return false;

    const size_t tightRowBytes = static_cast<size_t>(width) * 4u;
    const size_t srcPitch = srcRowPitchBytes == 0u ? tightRowBytes : srcRowPitchBytes;
    const size_t dstPitch = dstRowPitchBytes == 0u ? tightRowBytes : dstRowPitchBytes;
    if (srcPitch < tightRowBytes || dstPitch < tightRowBytes)
        return false;

    for (uint32_t rowIndex = 0u; rowIndex < height; ++rowIndex)
    {
        const uint8_t* srcRow = srcRgba + static_cast<size_t>(rowIndex) * srcPitch;
        uint8_t* dstRow = dstBgra + static_cast<size_t>(rowIndex) * dstPitch;
        for (uint32_t colIndex = 0u; colIndex < width; ++colIndex)
        {
            const size_t offset = static_cast<size_t>(colIndex) * 4u;
            const uint8_t r = srcRow[offset + 0u];
            const uint8_t g = srcRow[offset + 1u];
            const uint8_t b = srcRow[offset + 2u];
            const uint8_t a = srcRow[offset + 3u];
            dstRow[offset + 0u] = b;
            dstRow[offset + 1u] = g;
            dstRow[offset + 2u] = r;
            dstRow[offset + 3u] = a;
        }
    }
    return true;
}

} // namespace GameEngine::ThreeJsRuntime
