#pragma once

#include "Animation/Facial/FacialChannel.h"
#include "Types/Types.h"

#include <array>

namespace GameEngine::Animation
{

/// Snapshot of the 52 standard facial blendshape weights in [0, 1].
struct FacialPose
{
    static constexpr size_t kChannelCount = kFacialChannelCount;

    std::array<float, kChannelCount> Weights = {};

    void Reset();
    void Clamp();

    float GetWeight(FacialChannel channel) const;
    void SetWeight(FacialChannel channel, float weight);

    /// Linearly blend two facial poses with `weight` clamped to [0, 1].
    static void Blend(const FacialPose& a, const FacialPose& b, float weight, FacialPose& outResult);
};

} // namespace GameEngine::Animation
