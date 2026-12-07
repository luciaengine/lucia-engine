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

} // namespace

ClipChannelBones BindClipChannels(const SkeletonData& skeleton, const AnimationClip& clip)
{
    ClipChannelBones binding;
    const SharedPtr<const AnimationClipData> data = clip.GetRuntimeData();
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

void LogClipChannelBinding(uint32 skeletonId, uint32 clipIndex, const SkeletonData& skeleton, const AnimationClip& clip,
                           const ClipChannelBones& binding)
{
    const SharedPtr<const AnimationClipData> data = clip.GetRuntimeData();
    const std::span<const AnimationClipData::Track> tracks =
        data ? data->Tracks() : std::span<const AnimationClipData::Track>{};
    uint32 resolvedByName = 0;
    uint32 dropped = 0;
    std::vector<std::string_view> unmatchedNames;
    for (size_t channelIndex = 0; channelIndex < tracks.size() && channelIndex < binding.Bones.size(); ++channelIndex)
    {
        const AnimationClipData::Track& track = tracks[channelIndex];
        if (track.Path == AnimPath::MorphWeight)
            continue;
        const uint32 bone = binding.Bones[channelIndex];
        if (bone == UINT32_MAX)
        {
            ++dropped;
            if (!track.TargetName.empty() && std::ranges::find(unmatchedNames, track.TargetName) == unmatchedNames.end())
                unmatchedNames.push_back(track.TargetName);
            continue;
        }
        if (bone != track.BoneIndex)
            ++resolvedByName;
    }

    const uint32 boneCount = skeleton.BoneCount;
    Logger::Log::Info("AnimationSampling: skeletonBones={} clipChannels={} | resolvedByName={} dropped={} | "
                      "skeletonId={} clipIndex={}",
                      boneCount, tracks.size(), resolvedByName, dropped, skeletonId, clipIndex);
    std::vector<std::string_view> skeletonHead;
    for (uint32 i = 0; i < std::min(boneCount, kLoggedHeadNames); ++i)
        if (i < skeleton.BoneNames.size() && !skeleton.BoneNames[i].empty())
            skeletonHead.push_back(skeleton.BoneNames[i]);
    std::vector<std::string_view> clipHead;
    for (size_t i = 0; i < std::min<size_t>(tracks.size(), kLoggedHeadNames); ++i)
        if (!tracks[i].TargetName.empty())
            clipHead.push_back(tracks[i].TargetName);
    Logger::Log::Info("AnimationSampling: skel head=[{}] | clip head=[{}]", Join(skeletonHead, ", "),
                      Join(clipHead, ", "));
    if (!unmatchedNames.empty())
    {
        const size_t shown = std::min(unmatchedNames.size(), kLoggedUnmatchedNames);
        Logger::Log::Info("AnimationSampling: unmatched clip bones (first {} of {}): [{}]", kLoggedUnmatchedNames,
                          unmatchedNames.size(), Join(std::span(unmatchedNames).first(shown), ", "));
    }
}

}} // namespace GameEngine::Animation
