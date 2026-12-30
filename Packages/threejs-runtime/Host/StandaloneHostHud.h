#pragma once

#include "StandaloneHostOptions.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

/// Configuration for the lightweight standalone host performance overlay.
struct StandaloneHostHudConfig
{
    bool Enabled = false;
    double EmaAlpha = 0.15;
    size_t WindowCapacity = 120u;
};

/// Immutable telemetry snapshot captured from `StandaloneHostHud`.
struct StandaloneHostHudSnapshot
{
    uint64_t FrameCount = 0;
    double LastFrameMs = 0.0;
    double EmaFrameMs = 0.0;
    double P95FrameMs = 0.0;
    double Fps = 0.0;
    uint32_t DrawCount = 0;
    uint64_t GpuAllocatedBytes = 0;
    uint64_t GpuBudgetBytes = 0;
    std::string GpuName;
    HostRendererMode ActiveRenderer = HostRendererMode::WebGpu;
};

/// Per-frame timing breakdown recorded during host benchmark runs.
struct HostBenchmarkSample
{
    double FrameMs = 0.0;
    double SubmitMs = 0.0;
    double PresentMs = 0.0;
    double GpuWaitMs = 0.0;
    uint32_t AcquireAttempts = 1u;
};

/// Summary statistics emitted at the end of a benchmark run.
struct HostBenchmarkSummary
{
    uint64_t FrameCount = 0;
    uint64_t SuspendedFrames = 0;
    uint64_t TotalAcquireAttempts = 0;
    double MeanMs = 0.0;
    double P50Ms = 0.0;
    double P95Ms = 0.0;
    double P99Ms = 0.0;
    double MeanFps = 0.0;
    double MeanSubmitMs = 0.0;
    double MeanPresentMs = 0.0;
    double MeanGpuWaitMs = 0.0;
};

/// Tracks frame-time EMA, rolling p95 latency window, draw count, and GPU/VRAM readouts.
class StandaloneHostHud
{
public:
    explicit StandaloneHostHud(const StandaloneHostHudConfig& config = {});

    void SetEnabled(bool enabled);
    bool IsEnabled() const { return m_Config.Enabled; }

    void SetRendererInfo(HostRendererMode activeRenderer, std::string gpuName);
    void RecordFrame(double frameMs, uint32_t drawCount, uint64_t gpuAllocatedBytes, uint64_t gpuBudgetBytes);
    void RecordBenchmarkSample(const HostBenchmarkSample& sample);
    void RecordSuspendedFrame();
    void Reset();

    StandaloneHostHudSnapshot GetSnapshot() const;
    HostBenchmarkSummary GetBenchmarkSummary() const;
    std::string FormatBenchmarkSummaryJson(std::string_view modeName) const;
    std::string FormatOverlayText() const;

private:
    double ComputeP95FrameMs() const;

    StandaloneHostHudConfig m_Config{};
    HostRendererMode m_ActiveRenderer = HostRendererMode::WebGpu;
    std::string m_GpuName;
    uint64_t m_FrameCount = 0;
    double m_LastFrameMs = 0.0;
    double m_EmaFrameMs = 0.0;
    uint32_t m_DrawCount = 0;
    uint64_t m_GpuAllocatedBytes = 0;
    uint64_t m_GpuBudgetBytes = 0;
    std::vector<double> m_FrameWindow;
    size_t m_WriteCursor = 0;
    size_t m_SampleCount = 0;
    mutable std::vector<double> m_SortScratch;

    std::vector<double> m_BenchFramesMs;
    uint64_t m_SuspendedFrames = 0;
    uint64_t m_TotalAcquireAttempts = 0;
    double m_SumFrameMs = 0.0;
    double m_SumSubmitMs = 0.0;
    double m_SumPresentMs = 0.0;
    double m_SumGpuWaitMs = 0.0;
};

/// Converts packed RGBA8 pixels into BGRA8 order (swapping red and blue while preserving green
/// and alpha). When `srcRowPitchBytes` or `dstRowPitchBytes` is zero, rows are treated as tightly
/// packed (`width * 4`). Returns false when dimensions or buffers are invalid.
bool ConvertRgba8ToBgra8(const uint8_t* srcRgba,
                         uint8_t* dstBgra,
                         uint32_t width,
                         uint32_t height,
                         size_t srcRowPitchBytes = 0u,
                         size_t dstRowPitchBytes = 0u);

} // namespace GameEngine::ThreeJsRuntime
