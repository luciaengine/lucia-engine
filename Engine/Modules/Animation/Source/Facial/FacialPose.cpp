#include "Animation/Facial/FacialPose.h"

#include "Mathematics/Interpolation.h"

#include <cmath>

namespace GameEngine::Animation
{

void FacialPose::Reset()
{
    Weights.fill(0.0f);
}

void FacialPose::Clamp()
{
    for (float& weight : Weights)
        weight = std::isfinite(weight) ? Math::Clamp01(weight) : 0.0f;
}

float FacialPose::GetWeight(FacialChannel channel) const
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kChannelCount)
        return 0.0f;
    return Weights[idx];
}

void FacialPose::SetWeight(FacialChannel channel, float weight)
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kChannelCount)
        return;
    Weights[idx] = std::isfinite(weight) ? Math::Clamp01(weight) : 0.0f;
}

void FacialPose::Blend(const FacialPose& a, const FacialPose& b, float weight, FacialPose& outResult)
{
    const float t = std::isfinite(weight) ? Math::Clamp01(weight) : 0.0f;
    const float invT = 1.0f - t;
    for (size_t i = 0u; i < kChannelCount; ++i)
    {
        const float wa = std::isfinite(a.Weights[i]) ? Math::Clamp01(a.Weights[i]) : 0.0f;
        const float wb = std::isfinite(b.Weights[i]) ? Math::Clamp01(b.Weights[i]) : 0.0f;
        const float blended = wa * invT + wb * t;
        outResult.Weights[i] = std::isfinite(blended) ? Math::Clamp01(blended) : 0.0f;
    }
}

} // namespace GameEngine::Animation
