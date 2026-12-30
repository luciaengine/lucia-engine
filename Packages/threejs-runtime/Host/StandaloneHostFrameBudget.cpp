#include "StandaloneHostFrameBudget.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

FrameBudgetConfig SanitizeConfig(FrameBudgetConfig cfg)
{
    if (!std::isfinite(cfg.TargetBudgetMs) || cfg.TargetBudgetMs < 1.0)
        cfg.TargetBudgetMs = 16.67;
    cfg.MinScale = std::clamp(cfg.MinScale, 0.25, 1.0);
    cfg.MaxScale = std::clamp(cfg.MaxScale, cfg.MinScale, 1.0);
    cfg.StepDown = std::clamp(cfg.StepDown, 0.01, 0.5);
    cfg.StepUp = std::clamp(cfg.StepUp, 0.01, 0.5);
    cfg.LowWatermarkRatio = std::clamp(cfg.LowWatermarkRatio, 0.1, 0.95);
    cfg.HighWatermarkRatio = std::clamp(cfg.HighWatermarkRatio, cfg.LowWatermarkRatio, 1.5);
    cfg.EmaAlpha = std::clamp(cfg.EmaAlpha, 0.01, 1.0);
    cfg.MaxSpp = std::max(1u, cfg.MaxSpp);
    return cfg;
}

} // namespace

StandaloneHostFrameBudget::StandaloneHostFrameBudget(const FrameBudgetConfig& config)
    : m_Config(SanitizeConfig(config)), m_CurrentScale(m_Config.MaxScale)
{
}

FrameBudgetDecision StandaloneHostFrameBudget::Update(const FrameTimingSample& sample)
{
    const double cpu = (std::isfinite(sample.CpuMs) && sample.CpuMs > 0.0) ? sample.CpuMs : 0.0;
    const double gpu = (std::isfinite(sample.GpuMs) && sample.GpuMs > 0.0) ? sample.GpuMs : 0.0;
    const double present = (std::isfinite(sample.PresentMs) && sample.PresentMs > 0.0) ? sample.PresentMs : 0.0;
    const double presentOverrun = std::max(0.0, present - m_Config.TargetBudgetMs);
    const double effectiveMs = std::max(cpu, gpu) + presentOverrun;

    if (!m_HasSample)
    {
        m_EmaFrameMs = effectiveMs;
        m_HasSample = true;
    }
    else
    {
        m_EmaFrameMs = m_EmaFrameMs * (1.0 - m_Config.EmaAlpha) + effectiveMs * m_Config.EmaAlpha;
    }

    const double highThreshold = m_Config.TargetBudgetMs * m_Config.HighWatermarkRatio;
    const double lowThreshold = m_Config.TargetBudgetMs * m_Config.LowWatermarkRatio;
    const bool overBudget = m_EmaFrameMs > highThreshold;
    const bool underBudget = m_EmaFrameMs < lowThreshold;

    if (underBudget)
        ++m_ConsecutiveUnderBudget;
    else
        m_ConsecutiveUnderBudget = 0u;

    ++m_FramesSinceChange;
    bool scaleChanged = false;

    if (overBudget && m_FramesSinceChange >= m_Config.CooldownFrames)
    {
        if (m_CurrentSpp > 1u)
        {
            --m_CurrentSpp;
            m_FramesSinceChange = 0u;
            scaleChanged = true;
        }
        else if (m_CurrentScale > m_Config.MinScale)
        {
            const double next = std::max(m_Config.MinScale, m_CurrentScale - m_Config.StepDown);
            if (next < m_CurrentScale - 1e-6)
            {
                m_CurrentScale = next;
                m_FramesSinceChange = 0u;
                scaleChanged = true;
            }
        }
    }
    else if (underBudget && m_ConsecutiveUnderBudget >= m_Config.CooldownFrames * 2u &&
             m_FramesSinceChange >= m_Config.CooldownFrames)
    {
        if (m_CurrentScale < m_Config.MaxScale)
        {
            const double next = std::min(m_Config.MaxScale, m_CurrentScale + m_Config.StepUp);
            if (next > m_CurrentScale + 1e-6)
            {
                m_CurrentScale = next;
                m_FramesSinceChange = 0u;
                m_ConsecutiveUnderBudget = 0u;
                scaleChanged = true;
            }
        }
        else if (m_CurrentSpp < m_Config.MaxSpp)
        {
            ++m_CurrentSpp;
            m_FramesSinceChange = 0u;
            m_ConsecutiveUnderBudget = 0u;
            scaleChanged = true;
        }
    }

    FrameBudgetDecision decision{};
    decision.RenderScale = m_CurrentScale;
    decision.SuggestedSpp = m_CurrentSpp;
    decision.ScaleChanged = scaleChanged;
    decision.OverBudget = overBudget;
    decision.EmaFrameMs = m_EmaFrameMs;
    return decision;
}

void StandaloneHostFrameBudget::Reset()
{
    m_CurrentScale = m_Config.MaxScale;
    m_CurrentSpp = 1u;
    m_EmaFrameMs = 0.0;
    m_HasSample = false;
    m_FramesSinceChange = 0u;
    m_ConsecutiveUnderBudget = 0u;
}

} // namespace GameEngine::ThreeJsRuntime
