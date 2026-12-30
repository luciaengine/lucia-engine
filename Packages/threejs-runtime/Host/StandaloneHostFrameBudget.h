#pragma once

#include <cstdint>

namespace GameEngine::ThreeJsRuntime
{

/// Configuration for the adaptive steady-pace render-scale and sample governor.
struct FrameBudgetConfig
{
    double TargetBudgetMs = 16.67;
    double MinScale = 0.5;
    double MaxScale = 1.0;
    double StepDown = 0.08;
    double StepUp = 0.04;
    double LowWatermarkRatio = 0.82;
    double HighWatermarkRatio = 0.96;
    uint32_t CooldownFrames = 8;
    double EmaAlpha = 0.2;
    uint32_t MaxSpp = 2;
};

/// Measured timings for a single frame fed into `StandaloneHostFrameBudget`.
struct FrameTimingSample
{
    double CpuMs = 0.0;
    double GpuMs = 0.0; // <= 0 when GPU timestamps are unavailable
    double PresentMs = 0.0;
};

/// Output decision emitted by `StandaloneHostFrameBudget::Update`.
struct FrameBudgetDecision
{
    double RenderScale = 1.0;
    uint32_t SuggestedSpp = 1;
    bool ScaleChanged = false;
    bool OverBudget = false;
    double EmaFrameMs = 0.0;
};

/// Adapts render scale and sample count smoothly against a target frame budget.
class StandaloneHostFrameBudget
{
public:
    explicit StandaloneHostFrameBudget(const FrameBudgetConfig& config = {});

    FrameBudgetDecision Update(const FrameTimingSample& sample);
    void Reset();

    double CurrentScale() const { return m_CurrentScale; }
    uint32_t CurrentSpp() const { return m_CurrentSpp; }
    double EmaFrameMs() const { return m_EmaFrameMs; }
    const FrameBudgetConfig& Config() const { return m_Config; }

private:
    FrameBudgetConfig m_Config{};
    double m_CurrentScale = 1.0;
    uint32_t m_CurrentSpp = 1;
    double m_EmaFrameMs = 0.0;
    bool m_HasSample = false;
    uint32_t m_FramesSinceChange = 0;
    uint32_t m_ConsecutiveUnderBudget = 0;
};

} // namespace GameEngine::ThreeJsRuntime
