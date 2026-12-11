#include "Animation/Skeleton/ClipChannelBones.h"

#include "Animation/AnimationClip.h"
#include "Animation/Compression/AnimationClipData.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "Logger/Logger.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <span>
#include <string_view>

namespace GameEngine { namespace Animation {

namespace {

constexpr uint32 kLoggedHeadNames = 6;       // the first names of the skeleton and of the clip that a bind logs
constexpr size_t kLoggedUnmatchedNames = 30; // the most unmatched clip names that a bind logs

template <typename ChannelsT, typename GetPathFn, typename GetNameFn, typename GetBoneFn>
void LogClipChannelBindingImpl(uint32 skeletonId, uint32 clipIndex, const SkeletonData& skeleton,
                               const ChannelsT& channels, const ClipChannelBones& binding,
                               GetPathFn getPath, GetNameFn getName, GetBoneFn getBone)
{
    uint32 resolvedByName = 0;
    uint32 dropped = 0;
    std::vector<std::string_view> unmatchedNames;
    for (size_t channelIndex = 0; channelIndex < channels.size() && channelIndex < binding.Bones.size(); ++channelIndex)
    {
        const auto& channel = channels[channelIndex];
        if (getPath(channel) == AnimPath::MorphWeight)
            continue;
        const uint32 bone = binding.Bones[channelIndex];
        if (bone == UINT32_MAX)
        {
            ++dropped;
            const std::string_view targetName = getName(channel);
            if (!targetName.empty() && std::ranges::find(unmatchedNames, targetName) == unmatchedNames.end())
                unmatchedNames.push_back(targetName);
            continue;
        }
        if (bone != getBone(channel))
            ++resolvedByName;
    }

    const uint32 boneCount = skeleton.BoneCount;
    Logger::Log::Info("AnimationSampling: skeletonBones={} clipChannels={} | resolvedByName={} dropped={} | "
                      "skeletonId={} clipIndex={}",
                      boneCount, channels.size(), resolvedByName, dropped, skeletonId, clipIndex);
    std::vector<std::string_view> skeletonHead;
    for (uint32 i = 0; i < std::min(boneCount, kLoggedHeadNames); ++i)
        if (i < skeleton.BoneNames.size() && !skeleton.BoneNames[i].empty())
            skeletonHead.push_back(skeleton.BoneNames[i]);
    std::vector<std::string_view> clipHead;
    for (size_t i = 0; i < std::min<size_t>(channels.size(), kLoggedHeadNames); ++i)
    {
        const std::string_view targetName = getName(channels[i]);
        if (!targetName.empty())
            clipHead.push_back(targetName);
    }
    Logger::Log::Info("AnimationSampling: skel head=[{}] | clip head=[{}]", Join(skeletonHead, ", "),
                      Join(clipHead, ", "));
    if (!unmatchedNames.empty())
    {
        const size_t shown = std::min(unmatchedNames.size(), kLoggedUnmatchedNames);
        Logger::Log::Info("AnimationSampling: unmatched clip bones (first {} of {}): [{}]", kLoggedUnmatchedNames,
                          unmatchedNames.size(), Join(std::span(unmatchedNames).first(shown), ", "));
    }
}

} // namespace

ClipChannelBones BindClipChannels(const SkeletonData& skeleton, const AnimationClipData* data)
{
    ClipChannelBones binding;
    if (!data)
        return binding;
    binding.ClipStamp = data->Revision();
    const std::span<const AnimationClipData::Track> tracks = data->Tracks();
    binding.Bones.assign(tracks.size(), UINT32_MAX);
    for (size_t channelIndex = 0; channelIndex < tracks.size(); ++channelIndex)
    {
        const AnimationClipData::Track& track = tracks[channelIndex];
        if (track.Path != AnimPath::MorphWeight)
            binding.Bones[channelIndex] = skeleton.BoneOfChannel(track.BoneIndex, track.TargetNameId);
    }
    return binding;
}

ClipChannelBones BindClipChannels(const SkeletonData& skeleton, const AnimationClip& clip)
{
    ClipChannelBones binding;
    // Read before the names: a write during the build leaves an old stamp, so the next ask binds again.
    binding.ClipStamp = clip.GetChannelsStamp();
    const std::vector<AnimChannel>& channels = clip.GetChannels();
    binding.Bones.assign(channels.size(), UINT32_MAX);
    for (size_t channelIndex = 0; channelIndex < channels.size(); ++channelIndex)
    {
        const AnimChannel& channel = channels[channelIndex];
        if (channel.path != AnimPath::MorphWeight)
            binding.Bones[channelIndex] = skeleton.BoneOfChannel(channel);
    }
    return binding;
}

void LogClipChannelBinding(uint32 skeletonId, uint32 clipIndex, const SkeletonData& skeleton, const AnimationClipData* data,
                           const ClipChannelBones& binding)
{
    const std::span<const AnimationClipData::Track> tracks =
        data ? data->Tracks() : std::span<const AnimationClipData::Track>{};
    LogClipChannelBindingImpl(
        skeletonId, clipIndex, skeleton, tracks, binding,
        [](const AnimationClipData::Track& t) { return t.Path; },
        [](const AnimationClipData::Track& t) -> std::string_view { return t.TargetName; },
        [](const AnimationClipData::Track& t) { return t.BoneIndex; });
}

void LogClipChannelBinding(uint32 skeletonId, uint32 clipIndex, const SkeletonData& skeleton, const AnimationClip& clip,
                           const ClipChannelBones& binding)
{
    LogClipChannelBindingImpl(
        skeletonId, clipIndex, skeleton, clip.GetChannels(), binding,
        [](const AnimChannel& c) { return c.path; },
        [](const AnimChannel& c) -> std::string_view { return c.targetName; },
        [](const AnimChannel& c) { return c.boneIndex; });
}

}} // namespace GameEngine::Animation
