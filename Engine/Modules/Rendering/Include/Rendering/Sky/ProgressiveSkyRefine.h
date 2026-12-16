#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GameEngine::Rendering
{

/// Refinement phase for cached/temporally accumulated sky and volumetric-cloud passes.
/// Camera motion keeps the same lighting digest so converged sky/clouds stay at full quality.
enum class SkyRefineStage : uint8_t
{
    Preview = 0,
    Refining = 1,
    Converged = 2,
};

struct ProgressiveSkyRefineDecision
{
    SkyRefineStage Stage = SkyRefineStage::Converged;
    uint32_t StableFrames = 0;
    /// Multiplier applied to raymarch step size (> 1.0 coarsens the march for interactive preview).
    float StepSizeScale = 1.0f;
    /// Multiplier applied to temporal history weight (< 1.0 flushes stale silhouettes on lighting changes).
    float HistoryWeightScale = 1.0f;
    /// Target resolution scale for progressive sky/cloud caches (0.5 during preview, 1.0 when refining/converged).
    float ResolutionScale = 1.0f;
};

/// Tracks lighting/weather input digests across frames to trade march cost for responsiveness
/// during active sun/weather scrubbing, then progressively refine back to full quality.
class ProgressiveSkyRefineState
{
public:
    static constexpr uint32_t kDefaultRefineFrames = 3u;
    static constexpr float kPreviewStepSizeScale = 2.0f;
    static constexpr float kPreviewHistoryWeightScale = 0.25f;
    static constexpr float kPreviewResolutionScale = 0.5f;

    /// Advance the refinement controller with the current lighting/weather digest.
    /// The initial observation starts Converged so single-frame/reference renders use full quality immediately.
    ProgressiveSkyRefineDecision Advance(uint64_t digest, uint32_t refineFrames = kDefaultRefineFrames)
    {
        if (!m_HasDigest)
        {
            m_HasDigest = true;
            m_LastDigest = digest;
            m_StableFrames = refineFrames + 1u;
            return {SkyRefineStage::Converged, m_StableFrames, 1.0f, 1.0f, 1.0f};
        }

        if (digest != m_LastDigest)
        {
            m_LastDigest = digest;
            m_StableFrames = 0u;
            return {SkyRefineStage::Preview, 0u, kPreviewStepSizeScale, kPreviewHistoryWeightScale,
                    kPreviewResolutionScale};
        }

        if (m_StableFrames <= refineFrames)
            ++m_StableFrames;

        if (refineFrames == 0u || m_StableFrames > refineFrames)
            return {SkyRefineStage::Converged, m_StableFrames, 1.0f, 1.0f, 1.0f};

        // Smoothly ramp from preview settings back to full authored quality over refineFrames stable frames.
        const float progress = static_cast<float>(m_StableFrames) / static_cast<float>(refineFrames + 1u);
        const float stepScale = kPreviewStepSizeScale + (1.0f - kPreviewStepSizeScale) * progress;
        const float historyScale = kPreviewHistoryWeightScale + (1.0f - kPreviewHistoryWeightScale) * progress;
        return {SkyRefineStage::Refining, m_StableFrames, stepScale, historyScale, 1.0f};
    }

    void Reset()
    {
        m_HasDigest = false;
        m_LastDigest = 0u;
        m_StableFrames = 0u;
    }

    bool HasDigest() const { return m_HasDigest; }
    uint64_t LastDigest() const { return m_LastDigest; }

private:
    bool m_HasDigest = false;
    uint64_t m_LastDigest = 0u;
    uint32_t m_StableFrames = 0u;
};

/// Mixes a quantized float into an FNV-1a digest so tiny FP noise does not trigger preview resets.
inline uint64_t MixQuantizedSkyDigest(uint64_t hash, float value, float quantum)
{
    const int64_t q = std::isfinite(value) ? static_cast<int64_t>(std::llround(value / quantum)) : 0;
    const uint64_t bits = static_cast<uint64_t>(q);
    hash ^= bits;
    hash *= 1099511628211ull;
    return hash;
}

/// Applies a progressive refinement decision to volumetric cloud march parameters.
/// Leaves authored values untouched when Stage == Converged.
inline void ApplyProgressiveRefineToCloudParams(const ProgressiveSkyRefineDecision& decision,
                                                float& stepSize,
                                                float& historyWeight,
                                                int32_t& numStepsLight)
{
    if (decision.Stage == SkyRefineStage::Converged)
        return;
    stepSize = std::max(1.0f, stepSize * decision.StepSizeScale);
    historyWeight = std::clamp(historyWeight * decision.HistoryWeightScale, 0.0f, 0.99f);
    if (decision.Stage == SkyRefineStage::Preview)
        numStepsLight = std::max(2, numStepsLight / 2);
}

/// Resolves the raymarch step count for a progressive sky-view LUT dispatch.
/// Uses full baseSteps when Converged or Refining; halves during interactive Preview.
inline uint32_t ProgressiveSkyViewMarchSteps(const ProgressiveSkyRefineDecision& decision,
                                             uint32_t baseSteps = 64u)
{
    if (decision.Stage == SkyRefineStage::Preview)
        return std::max(16u, baseSteps / 2u);
    return baseSteps;
}

} // namespace GameEngine::Rendering
