#include "Animation/Facial/FacialRig.h"

#include "Mathematics/Interpolation.h"

#include <cmath>

namespace GameEngine::Animation
{

bool FacialRig::SetMapping(FacialChannel channel,
                           uint32 morphTargetIndex,
                           std::string morphTargetName,
                           uint32 morphTargetCount)
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kFacialChannelCount || morphTargetIndex >= morphTargetCount)
        return false;

    Entry& entry = m_Entries[idx];
    if (entry.MorphTargetIndex == kInvalidMorphTargetIndex)
        ++m_MappedChannelCount;
    entry.MorphTargetIndex = morphTargetIndex;
    entry.MorphTargetName = std::move(morphTargetName);
    return true;
}

void FacialRig::ClearMapping(FacialChannel channel)
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kFacialChannelCount)
        return;

    Entry& entry = m_Entries[idx];
    if (entry.MorphTargetIndex != kInvalidMorphTargetIndex)
    {
        entry.MorphTargetIndex = kInvalidMorphTargetIndex;
        entry.MorphTargetName.clear();
        --m_MappedChannelCount;
    }
}

void FacialRig::Clear()
{
    for (Entry& entry : m_Entries)
    {
        entry.MorphTargetIndex = kInvalidMorphTargetIndex;
        entry.MorphTargetName.clear();
    }
    m_MappedChannelCount = 0u;
}

uint32 FacialRig::BuildFromTargetNames(std::span<const std::string> targetNames)
{
    Clear();
    const uint32 targetCount = static_cast<uint32>(targetNames.size());
    for (uint32 targetIndex = 0u; targetIndex < targetCount; ++targetIndex)
    {
        const std::string& name = targetNames[targetIndex];
        std::optional<FacialChannel> channel = FacialChannelFromString(name);
        if (!channel)
            channel = FacialChannelFromStringInsensitive(name);
        if (!channel || IsMapped(*channel))
            continue;
        SetMapping(*channel, targetIndex, name, targetCount);
    }
    return m_MappedChannelCount;
}

bool FacialRig::IsMapped(FacialChannel channel) const
{
    return GetMorphTargetIndex(channel) != kInvalidMorphTargetIndex;
}

uint32 FacialRig::GetMorphTargetIndex(FacialChannel channel) const
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kFacialChannelCount)
        return kInvalidMorphTargetIndex;
    return m_Entries[idx].MorphTargetIndex;
}

std::string_view FacialRig::GetMorphTargetName(FacialChannel channel) const
{
    const size_t idx = static_cast<size_t>(channel);
    if (idx >= kFacialChannelCount)
        return {};
    return m_Entries[idx].MorphTargetName;
}

size_t FacialRig::ApplyToWeights(const FacialPose& pose, std::span<float> outMorphWeights) const
{
    size_t written = 0u;
    for (size_t i = 0u; i < kFacialChannelCount; ++i)
    {
        const uint32 targetIndex = m_Entries[i].MorphTargetIndex;
        if (targetIndex == kInvalidMorphTargetIndex || targetIndex >= outMorphWeights.size())
            continue;
        outMorphWeights[targetIndex] = std::isfinite(pose.Weights[i]) ? Math::Clamp01(pose.Weights[i]) : 0.0f;
        ++written;
    }
    return written;
}

size_t FacialRig::ExtractFromWeights(std::span<const float> morphWeights, FacialPose& outPose) const
{
    outPose.Reset();
    size_t read = 0u;
    for (size_t i = 0u; i < kFacialChannelCount; ++i)
    {
        const uint32 targetIndex = m_Entries[i].MorphTargetIndex;
        if (targetIndex == kInvalidMorphTargetIndex || targetIndex >= morphWeights.size())
            continue;
        outPose.Weights[i] = std::isfinite(morphWeights[targetIndex]) ? Math::Clamp01(morphWeights[targetIndex]) : 0.0f;
        ++read;
    }
    return read;
}

} // namespace GameEngine::Animation
