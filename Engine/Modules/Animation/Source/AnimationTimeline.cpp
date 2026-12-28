#include "Animation/AnimationTimeline.h"

#include "Animation/TimelineAsset.h"
#include "Animation/TimelineSerializer.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>
#include <span>
#include <tuple>
#include <utility>

namespace GameEngine
{
namespace Animation
{

namespace
{

constexpr uint8 kQuaternionComponentCount = 4;
constexpr uint32 kMaxSubSequenceLoopIterations = 1024;
constexpr float32 kCameraCutBoundaryEpsilon = 1e-6f;

void ClearCameraCut(CameraCutEvaluation& cut)
{
    cut.HasActiveCut = false;
    cut.IsBlending = false;
    cut.LockToCut = false;
    cut.PrimaryTrackIndex = 0;
    cut.PrimaryClipIndex = 0;
    cut.PrimaryDepth = 0;
    cut.PrimaryCameraGuid = GUID();
    cut.PrimaryBindingId.clear();
    cut.PrimaryClipName.clear();
    cut.PrimaryLocalTime = 0.0f;
    cut.PrimaryPriority = 0;

    cut.HasSecondaryCut = false;
    cut.SecondaryTrackIndex = 0;
    cut.SecondaryClipIndex = 0;
    cut.SecondaryDepth = 0;
    cut.SecondaryCameraGuid = GUID();
    cut.SecondaryBindingId.clear();
    cut.SecondaryClipName.clear();
    cut.SecondaryLocalTime = 0.0f;
    cut.SecondaryPriority = 0;

    cut.BlendWeight = 0.0f;
}

std::string JoinTargetPath(std::string_view prefix, std::string_view path)
{
    if (prefix.empty())
        return std::string(path);
    if (path.empty())
        return std::string(prefix);
    const bool prefixSlash = prefix.ends_with('/');
    const bool pathSlash = path.starts_with('/');
    if (prefixSlash && pathSlash)
    {
        std::string out(prefix);
        out.append(path.substr(1));
        return out;
    }
    if (prefixSlash || pathSlash)
    {
        std::string out(prefix);
        out.append(path);
        return out;
    }
    std::string out;
    out.reserve(prefix.size() + 1 + path.size());
    out.append(prefix);
    out.push_back('/');
    out.append(path);
    return out;
}

std::filesystem::path NormalizePathForCycle(const std::filesystem::path& path)
{
    return path.empty() ? std::filesystem::path{} : path.lexically_normal();
}

Mathematics::Quaternion ReadNormalizedQuaternion(const Mathematics::Vector4& value)
{
    const glm::quat raw(value[3], value[0], value[1], value[2]);
    if (glm::dot(raw, raw) <= 1e-12f)
        return Mathematics::Quaternion::Identity();
    return Mathematics::Quaternion(glm::normalize(raw));
}

Mathematics::Vector4 PackQuaternion(const Mathematics::Quaternion& rotation)
{
    const glm::quat raw = rotation.GetGLM();
    const glm::quat unit = (glm::dot(raw, raw) <= 1e-12f) ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f) : glm::normalize(raw);
    return Mathematics::Vector4(unit.x, unit.y, unit.z, unit.w);
}

float32 QuaternionAngleRadians(const Mathematics::Quaternion& a, const Mathematics::Quaternion& b)
{
    const float32 absDot = std::clamp(std::abs(glm::dot(a.GetGLM(), b.GetGLM())), 0.0f, 1.0f);
    return 2.0f * std::acos(absDot);
}

bool TrackSlerpsAsQuaternion(const TimelineTrack& track, uint8 componentCount)
{
    if (componentCount != kQuaternionComponentCount)
        return false;
    if (track.Type == TimelineTrackType::Rotation3D)
        return true;
    return track.PropertyPath == kTransformRotationPropertyPath
        && (track.Type == TimelineTrackType::Property || track.Type == TimelineTrackType::Bezier);
}

void SlerpQuaternionKeys(const TimelineValueKey& left,
                         const TimelineValueKey& right,
                         float32 t,
                         Mathematics::Vector4& outValue)
{
    using Mathematics::Quaternion;
    const Quaternion leftRotation = ReadNormalizedQuaternion(left.Value);
    const Quaternion rightRotation = ReadNormalizedQuaternion(right.Value);
    outValue = PackQuaternion(Quaternion::Slerp(leftRotation, rightRotation, t));
}

bool IsTrackEventInRange(float32 keyTime, float32 previousTime, float32 currentTime, float32 duration, bool loop)
{
    if (loop && duration > 0.0f)
    {
        const float32 wrappedPrevious = Math::Wrap(previousTime, duration);
        const float32 wrappedCurrent = Math::Wrap(currentTime, duration);
        if (wrappedPrevious <= wrappedCurrent)
            return keyTime > wrappedPrevious && keyTime <= wrappedCurrent;
        return keyTime > wrappedPrevious || keyTime <= wrappedCurrent;
    }

    if (previousTime <= currentTime)
        return keyTime > previousTime && keyTime <= currentTime;
    return keyTime > currentTime && keyTime <= previousTime;
}

// Handles are offsets in (seconds, value). Clamp their time coordinates to
// this segment so the curve remains a single-valued function of time.
float32 SampleBezierSegment(const TimelineValueKey& left, const TimelineValueKey& right,
                           uint8 component, float32 time)
{
    const double duration = static_cast<double>(right.Time) - left.Time;
    auto cubic = [](double a, double b, double c, double d, double t) {
        const double s = 1.0 - t;
        return s * s * s * a + 3.0 * s * s * t * b + 3.0 * s * t * t * c + t * t * t * d;
    };
    double x1 = std::clamp(static_cast<double>(left.OutHandle[0]), 0.0, duration);
    double x2 = std::clamp(duration + right.InHandle[0], 0.0, duration);
    double y1 = left.Value[component] + left.OutHandle[1];
    double y2 = right.Value[component] + right.InHandle[1];
    if (left.HandleMode == TimelineBezierHandleMode::Linear)
    {
        x1 = duration / 3.0;
        y1 = left.Value[component] + (right.Value[component] - left.Value[component]) / 3.0;
    }
    if (right.HandleMode == TimelineBezierHandleMode::Linear)
    {
        x2 = duration * 2.0 / 3.0;
        y2 = left.Value[component] + (right.Value[component] - left.Value[component]) * 2.0 / 3.0;
    }
    double low = 0.0;
    double high = 1.0;
    const double target = static_cast<double>(time) - left.Time;
    for (int iteration = 0; iteration < 40; ++iteration)
    {
        const double t = (low + high) * 0.5;
        if (cubic(0.0, x1, x2, duration, t) < target) low = t;
        else high = t;
    }
    return static_cast<float32>(cubic(left.Value[component], y1, y2, right.Value[component], (low + high) * 0.5));
}

bool EvaluateValueTrackAt(const TimelineTrack& track,
                          float32 time,
                          Mathematics::Vector4& outValue,
                          uint8& outComponentCount)
{
    if (track.ValueKeys.empty())
        return false;

    outValue = Mathematics::Vector4();
    const auto& keys = track.ValueKeys;
    if (time <= keys.front().Time || keys.size() == 1)
    {
        outComponentCount = keys.front().ComponentCount;
        outValue = keys.front().Value;
        return true;
    }
    if (time >= keys.back().Time)
    {
        outComponentCount = keys.back().ComponentCount;
        outValue = keys.back().Value;
        return true;
    }

    auto upper = std::upper_bound(keys.begin(), keys.end(), time,
        [](float32 value, const TimelineValueKey& key) { return value < key.Time; });
    const TimelineValueKey& right = *upper;
    const TimelineValueKey& left = *(upper - 1);
    const float32 denom = std::max(0.00001f, right.Time - left.Time);
    float32 t = Math::Clamp01((time - left.Time) / denom);
    if (track.UpdateMode == TimelineTrackUpdateMode::Discrete)
        t = 0.0f;
    else if (track.Interpolation == TimelineTrackInterpolation::Nearest)
        t = (t < 0.5f) ? 0.0f : 1.0f;
    else if (track.Interpolation == TimelineTrackInterpolation::Cubic)
        t = Math::SmoothStep(0.0f, 1.0f, t);
    outComponentCount = std::clamp<uint8>(std::max(left.ComponentCount, right.ComponentCount), 1, 4);
    if (TrackSlerpsAsQuaternion(track, outComponentCount))
    {
        // Four-component rotation is quaternion x,y,z,w. Slerp, not
        // per-component lerp: a raw lerp of the four floats does not stay
        // unit-length and visibly shrinks and wobbles mid-turn.
        SlerpQuaternionKeys(left, right, t, outValue);
    }
    else
    {
        for (uint8 component = 0; component < outComponentCount; ++component)
        {
            if (track.Type == TimelineTrackType::Bezier && track.UpdateMode != TimelineTrackUpdateMode::Discrete)
                outValue[component] = SampleBezierSegment(left, right, component, time);
            else
                outValue[component] = Math::Lerp(left.Value[component], right.Value[component], t);
        }
    }
    return true;
}

void SampleValueTrack(const TimelineTrack& track, uint32 trackIndex, float32 time, TimelineEvaluationResult& result)
{
    TimelineValueSample sample;
    sample.TrackIndex = trackIndex;
    sample.TrackType = track.Type;
    if (!EvaluateValueTrackAt(track, time, sample.Value, sample.ComponentCount))
        return;
    result.ValueSamples.push_back(std::move(sample));
}

void SampleAnimationKeyTrack(const TimelineTrack& track, uint32 trackIndex, float32 time, TimelineEvaluationResult& result)
{
    if (track.AnimationKeys.empty())
        return;

    const TimelineAnimationKey* active = nullptr;
    uint32 activeIndex = 0;
    for (uint32 keyIndex = 0; keyIndex < static_cast<uint32>(track.AnimationKeys.size()); ++keyIndex)
    {
        const TimelineAnimationKey& key = track.AnimationKeys[keyIndex];
        if (key.Time <= time)
        {
            active = &key;
            activeIndex = keyIndex;
        }
        else
            break;
    }
    if (!active)
        return;

    TimelineClipSample sample;
    sample.TrackIndex = trackIndex;
    sample.TrackType = TimelineTrackType::Animation;
    sample.Source = TimelineClipSource::AnimationKey;
    sample.SourceIndex = activeIndex;
    sample.ClipGuid = active->AnimationGuid;
    sample.ClipAssetType = AssetType::Animation;
    sample.LocalTime = std::max(0.0f, (time - active->Time) * std::max(0.0f, active->SpeedScale));
    sample.Weight = 1.0f;
    result.ActiveClips.push_back(std::move(sample));
}

void SampleClipTrack(const TimelineTrack& track, uint32 trackIndex, float32 time, TimelineEvaluationResult& result)
{
    for (uint32 clipIndex = 0; clipIndex < static_cast<uint32>(track.Clips.size()); ++clipIndex)
    {
        const TimelineClip& clip = track.Clips[clipIndex];
        if (clip.Muted)
            continue;

        const float32 length = std::max(0.0f, clip.OutTime - clip.InTime);
        const float32 clipStart = clip.OffsetOnTimeline;
        const float32 clipEnd = clipStart + length;
        if (length <= 0.0f || time < clipStart || time > clipEnd)
            continue;

        const float32 elapsed = time - clipStart;
        const float32 remaining = clipEnd - time;
        float32 weight = 1.0f;
        if (clip.FadeInDuration > 0.0f)
            weight = std::min(weight, elapsed / clip.FadeInDuration);
        if (clip.FadeOutDuration > 0.0f)
            weight = std::min(weight, remaining / clip.FadeOutDuration);

        TimelineClipSample sample;
        sample.TrackIndex = trackIndex;
        sample.TrackType = track.Type;
        sample.Source = TimelineClipSource::Clip;
        sample.SourceIndex = clipIndex;
        sample.ClipGuid = clip.ClipGuid;
        sample.ClipAssetType = clip.ClipAssetType;
        sample.LocalTime = clip.InTime + elapsed;
        sample.Weight = Math::Clamp01(weight);
        result.ActiveClips.push_back(std::move(sample));
    }
}

void SampleSpriteKeyTrack(const TimelineTrack& track, uint32 trackIndex, float32 time, TimelineEvaluationResult& result)
{
    if (track.SpriteKeys.empty())
        return;

    uint32 selectedIndex = 0;
    bool found = false;
    for (uint32 i = 0; i < static_cast<uint32>(track.SpriteKeys.size()); ++i)
    {
        if (track.SpriteKeys[i].Time <= time)
        {
            selectedIndex = i;
            found = true;
        }
        else
        {
            break;
        }
    }
    if (!found)
        return;

    const TimelineSpriteKey& key = track.SpriteKeys[selectedIndex];
    TimelineSpriteSample sample;
    sample.TrackIndex = trackIndex;
    sample.KeyIndex = selectedIndex;
    sample.SpriteFramesGuid = key.SpriteFramesGuid;
    sample.AnimationName = key.AnimationName;
    sample.FrameIndex = key.FrameIndex;
    sample.SpeedScale = key.SpeedScale;
    sample.FlipX = key.FlipX;
    sample.FlipY = key.FlipY;
    sample.LocalTime = std::max(0.0f, time - key.Time) * key.SpeedScale;
    result.SpriteSamples.push_back(std::move(sample));
}

struct CameraCutCandidate
{
    uint32 TrackIndex = 0;
    uint32 ClipIndex = 0;
    uint32 Depth = 0;
    int32 Priority = 0;
    float32 ParentStartTime = 0.0f;
    float32 LocalTime = 0.0f;
    float32 RawWeight = 1.0f;
    bool LockToCut = true;
    bool BoundaryOnly = false;
    GUID CameraEntityGuid;
    std::string BindingId;
    std::string ClipName;
};

struct SubSequenceStackFrame
{
    const Timeline* Pointer = nullptr;
    GUID SequenceGuid;
    std::filesystem::path NormalizedPath;
};

struct SubSequenceTraversalState
{
    const SubSequenceResolver* Resolver = nullptr;
    std::vector<SubSequenceStackFrame> Stack;
    std::vector<TimelineDiagnostic>* Diagnostics = nullptr;
    uint32 MaxDepth = kDefaultMaxTimelineNestingDepth;

    bool ContainsCycle(const Timeline* pointer,
                       const GUID& guid,
                       const std::filesystem::path& normalizedPath) const
    {
        for (const auto& frame : Stack)
        {
            if (pointer && frame.Pointer == pointer)
                return true;
            if (!guid.IsNull() && !frame.SequenceGuid.IsNull() && frame.SequenceGuid == guid)
                return true;
            if (!normalizedPath.empty() && !frame.NormalizedPath.empty() && frame.NormalizedPath == normalizedPath)
                return true;
        }
        return false;
    }

    void Report(TimelineDiagnosticCode code,
                const GUID& guid,
                const std::filesystem::path& sourcePath,
                uint32 depth,
                std::string message) const
    {
        if (!Diagnostics)
            return;
        TimelineDiagnostic diagnostic;
        diagnostic.Code = code;
        diagnostic.SequenceGuid = guid;
        diagnostic.SourcePath = sourcePath;
        diagnostic.Depth = depth;
        diagnostic.Message = std::move(message);
        Diagnostics->push_back(std::move(diagnostic));
    }
};

struct SubSequenceRange
{
    bool Active = false;
    float32 ParentStart = 0.0f;
    float32 ParentEnd = 0.0f;
    float32 ParentLength = 0.0f;
    float32 EffectiveTrimStart = 0.0f;
    float32 EffectiveTrimEnd = 0.0f;
    float32 TrimmedChildDuration = 0.0f;
    float32 Speed = 0.0f;
};

struct AffineTimeTransform
{
    float32 Scale = 1.0f;
    float32 Offset = 0.0f;

    float32 Apply(float32 localTime) const { return Offset + Scale * localTime; }
};

float32 ComputeTimelineLocalDuration(const Timeline& timeline)
{
    float32 duration = 0.0f;
    for (const auto& track : timeline.Tracks)
    {
        for (const auto& key : track.ValueKeys)
            duration = std::max(duration, key.Time);
        for (const auto& key : track.MethodKeys)
            duration = std::max(duration, key.Time);
        for (const auto& key : track.AudioKeys)
            duration = std::max(duration, key.Time);
        for (const auto& key : track.AnimationKeys)
            duration = std::max(duration, key.Time);
        for (const auto& key : track.SpriteKeys)
            duration = std::max(duration, key.Time);
        for (const auto& marker : track.Markers)
            duration = std::max(duration, marker.Time);
        for (const auto& clip : track.Clips)
            duration = std::max(duration, clip.OffsetOnTimeline + std::max(0.0f, clip.OutTime - clip.InTime));
        for (const auto& cut : track.CameraCuts)
            duration = std::max(duration, cut.EndTime);
        for (const auto& sub : track.SubSequences)
        {
            const float32 start = std::max(0.0f, sub.StartOffset);
            if (sub.DurationOverride > 0.0f)
            {
                duration = std::max(duration, start + sub.DurationOverride);
            }
            else if (sub.TimeScale > 0.0f && sub.TrimEnd > std::max(0.0f, sub.TrimStart))
            {
                duration = std::max(duration, start + (sub.TrimEnd - std::max(0.0f, sub.TrimStart)) / sub.TimeScale);
            }
        }
    }
    return duration;
}

SubSequenceRange ComputeSubSequenceRange(const SubSequenceClip& clip, float32 childDuration)
{
    SubSequenceRange range;
    if (clip.Muted)
        return range;

    range.EffectiveTrimStart = std::max(0.0f, clip.TrimStart);
    if (clip.TrimEnd > 0.0f)
    {
        if (clip.TrimEnd < range.EffectiveTrimStart)
            return range;
        range.EffectiveTrimEnd = clip.TrimEnd;
    }
    else
    {
        range.EffectiveTrimEnd = std::max(range.EffectiveTrimStart, childDuration);
    }

    range.TrimmedChildDuration = std::max(0.0f, range.EffectiveTrimEnd - range.EffectiveTrimStart);
    range.Speed = std::max(0.0f, clip.TimeScale);
    range.ParentStart = std::max(0.0f, clip.StartOffset);

    if (clip.DurationOverride > 0.0f)
    {
        range.ParentLength = clip.DurationOverride;
    }
    else if (range.Speed > 0.0f && range.TrimmedChildDuration > 0.0f)
    {
        range.ParentLength = range.TrimmedChildDuration / range.Speed;
    }
    else
    {
        return range;
    }

    range.ParentEnd = range.ParentStart + range.ParentLength;
    range.Active = range.ParentLength > 0.0f;
    return range;
}

float32 MapParentTimeToChildTime(const SubSequenceClip& clip,
                                 const SubSequenceRange& range,
                                 float32 parentTime,
                                 uint32* outLoopIteration = nullptr)
{
    const float32 elapsedParent = std::clamp(parentTime - range.ParentStart, 0.0f, range.ParentLength);
    const float32 scaledChildOffset = elapsedParent * range.Speed;
    if (clip.Loop && range.TrimmedChildDuration > 0.0f)
    {
        if (outLoopIteration)
            *outLoopIteration = static_cast<uint32>(std::max(0.0f, std::floor(scaledChildOffset / range.TrimmedChildDuration)));
        return range.EffectiveTrimStart + Math::Wrap(scaledChildOffset, range.TrimmedChildDuration);
    }
    if (outLoopIteration)
        *outLoopIteration = 0;
    return std::clamp(range.EffectiveTrimStart + scaledChildOffset, range.EffectiveTrimStart, range.EffectiveTrimEnd);
}

const Timeline* ResolveSubSequence(const SubSequenceClip& clip,
                                   uint32 nextDepth,
                                   SubSequenceTraversalState& traversal)
{
    if (!traversal.Resolver || !traversal.Resolver->Resolve)
        return nullptr;

    if (nextDepth > traversal.MaxDepth)
    {
        traversal.Report(TimelineDiagnosticCode::SubSequenceMaxDepthExceeded,
                         clip.SequenceGuid,
                         clip.SourcePath,
                         nextDepth,
                         std::format("Sub-sequence '{}' exceeded max nesting depth {}", clip.Name, traversal.MaxDepth));
        return nullptr;
    }

    const std::filesystem::path normalizedPath = NormalizePathForCycle(clip.SourcePath);
    if (traversal.ContainsCycle(nullptr, clip.SequenceGuid, normalizedPath))
    {
        traversal.Report(TimelineDiagnosticCode::SubSequenceCycleDetected,
                         clip.SequenceGuid,
                         clip.SourcePath,
                         nextDepth,
                         std::format("Sub-sequence '{}' introduces a recursion cycle", clip.Name));
        return nullptr;
    }

    const Timeline* child = traversal.Resolver->Resolve(clip.SequenceGuid, clip.SourcePath);
    if (!child)
    {
        traversal.Report(TimelineDiagnosticCode::SubSequenceUnresolved,
                         clip.SequenceGuid,
                         clip.SourcePath,
                         nextDepth,
                         std::format("Sub-sequence '{}' could not be resolved", clip.Name));
        return nullptr;
    }

    if (traversal.ContainsCycle(child, clip.SequenceGuid, normalizedPath))
    {
        traversal.Report(TimelineDiagnosticCode::SubSequenceCycleDetected,
                         clip.SequenceGuid,
                         clip.SourcePath,
                         nextDepth,
                         std::format("Sub-sequence '{}' resolves to an active ancestor timeline (cycle rejected)", clip.Name));
        return nullptr;
    }

    return child;
}

float32 ComputeTimelineDurationRecursive(const Timeline& timeline,
                                         uint32 depth,
                                         SubSequenceTraversalState& traversal)
{
    float32 duration = ComputeTimelineLocalDuration(timeline);
    if (!traversal.Resolver || !traversal.Resolver->Resolve)
        return duration;

    for (const auto& track : timeline.Tracks)
    {
        if (!track.Enabled || !TimelineTrackTypeUsesSubSequences(track.Type))
            continue;
        for (const auto& sub : track.SubSequences)
        {
            if (sub.Muted)
                continue;
            const Timeline* child = ResolveSubSequence(sub, depth + 1, traversal);
            if (!child)
                continue;
            traversal.Stack.push_back(SubSequenceStackFrame{child, sub.SequenceGuid, NormalizePathForCycle(sub.SourcePath)});
            const float32 childDuration = ComputeTimelineDurationRecursive(*child, depth + 1, traversal);
            traversal.Stack.pop_back();

            const SubSequenceRange range = ComputeSubSequenceRange(sub, childDuration);
            if (range.Active)
                duration = std::max(duration, range.ParentEnd);
        }
    }
    return duration;
}

void ValidateHierarchyRecursive(const Timeline& timeline,
                                uint32 depth,
                                SubSequenceTraversalState& traversal,
                                bool& outValid)
{
    for (const auto& track : timeline.Tracks)
    {
        if (!track.Enabled || !TimelineTrackTypeUsesSubSequences(track.Type))
            continue;
        for (const auto& sub : track.SubSequences)
        {
            if (sub.Muted)
                continue;
            const size_t diagnosticsBefore = traversal.Diagnostics ? traversal.Diagnostics->size() : 0;
            const Timeline* child = ResolveSubSequence(sub, depth + 1, traversal);
            if (!child)
            {
                if (traversal.Diagnostics)
                {
                    for (size_t i = diagnosticsBefore; i < traversal.Diagnostics->size(); ++i)
                    {
                        const auto code = (*traversal.Diagnostics)[i].Code;
                        if (code == TimelineDiagnosticCode::SubSequenceCycleDetected ||
                            code == TimelineDiagnosticCode::SubSequenceMaxDepthExceeded)
                        {
                            outValid = false;
                        }
                    }
                }
                continue;
            }
            traversal.Stack.push_back(SubSequenceStackFrame{child, sub.SequenceGuid, NormalizePathForCycle(sub.SourcePath)});
            ValidateHierarchyRecursive(*child, depth + 1, traversal, outValid);
            traversal.Stack.pop_back();
        }
    }
}

void CollectCameraCutCandidates(const Timeline& timeline,
                                float32 sampleTime,
                                float32 timelineDuration,
                                uint32 depth,
                                const AffineTimeTransform& toRootTime,
                                std::string_view targetPrefix,
                                std::vector<CameraCutCandidate>& outCandidates)
{
    for (uint32 trackIndex = 0; trackIndex < static_cast<uint32>(timeline.Tracks.size()); ++trackIndex)
    {
        const TimelineTrack& track = timeline.Tracks[trackIndex];
        if (!track.Enabled || !TimelineTrackTypeUsesCameraCuts(track.Type))
            continue;

        for (uint32 clipIndex = 0; clipIndex < static_cast<uint32>(track.CameraCuts.size()); ++clipIndex)
        {
            const CameraCutClip& cut = track.CameraCuts[clipIndex];
            if (cut.Muted || cut.EndTime <= cut.StartTime)
                continue;

            const bool inHalfOpen = (sampleTime >= cut.StartTime && sampleTime < cut.EndTime);
            const bool atEndBoundary = !inHalfOpen &&
                                       std::abs(sampleTime - cut.EndTime) <= kCameraCutBoundaryEpsilon &&
                                       std::abs(cut.EndTime - timelineDuration) <= kCameraCutBoundaryEpsilon;
            if (!inHalfOpen && !atEndBoundary)
                continue;

            const float32 elapsed = std::max(0.0f, sampleTime - cut.StartTime);
            const float32 remaining = std::max(0.0f, cut.EndTime - sampleTime);

            float32 inWeight = 1.0f;
            if (cut.BlendInDuration > 0.0f)
            {
                const float32 u = Math::Clamp01(elapsed / cut.BlendInDuration);
                inWeight = std::clamp(Math::EvalTweenEasing(cut.BlendInEasing, u), 0.0f, 1.0f);
            }
            float32 outWeight = 1.0f;
            if (cut.BlendOutDuration > 0.0f)
            {
                const float32 progress = Math::Clamp01(1.0f - (remaining / cut.BlendOutDuration));
                outWeight = std::clamp(1.0f - Math::EvalTweenEasing(cut.BlendOutEasing, progress), 0.0f, 1.0f);
            }

            CameraCutCandidate candidate;
            candidate.TrackIndex = trackIndex;
            candidate.ClipIndex = clipIndex;
            candidate.Depth = depth;
            candidate.Priority = cut.Priority;
            candidate.ParentStartTime = toRootTime.Apply(cut.StartTime);
            candidate.LocalTime = elapsed;
            candidate.RawWeight = std::min(inWeight, outWeight);
            candidate.LockToCut = cut.LockToCut;
            candidate.BoundaryOnly = atEndBoundary;
            candidate.CameraEntityGuid = cut.CameraEntityGuid;
            candidate.BindingId = cut.CameraBindingId.empty()
                                      ? std::string{}
                                      : JoinTargetPath(targetPrefix, cut.CameraBindingId);
            candidate.ClipName = cut.Name;
            outCandidates.push_back(std::move(candidate));
        }
    }
}

void FinalizeCameraCutSelection(std::vector<CameraCutCandidate>& candidates, CameraCutEvaluation& outCut)
{
    ClearCameraCut(outCut);
    if (candidates.empty())
        return;

    const bool hasStrictCandidate = std::any_of(candidates.begin(), candidates.end(),
                                                [](const CameraCutCandidate& c) { return !c.BoundaryOnly; });
    if (hasStrictCandidate)
    {
        std::erase_if(candidates, [](const CameraCutCandidate& c) { return c.BoundaryOnly; });
    }

    std::sort(candidates.begin(), candidates.end(), [](const CameraCutCandidate& a, const CameraCutCandidate& b) {
        return std::tie(a.Priority, a.ParentStartTime, a.Depth, a.TrackIndex, a.ClipIndex)
             > std::tie(b.Priority, b.ParentStartTime, b.Depth, b.TrackIndex, b.ClipIndex);
    });

    const CameraCutCandidate& primary = candidates[0];
    outCut.HasActiveCut = true;
    outCut.LockToCut = primary.LockToCut;
    outCut.PrimaryTrackIndex = primary.TrackIndex;
    outCut.PrimaryClipIndex = primary.ClipIndex;
    outCut.PrimaryDepth = primary.Depth;
    outCut.PrimaryCameraGuid = primary.CameraEntityGuid;
    outCut.PrimaryBindingId.assign(primary.BindingId);
    outCut.PrimaryClipName.assign(primary.ClipName);
    outCut.PrimaryLocalTime = primary.LocalTime;
    outCut.PrimaryPriority = primary.Priority;
    outCut.BlendWeight = std::clamp(primary.RawWeight, 0.0f, 1.0f);
    outCut.IsBlending = (outCut.BlendWeight < 1.0f - 1e-6f);

    if (candidates.size() >= 2)
    {
        const CameraCutCandidate& secondary = candidates[1];
        outCut.HasSecondaryCut = true;
        outCut.SecondaryTrackIndex = secondary.TrackIndex;
        outCut.SecondaryClipIndex = secondary.ClipIndex;
        outCut.SecondaryDepth = secondary.Depth;
        outCut.SecondaryCameraGuid = secondary.CameraEntityGuid;
        outCut.SecondaryBindingId.assign(secondary.BindingId);
        outCut.SecondaryClipName.assign(secondary.ClipName);
        outCut.SecondaryLocalTime = secondary.LocalTime;
        outCut.SecondaryPriority = secondary.Priority;
    }
}

void EmitMethodAndAudioEvents(const Timeline& timeline,
                              float32 previousTime,
                              float32 currentTime,
                              float32 rootDuration,
                              bool rootLoop,
                              const AffineTimeTransform& toRootTime,
                              bool hasClipBounds,
                              float32 clipRootStart,
                              float32 clipRootEnd,
                              float32 childTrimStart,
                              float32 childTrimEnd,
                              bool clipLoops,
                              std::vector<TimelineMethodEvent>& outMethodEvents,
                              std::vector<TimelineAudioEvent>& outAudioEvents)
{
    auto keyInRange = [&](float32 localKeyTime, float32& outRootTime) -> bool {
        if (hasClipBounds)
        {
            if (localKeyTime < childTrimStart)
                return false;
            if (clipLoops ? (localKeyTime >= childTrimEnd) : (localKeyTime > childTrimEnd))
                return false;
        }
        outRootTime = toRootTime.Apply(localKeyTime);
        if (hasClipBounds && (outRootTime < clipRootStart - kCameraCutBoundaryEpsilon ||
                              outRootTime > clipRootEnd + kCameraCutBoundaryEpsilon))
        {
            return false;
        }
        return IsTrackEventInRange(outRootTime, previousTime, currentTime, rootDuration, rootLoop);
    };

    for (uint32 trackIndex = 0; trackIndex < static_cast<uint32>(timeline.Tracks.size()); ++trackIndex)
    {
        const TimelineTrack& track = timeline.Tracks[trackIndex];
        if (!track.Enabled)
            continue;

        if (track.Type == TimelineTrackType::Method || track.Type == TimelineTrackType::Event)
        {
            for (const auto& key : track.MethodKeys)
            {
                float32 rootTime = key.Time;
                if (!keyInRange(key.Time, rootTime))
                    continue;
                TimelineMethodEvent event;
                event.TrackIndex = trackIndex;
                event.TrackType = track.Type;
                event.TrackName = track.Name;
                event.Time = rootTime;
                event.MethodName = key.MethodName;
                event.Arguments = key.Arguments;
                event.TypedArguments = key.TypedArguments;
                outMethodEvents.push_back(std::move(event));
            }
        }
        if (TimelineTrackTypeUsesAudioKeys(track.Type))
        {
            for (const auto& key : track.AudioKeys)
            {
                float32 rootTime = key.Time;
                if (!keyInRange(key.Time, rootTime))
                    continue;
                TimelineAudioEvent event;
                event.TrackIndex = trackIndex;
                event.TrackName = track.Name;
                event.Time = rootTime;
                event.AudioGuid = key.AudioGuid;
                event.SourcePath = key.SourcePath;
                event.Name = key.Name;
                event.StartOffset = key.StartOffset;
                event.EndOffset = key.EndOffset;
                event.VolumeDb = key.VolumeDb;
                event.PitchScale = key.PitchScale;
                event.UseBlend = track.UseBlend;
                outAudioEvents.push_back(std::move(event));
            }
        }
    }
}

void ComputeLoopIterationsForRange(const SubSequenceClip& clip,
                                   const SubSequenceRange& range,
                                   float32 localPrev,
                                   float32 localCurr,
                                   float32 parentDuration,
                                   bool parentLoop,
                                   uint32& outFirstIter,
                                   uint32& outLastIter)
{
    outFirstIter = 0;
    outLastIter = 0;
    if (!clip.Loop || range.TrimmedChildDuration <= 0.0f || range.Speed <= 0.0f)
        return;

    const float32 iterParentLength = range.TrimmedChildDuration / range.Speed;
    if (iterParentLength <= 0.0f)
        return;

    const uint32 maxPossibleIter = static_cast<uint32>(
        std::min<float32>(static_cast<float32>(kMaxSubSequenceLoopIterations - 1),
                          std::floor(range.ParentLength / iterParentLength)));

    if (parentLoop && parentDuration > 0.0f && Math::Wrap(localPrev, parentDuration) > Math::Wrap(localCurr, parentDuration))
    {
        outFirstIter = 0;
        outLastIter = maxPossibleIter;
        return;
    }

    const float32 lo = std::max(range.ParentStart, std::min(localPrev, localCurr));
    const float32 hi = std::min(range.ParentEnd, std::max(localPrev, localCurr));
    if (hi < range.ParentStart || lo > range.ParentEnd)
    {
        outFirstIter = 1;
        outLastIter = 0; // Empty range.
        return;
    }

    const float32 relLo = std::max(0.0f, lo - range.ParentStart);
    const float32 relHi = std::max(0.0f, hi - range.ParentStart);
    const float32 rawFirst = std::floor(relLo / iterParentLength);
    if (!(rawFirst <= static_cast<float32>(maxPossibleIter)))
    {
        outFirstIter = 1;
        outLastIter = 0;
        return;
    }
    outFirstIter = static_cast<uint32>(std::max(0.0f, rawFirst));
    const float32 rawLast = std::floor(relHi / iterParentLength);
    outLastIter = (rawLast >= static_cast<float32>(maxPossibleIter))
                      ? maxPossibleIter
                      : static_cast<uint32>(std::max(0.0f, rawLast));
    if (outLastIter >= outFirstIter + kMaxSubSequenceLoopIterations)
        outLastIter = outFirstIter + kMaxSubSequenceLoopIterations - 1;
}

void EvaluateNestedSubSequences(const Timeline& timeline,
                                float32 sampleTime,
                                float32 timelineDuration,
                                float32 rootPrev,
                                float32 rootCurr,
                                float32 rootDuration,
                                bool rootLoop,
                                uint32 depth,
                                float32 accumulatedWeight,
                                const AffineTimeTransform& toRootTime,
                                std::string_view targetPrefix,
                                bool collectSamples,
                                bool emitEvents,
                                SubSequenceTraversalState& traversal,
                                std::vector<CameraCutCandidate>& cameraCandidates,
                                std::vector<TimelineMethodEvent>& outMethodEvents,
                                std::vector<TimelineAudioEvent>& outAudioEvents,
                                FlattenedSequenceResult* outFlattened,
                                std::vector<TimelineSubSequenceSample>* outActiveSubs)
{
    if (!traversal.Resolver || !traversal.Resolver->Resolve)
        return;

    for (uint32 trackIndex = 0; trackIndex < static_cast<uint32>(timeline.Tracks.size()); ++trackIndex)
    {
        const TimelineTrack& track = timeline.Tracks[trackIndex];
        if (!track.Enabled || !TimelineTrackTypeUsesSubSequences(track.Type))
            continue;

        for (uint32 clipIndex = 0; clipIndex < static_cast<uint32>(track.SubSequences.size()); ++clipIndex)
        {
            const SubSequenceClip& sub = track.SubSequences[clipIndex];
            if (sub.Muted)
                continue;

            const Timeline* child = ResolveSubSequence(sub, depth + 1, traversal);
            if (!child)
                continue;

            const std::filesystem::path normalizedPath = NormalizePathForCycle(sub.SourcePath);
            traversal.Stack.push_back(SubSequenceStackFrame{child, sub.SequenceGuid, normalizedPath});
            // Silence diagnostics while probing child duration so each cycle/depth error is reported once.
            auto* savedDiagnostics = traversal.Diagnostics;
            traversal.Diagnostics = nullptr;
            const float32 childDuration = ComputeTimelineDurationRecursive(*child, depth + 1, traversal);
            traversal.Diagnostics = savedDiagnostics;

            const SubSequenceRange range = ComputeSubSequenceRange(sub, childDuration);
            if (!range.Active)
            {
                traversal.Stack.pop_back();
                continue;
            }

            const std::string childPrefix = JoinTargetPath(targetPrefix, sub.TargetPathPrefix);
            const float32 childWeight = accumulatedWeight * std::max(0.0f, sub.Weight);

            if (collectSamples)
            {
                const bool insideHalfOpen = (sampleTime >= range.ParentStart && sampleTime < range.ParentEnd);
                const bool atEndBoundary = !insideHalfOpen &&
                                           std::abs(sampleTime - range.ParentEnd) <= kCameraCutBoundaryEpsilon &&
                                           std::abs(range.ParentEnd - timelineDuration) <= kCameraCutBoundaryEpsilon;
                if (insideHalfOpen || atEndBoundary)
                {
                    uint32 sampleLoopIter = 0;
                    const float32 childSampleTime = MapParentTimeToChildTime(sub, range, sampleTime, &sampleLoopIter);
                    if (outActiveSubs && depth == 0)
                    {
                        TimelineSubSequenceSample subSample;
                        subSample.TrackIndex = trackIndex;
                        subSample.ClipIndex = clipIndex;
                        subSample.SequenceGuid = sub.SequenceGuid;
                        subSample.LocalTime = childSampleTime;
                        subSample.Weight = childWeight;
                        outActiveSubs->push_back(std::move(subSample));
                    }

                    AffineTimeTransform sampleToRoot = toRootTime;
                    if (range.Speed > 0.0f)
                    {
                        const float32 iterLocalStart = range.ParentStart +
                            (static_cast<float32>(sampleLoopIter) * range.TrimmedChildDuration) / range.Speed;
                        sampleToRoot.Scale = toRootTime.Scale / range.Speed;
                        sampleToRoot.Offset = toRootTime.Offset +
                            toRootTime.Scale * (iterLocalStart - range.EffectiveTrimStart / range.Speed);
                    }
                    else
                    {
                        sampleToRoot.Scale = 0.0f;
                        sampleToRoot.Offset = toRootTime.Apply(range.ParentStart);
                    }

                    CollectCameraCutCandidates(*child, childSampleTime, childDuration, depth + 1,
                                               sampleToRoot, childPrefix, cameraCandidates);

                    if (outFlattened)
                    {
                        const float32 rootSampleTime = toRootTime.Apply(sampleTime);
                        for (const auto& childTrack : child->Tracks)
                        {
                            if (!childTrack.Enabled)
                                continue;
                            if (TimelineTrackTypeUsesValueKeys(childTrack.Type))
                            {
                                FlattenedValueSample sample;
                                if (EvaluateValueTrackAt(childTrack, childSampleTime, sample.Value, sample.ComponentCount))
                                {
                                    sample.TrackName = childTrack.Name;
                                    sample.TargetPath = JoinTargetPath(childPrefix, childTrack.TargetPath);
                                    sample.PropertyPath = childTrack.PropertyPath;
                                    sample.TrackType = childTrack.Type;
                                    sample.Depth = depth + 1;
                                    sample.ParentTime = rootSampleTime;
                                    sample.LocalTime = childSampleTime;
                                    sample.Weight = childWeight;
                                    outFlattened->ValueSamples.push_back(std::move(sample));
                                }
                            }
                            if (TimelineTrackTypeUsesClips(childTrack.Type))
                            {
                                for (const auto& clip : childTrack.Clips)
                                {
                                    if (clip.Muted)
                                        continue;
                                    const float32 len = std::max(0.0f, clip.OutTime - clip.InTime);
                                    const float32 cStart = clip.OffsetOnTimeline;
                                    const float32 cEnd = cStart + len;
                                    if (len <= 0.0f || childSampleTime < cStart || childSampleTime > cEnd)
                                        continue;
                                    const float32 elapsed = childSampleTime - cStart;
                                    const float32 remaining = cEnd - childSampleTime;
                                    float32 weight = 1.0f;
                                    if (clip.FadeInDuration > 0.0f)
                                        weight = std::min(weight, elapsed / clip.FadeInDuration);
                                    if (clip.FadeOutDuration > 0.0f)
                                        weight = std::min(weight, remaining / clip.FadeOutDuration);

                                    FlattenedClipSample flatClip;
                                    flatClip.TrackName = childTrack.Name;
                                    flatClip.TargetPath = JoinTargetPath(childPrefix, childTrack.TargetPath);
                                    flatClip.ClipName = clip.Name;
                                    flatClip.TrackType = childTrack.Type;
                                    flatClip.ClipGuid = clip.ClipGuid;
                                    flatClip.ClipAssetType = clip.ClipAssetType;
                                    flatClip.Depth = depth + 1;
                                    flatClip.ParentTime = rootSampleTime;
                                    flatClip.LocalTime = clip.InTime + elapsed;
                                    flatClip.Weight = Math::Clamp01(weight) * childWeight;
                                    outFlattened->ActiveClips.push_back(std::move(flatClip));
                                }
                            }
                            if (TimelineTrackTypeUsesAnimationKeys(childTrack.Type) && !childTrack.AnimationKeys.empty())
                            {
                                const TimelineAnimationKey* active = nullptr;
                                for (const auto& key : childTrack.AnimationKeys)
                                {
                                    if (key.Time <= childSampleTime)
                                        active = &key;
                                    else
                                        break;
                                }
                                if (active)
                                {
                                    FlattenedClipSample flatClip;
                                    flatClip.TrackName = childTrack.Name;
                                    flatClip.TargetPath = JoinTargetPath(childPrefix, childTrack.TargetPath);
                                    flatClip.ClipName = active->AnimationName;
                                    flatClip.TrackType = TimelineTrackType::Animation;
                                    flatClip.ClipGuid = active->AnimationGuid;
                                    flatClip.ClipAssetType = AssetType::Animation;
                                    flatClip.Depth = depth + 1;
                                    flatClip.ParentTime = rootSampleTime;
                                    flatClip.LocalTime = std::max(0.0f, (childSampleTime - active->Time) * std::max(0.0f, active->SpeedScale));
                                    flatClip.Weight = childWeight;
                                    outFlattened->ActiveClips.push_back(std::move(flatClip));
                                }
                            }
                            if (TimelineTrackTypeUsesSpriteKeys(childTrack.Type) && !childTrack.SpriteKeys.empty())
                            {
                                const TimelineSpriteKey* active = nullptr;
                                for (const auto& key : childTrack.SpriteKeys)
                                {
                                    if (key.Time <= childSampleTime)
                                        active = &key;
                                    else
                                        break;
                                }
                                if (active)
                                {
                                    FlattenedSpriteSample flatSprite;
                                    flatSprite.TrackName = childTrack.Name;
                                    flatSprite.TargetPath = JoinTargetPath(childPrefix, childTrack.TargetPath);
                                    flatSprite.SpriteFramesGuid = active->SpriteFramesGuid;
                                    flatSprite.AnimationName = active->AnimationName;
                                    flatSprite.FrameIndex = active->FrameIndex;
                                    flatSprite.Depth = depth + 1;
                                    flatSprite.ParentTime = rootSampleTime;
                                    flatSprite.LocalTime = std::max(0.0f, childSampleTime - active->Time) * active->SpeedScale;
                                    flatSprite.SpeedScale = active->SpeedScale;
                                    flatSprite.FlipX = active->FlipX;
                                    flatSprite.FlipY = active->FlipY;
                                    outFlattened->SpriteSamples.push_back(std::move(flatSprite));
                                }
                            }
                        }
                    }

                    EvaluateNestedSubSequences(*child, childSampleTime, childDuration,
                                               rootPrev, rootCurr, rootDuration, rootLoop,
                                               depth + 1, childWeight, sampleToRoot, childPrefix,
                                               true, false,
                                               traversal, cameraCandidates, outMethodEvents, outAudioEvents,
                                               outFlattened, nullptr);
                }
            }

            if (emitEvents && range.Speed > 0.0f && toRootTime.Scale > 0.0f)
            {
                const float32 localPrev = (rootPrev - toRootTime.Offset) / toRootTime.Scale;
                const float32 localCurr = (rootCurr - toRootTime.Offset) / toRootTime.Scale;
                uint32 firstIter = 0;
                uint32 lastIter = 0;
                ComputeLoopIterationsForRange(sub, range, localPrev, localCurr,
                                              depth == 0 ? rootDuration : timelineDuration,
                                              depth == 0 ? rootLoop : false,
                                              firstIter, lastIter);
                const float32 clipRootStart = toRootTime.Apply(range.ParentStart);
                const float32 clipRootEnd = toRootTime.Apply(range.ParentEnd);
                for (uint32 iter = firstIter; iter <= lastIter; ++iter)
                {
                    const float32 iterLocalStart = range.ParentStart +
                        (static_cast<float32>(iter) * range.TrimmedChildDuration) / range.Speed;
                    AffineTimeTransform iterToRoot;
                    iterToRoot.Scale = toRootTime.Scale / range.Speed;
                    iterToRoot.Offset = toRootTime.Offset +
                        toRootTime.Scale * (iterLocalStart - range.EffectiveTrimStart / range.Speed);
                    EmitMethodAndAudioEvents(*child, rootPrev, rootCurr, rootDuration, rootLoop,
                                             iterToRoot, true, clipRootStart, clipRootEnd,
                                             range.EffectiveTrimStart, range.EffectiveTrimEnd, sub.Loop,
                                             outMethodEvents, outAudioEvents);
                    EvaluateNestedSubSequences(*child, -1.0f, childDuration,
                                               rootPrev, rootCurr, rootDuration, rootLoop,
                                               depth + 1, childWeight, iterToRoot, childPrefix,
                                               false, true,
                                               traversal, cameraCandidates, outMethodEvents, outAudioEvents,
                                               nullptr, nullptr);
                }
            }

            traversal.Stack.pop_back();
        }
    }
}

uint8 ChannelComponentCount(TakeRecorderChannelType channel)
{
    switch (channel)
    {
        case TakeRecorderChannelType::Position3D:
        case TakeRecorderChannelType::Scale3D:
            return 3;
        case TakeRecorderChannelType::Rotation3D:
            return 4;
        case TakeRecorderChannelType::FloatProperty:
        case TakeRecorderChannelType::CameraCut:
        default:
            return 1;
    }
}

TimelineTrackType ChannelToTimelineTrackType(TakeRecorderChannelType channel)
{
    switch (channel)
    {
        case TakeRecorderChannelType::Position3D: return TimelineTrackType::Position3D;
        case TakeRecorderChannelType::Rotation3D: return TimelineTrackType::Rotation3D;
        case TakeRecorderChannelType::Scale3D: return TimelineTrackType::Scale3D;
        case TakeRecorderChannelType::CameraCut: return TimelineTrackType::CameraCut;
        case TakeRecorderChannelType::FloatProperty:
        default:
            return TimelineTrackType::Property;
    }
}

float32 ChannelTolerance(const TakeRecorderConfig& config, TakeRecorderChannelType channel)
{
    switch (channel)
    {
        case TakeRecorderChannelType::Position3D: return std::max(0.0f, config.PositionTolerance);
        case TakeRecorderChannelType::Rotation3D: return std::max(0.0f, config.RotationTolerance);
        case TakeRecorderChannelType::Scale3D: return std::max(0.0f, config.ScaleTolerance);
        case TakeRecorderChannelType::FloatProperty:
        default:
            return std::max(0.0f, config.FloatTolerance);
    }
}

std::vector<TakeRecorderSample> ResampleFixedInterval(const std::vector<TakeRecorderSample>& sorted,
                                                      TakeRecorderChannelType channel,
                                                      float32 interval)
{
    if (sorted.size() <= 1 || interval <= 0.0f)
        return sorted;

    const float32 startTime = sorted.front().Time;
    const float32 endTime = sorted.back().Time;
    if (endTime <= startTime)
        return {sorted.front()};

    const uint8 components = ChannelComponentCount(channel);
    const bool isRotation = (channel == TakeRecorderChannelType::Rotation3D);

    std::vector<TakeRecorderSample> resampled;
    const size_t estimated = static_cast<size_t>(std::ceil((endTime - startTime) / interval)) + 2;
    resampled.reserve(std::min<size_t>(estimated, 1000000u));

    size_t cursor = 0;
    auto sampleAt = [&](float32 t) -> TakeRecorderSample {
        while (cursor + 1 < sorted.size() && sorted[cursor + 1].Time < t)
            ++cursor;
        TakeRecorderSample out;
        out.Time = t;
        out.ComponentCount = components;
        if (cursor + 1 >= sorted.size() || t <= sorted[cursor].Time)
        {
            out.Value = sorted[cursor].Value;
            return out;
        }
        const TakeRecorderSample& left = sorted[cursor];
        const TakeRecorderSample& right = sorted[cursor + 1];
        const float32 denom = std::max(1e-6f, right.Time - left.Time);
        const float32 u = Math::Clamp01((t - left.Time) / denom);
        if (isRotation)
        {
            out.Value = PackQuaternion(
                Mathematics::Quaternion::Slerp(ReadNormalizedQuaternion(left.Value),
                                               ReadNormalizedQuaternion(right.Value), u));
        }
        else
        {
            for (uint8 c = 0; c < components; ++c)
                out.Value[c] = Math::Lerp(left.Value[c], right.Value[c], u);
        }
        return out;
    };

    for (float32 t = startTime; t < endTime - 1e-6f; t += interval)
        resampled.push_back(sampleAt(t));
    resampled.push_back(sampleAt(endTime));
    return resampled;
}

std::vector<TakeRecorderSample> SimplifyRdp(const std::vector<TakeRecorderSample>& samples,
                                            TakeRecorderChannelType channel,
                                            float32 tolerance)
{
    if (samples.size() <= 2)
        return samples;

    const uint8 components = ChannelComponentCount(channel);
    const bool isRotation = (channel == TakeRecorderChannelType::Rotation3D);
    std::vector<uint8> keep(samples.size(), 0);
    keep.front() = 1;
    keep.back() = 1;

    std::vector<std::pair<size_t, size_t>> stack;
    stack.emplace_back(0, samples.size() - 1);

    while (!stack.empty())
    {
        const auto [startIdx, endIdx] = stack.back();
        stack.pop_back();
        if (endIdx <= startIdx + 1)
            continue;

        const TakeRecorderSample& a = samples[startIdx];
        const TakeRecorderSample& b = samples[endIdx];
        const float32 span = std::max(1e-6f, b.Time - a.Time);

        const Mathematics::Quaternion qA = isRotation ? ReadNormalizedQuaternion(a.Value) : Mathematics::Quaternion::Identity();
        const Mathematics::Quaternion qB = isRotation ? ReadNormalizedQuaternion(b.Value) : Mathematics::Quaternion::Identity();

        float32 maxError = -1.0f;
        size_t maxIdx = startIdx;
        for (size_t i = startIdx + 1; i < endIdx; ++i)
        {
            const float32 u = Math::Clamp01((samples[i].Time - a.Time) / span);
            float32 error = 0.0f;
            if (isRotation)
            {
                const Mathematics::Quaternion expected = Mathematics::Quaternion::Slerp(qA, qB, u);
                const Mathematics::Quaternion actual = ReadNormalizedQuaternion(samples[i].Value);
                error = QuaternionAngleRadians(expected, actual);
            }
            else
            {
                float32 sqSum = 0.0f;
                for (uint8 c = 0; c < components; ++c)
                {
                    const float32 expected = Math::Lerp(a.Value[c], b.Value[c], u);
                    const float32 diff = samples[i].Value[c] - expected;
                    sqSum += diff * diff;
                }
                error = std::sqrt(sqSum);
            }
            if (error > maxError)
            {
                maxError = error;
                maxIdx = i;
            }
        }

        if (maxError > tolerance && maxIdx > startIdx && maxIdx < endIdx)
        {
            keep[maxIdx] = 1;
            stack.emplace_back(startIdx, maxIdx);
            stack.emplace_back(maxIdx, endIdx);
        }
    }

    std::vector<TakeRecorderSample> reduced;
    reduced.reserve(samples.size());
    for (size_t i = 0; i < samples.size(); ++i)
    {
        if (keep[i])
            reduced.push_back(samples[i]);
    }
    return reduced;
}

} // namespace

const char* TimelineTrackTypeToString(TimelineTrackType type)
{
    switch (type)
    {
        case TimelineTrackType::Animation: return "animation";
        case TimelineTrackType::Audio: return "audio";
        case TimelineTrackType::Property: return "property";
        case TimelineTrackType::Position3D: return "position3d";
        case TimelineTrackType::Rotation3D: return "rotation3d";
        case TimelineTrackType::Scale3D: return "scale3d";
        case TimelineTrackType::BlendShape: return "blendShape";
        case TimelineTrackType::Method: return "method";
        case TimelineTrackType::Event: return "event";
        case TimelineTrackType::Bezier: return "bezier";
        case TimelineTrackType::SpriteFrames: return "sprite_frames";
        case TimelineTrackType::CameraCut: return "camera_cut";
        case TimelineTrackType::SubSequence: return "sub_sequence";
    }
    return "animation";
}

uint8 TimelineTrackTypeComponentCount(TimelineTrackType type)
{
    switch (type)
    {
        case TimelineTrackType::Position3D:
        case TimelineTrackType::Scale3D:
            return 3;
        case TimelineTrackType::Rotation3D:
            return 4;
        case TimelineTrackType::Property:
        case TimelineTrackType::BlendShape:
        case TimelineTrackType::Bezier:
            return 1;
        default:
            return 0;
    }
}

bool TimelineTrackTypeUsesValueKeys(TimelineTrackType type)
{
    return type == TimelineTrackType::Property ||
           type == TimelineTrackType::Position3D ||
           type == TimelineTrackType::Rotation3D ||
           type == TimelineTrackType::Scale3D ||
           type == TimelineTrackType::BlendShape ||
           type == TimelineTrackType::Bezier;
}

bool TimelineTrackTypeUsesClips(TimelineTrackType type)
{
    return type == TimelineTrackType::Animation || type == TimelineTrackType::Audio;
}

bool TimelineTrackTypeUsesAudioKeys(TimelineTrackType type)
{
    return type == TimelineTrackType::Audio;
}

bool TimelineTrackTypeUsesAnimationKeys(TimelineTrackType type)
{
    return type == TimelineTrackType::Animation;
}

bool TimelineTrackTypeUsesSpriteKeys(TimelineTrackType type)
{
    return type == TimelineTrackType::SpriteFrames;
}

bool TimelineTrackTypeUsesCameraCuts(TimelineTrackType type)
{
    return type == TimelineTrackType::CameraCut;
}

bool TimelineTrackTypeUsesSubSequences(TimelineTrackType type)
{
    return type == TimelineTrackType::SubSequence;
}

const std::string& GetTimelineClipName(const Timeline& timeline, const TimelineClipSample& sample)
{
    const TimelineTrack& track = timeline.Tracks[sample.TrackIndex];
    if (sample.Source == TimelineClipSource::AnimationKey)
        return track.AnimationKeys[sample.SourceIndex].AnimationName;
    return track.Clips[sample.SourceIndex].Name;
}

float32 GetTimelineDuration(const Timeline& timeline)
{
    return ComputeTimelineLocalDuration(timeline);
}

float32 GetTimelineDuration(const Timeline& timeline, const SubSequenceResolver* resolver)
{
    if (!resolver || !resolver->Resolve)
        return ComputeTimelineLocalDuration(timeline);

    SubSequenceTraversalState traversal;
    traversal.Resolver = resolver;
    traversal.MaxDepth = resolver->MaxNestingDepth;
    traversal.Stack.push_back(SubSequenceStackFrame{
        &timeline, resolver->RootSequenceGuid, NormalizePathForCycle(resolver->RootSourcePath)});
    return ComputeTimelineDurationRecursive(timeline, 0, traversal);
}

bool ValidateTimelineHierarchy(const Timeline& rootTimeline,
                               const SubSequenceResolver& resolver,
                               std::vector<TimelineDiagnostic>& outDiagnostics)
{
    outDiagnostics.clear();
    SubSequenceTraversalState traversal;
    traversal.Resolver = &resolver;
    traversal.Diagnostics = &outDiagnostics;
    traversal.MaxDepth = resolver.MaxNestingDepth;
    traversal.Stack.push_back(SubSequenceStackFrame{
        &rootTimeline, resolver.RootSequenceGuid, NormalizePathForCycle(resolver.RootSourcePath)});
    bool valid = true;
    ValidateHierarchyRecursive(rootTimeline, 0, traversal, valid);
    return valid;
}

void EvaluateTimeline(const Timeline& timeline,
                      float32 previousTime,
                      float32 currentTime,
                      TimelineEvaluationResult& outResult,
                      const TimelineEvaluateOptions& options)
{
    outResult.ValueSamples.clear();
    outResult.MethodEvents.clear();
    outResult.AudioEvents.clear();
    outResult.ActiveClips.clear();
    outResult.SpriteSamples.clear();
    outResult.ActiveSubSequences.clear();
    ClearCameraCut(outResult.ActiveCameraCut);
    outResult.Diagnostics.clear();

    const float32 duration = options.DurationOverride > 0.0f
                                 ? options.DurationOverride
                                 : GetTimelineDuration(timeline, options.SubSequences);
    const float32 sampleTime = options.Loop ? Math::Wrap(currentTime, duration) : currentTime;

    bool hasCameraCuts = false;
    bool hasSubSequences = false;

    for (uint32 trackIndex = 0; trackIndex < static_cast<uint32>(timeline.Tracks.size()); ++trackIndex)
    {
        const TimelineTrack& track = timeline.Tracks[trackIndex];
        if (!track.Enabled)
            continue;

        if (TimelineTrackTypeUsesValueKeys(track.Type))
            SampleValueTrack(track, trackIndex, sampleTime, outResult);

        if (TimelineTrackTypeUsesClips(track.Type))
            SampleClipTrack(track, trackIndex, sampleTime, outResult);

        if (TimelineTrackTypeUsesAnimationKeys(track.Type))
            SampleAnimationKeyTrack(track, trackIndex, sampleTime, outResult);

        if (TimelineTrackTypeUsesSpriteKeys(track.Type))
            SampleSpriteKeyTrack(track, trackIndex, sampleTime, outResult);

        if (TimelineTrackTypeUsesCameraCuts(track.Type) && !track.CameraCuts.empty())
            hasCameraCuts = true;

        if (TimelineTrackTypeUsesSubSequences(track.Type) && !track.SubSequences.empty())
            hasSubSequences = true;

        if (track.Type == TimelineTrackType::Method || track.Type == TimelineTrackType::Event)
        {
            for (const auto& key : track.MethodKeys)
            {
                if (!IsTrackEventInRange(key.Time, previousTime, currentTime, duration, options.Loop))
                    continue;
                TimelineMethodEvent event;
                event.TrackIndex = trackIndex;
                event.TrackType = track.Type;
                event.TrackName = track.Name;
                event.Time = key.Time;
                event.MethodName = key.MethodName;
                event.Arguments = key.Arguments;
                event.TypedArguments = key.TypedArguments;
                outResult.MethodEvents.push_back(std::move(event));
            }
        }
        if (TimelineTrackTypeUsesAudioKeys(track.Type))
        {
            for (const auto& key : track.AudioKeys)
            {
                if (!IsTrackEventInRange(key.Time, previousTime, currentTime, duration, options.Loop))
                    continue;
                TimelineAudioEvent event;
                event.TrackIndex = trackIndex;
                event.TrackName = track.Name;
                event.Time = key.Time;
                event.AudioGuid = key.AudioGuid;
                event.SourcePath = key.SourcePath;
                event.Name = key.Name;
                event.StartOffset = key.StartOffset;
                event.EndOffset = key.EndOffset;
                event.VolumeDb = key.VolumeDb;
                event.PitchScale = key.PitchScale;
                event.UseBlend = track.UseBlend;
                outResult.AudioEvents.push_back(std::move(event));
            }
        }
    }

    const bool resolveNested = hasSubSequences && options.SubSequences && options.SubSequences->Resolve;
    if (hasCameraCuts || resolveNested)
    {
        std::vector<CameraCutCandidate> cameraCandidates;
        const AffineTimeTransform identity;
        if (hasCameraCuts)
            CollectCameraCutCandidates(timeline, sampleTime, duration, 0, identity, {}, cameraCandidates);

        if (resolveNested)
        {
            SubSequenceTraversalState traversal;
            traversal.Resolver = options.SubSequences;
            traversal.Diagnostics = &outResult.Diagnostics;
            traversal.MaxDepth = options.SubSequences->MaxNestingDepth;
            traversal.Stack.push_back(SubSequenceStackFrame{
                &timeline,
                options.SubSequences->RootSequenceGuid,
                NormalizePathForCycle(options.SubSequences->RootSourcePath)});

            EvaluateNestedSubSequences(timeline, sampleTime, duration,
                                       previousTime, currentTime, duration, options.Loop,
                                       0, 1.0f, identity, {},
                                       true, true,
                                       traversal, cameraCandidates,
                                       outResult.MethodEvents, outResult.AudioEvents,
                                       nullptr, &outResult.ActiveSubSequences);
        }

        if (!cameraCandidates.empty())
            FinalizeCameraCutSelection(cameraCandidates, outResult.ActiveCameraCut);
    }
}

void EvaluateSequenceFlattened(const Timeline& rootTimeline,
                               float32 previousTime,
                               float32 currentTime,
                               FlattenedSequenceResult& outResult,
                               const TimelineEvaluateOptions& options)
{
    outResult.ValueSamples.clear();
    outResult.MethodEvents.clear();
    outResult.AudioEvents.clear();
    outResult.ActiveClips.clear();
    outResult.SpriteSamples.clear();
    ClearCameraCut(outResult.ActiveCameraCut);
    outResult.Diagnostics.clear();

    const float32 duration = options.DurationOverride > 0.0f
                                 ? options.DurationOverride
                                 : GetTimelineDuration(rootTimeline, options.SubSequences);
    const float32 sampleTime = options.Loop ? Math::Wrap(currentTime, duration) : currentTime;

    for (const auto& track : rootTimeline.Tracks)
    {
        if (!track.Enabled)
            continue;

        if (TimelineTrackTypeUsesValueKeys(track.Type))
        {
            FlattenedValueSample sample;
            if (EvaluateValueTrackAt(track, sampleTime, sample.Value, sample.ComponentCount))
            {
                sample.TrackName = track.Name;
                sample.TargetPath = track.TargetPath;
                sample.PropertyPath = track.PropertyPath;
                sample.TrackType = track.Type;
                sample.Depth = 0;
                sample.ParentTime = sampleTime;
                sample.LocalTime = sampleTime;
                sample.Weight = 1.0f;
                outResult.ValueSamples.push_back(std::move(sample));
            }
        }
        if (TimelineTrackTypeUsesClips(track.Type))
        {
            for (const auto& clip : track.Clips)
            {
                if (clip.Muted)
                    continue;
                const float32 len = std::max(0.0f, clip.OutTime - clip.InTime);
                const float32 cStart = clip.OffsetOnTimeline;
                const float32 cEnd = cStart + len;
                if (len <= 0.0f || sampleTime < cStart || sampleTime > cEnd)
                    continue;
                const float32 elapsed = sampleTime - cStart;
                const float32 remaining = cEnd - sampleTime;
                float32 weight = 1.0f;
                if (clip.FadeInDuration > 0.0f)
                    weight = std::min(weight, elapsed / clip.FadeInDuration);
                if (clip.FadeOutDuration > 0.0f)
                    weight = std::min(weight, remaining / clip.FadeOutDuration);

                FlattenedClipSample flatClip;
                flatClip.TrackName = track.Name;
                flatClip.TargetPath = track.TargetPath;
                flatClip.ClipName = clip.Name;
                flatClip.TrackType = track.Type;
                flatClip.ClipGuid = clip.ClipGuid;
                flatClip.ClipAssetType = clip.ClipAssetType;
                flatClip.Depth = 0;
                flatClip.ParentTime = sampleTime;
                flatClip.LocalTime = clip.InTime + elapsed;
                flatClip.Weight = Math::Clamp01(weight);
                outResult.ActiveClips.push_back(std::move(flatClip));
            }
        }
        if (TimelineTrackTypeUsesAnimationKeys(track.Type) && !track.AnimationKeys.empty())
        {
            const TimelineAnimationKey* active = nullptr;
            for (const auto& key : track.AnimationKeys)
            {
                if (key.Time <= sampleTime)
                    active = &key;
                else
                    break;
            }
            if (active)
            {
                FlattenedClipSample flatClip;
                flatClip.TrackName = track.Name;
                flatClip.TargetPath = track.TargetPath;
                flatClip.ClipName = active->AnimationName;
                flatClip.TrackType = TimelineTrackType::Animation;
                flatClip.ClipGuid = active->AnimationGuid;
                flatClip.ClipAssetType = AssetType::Animation;
                flatClip.Depth = 0;
                flatClip.ParentTime = sampleTime;
                flatClip.LocalTime = std::max(0.0f, (sampleTime - active->Time) * std::max(0.0f, active->SpeedScale));
                flatClip.Weight = 1.0f;
                outResult.ActiveClips.push_back(std::move(flatClip));
            }
        }
        if (TimelineTrackTypeUsesSpriteKeys(track.Type) && !track.SpriteKeys.empty())
        {
            const TimelineSpriteKey* active = nullptr;
            for (const auto& key : track.SpriteKeys)
            {
                if (key.Time <= sampleTime)
                    active = &key;
                else
                    break;
            }
            if (active)
            {
                FlattenedSpriteSample flatSprite;
                flatSprite.TrackName = track.Name;
                flatSprite.TargetPath = track.TargetPath;
                flatSprite.SpriteFramesGuid = active->SpriteFramesGuid;
                flatSprite.AnimationName = active->AnimationName;
                flatSprite.FrameIndex = active->FrameIndex;
                flatSprite.Depth = 0;
                flatSprite.ParentTime = sampleTime;
                flatSprite.LocalTime = std::max(0.0f, sampleTime - active->Time) * active->SpeedScale;
                flatSprite.SpeedScale = active->SpeedScale;
                flatSprite.FlipX = active->FlipX;
                flatSprite.FlipY = active->FlipY;
                outResult.SpriteSamples.push_back(std::move(flatSprite));
            }
        }
    }

    const AffineTimeTransform identity;
    EmitMethodAndAudioEvents(rootTimeline, previousTime, currentTime, duration, options.Loop,
                             identity, false, 0.0f, 0.0f, 0.0f, 0.0f, false,
                             outResult.MethodEvents, outResult.AudioEvents);

    std::vector<CameraCutCandidate> cameraCandidates;
    CollectCameraCutCandidates(rootTimeline, sampleTime, duration, 0, identity, {}, cameraCandidates);

    if (options.SubSequences && options.SubSequences->Resolve)
    {
        SubSequenceTraversalState traversal;
        traversal.Resolver = options.SubSequences;
        traversal.Diagnostics = &outResult.Diagnostics;
        traversal.MaxDepth = options.SubSequences->MaxNestingDepth;
        traversal.Stack.push_back(SubSequenceStackFrame{
            &rootTimeline,
            options.SubSequences->RootSequenceGuid,
            NormalizePathForCycle(options.SubSequences->RootSourcePath)});

        EvaluateNestedSubSequences(rootTimeline, sampleTime, duration,
                                   previousTime, currentTime, duration, options.Loop,
                                   0, 1.0f, identity, {},
                                   true, true,
                                   traversal, cameraCandidates,
                                   outResult.MethodEvents, outResult.AudioEvents,
                                   &outResult, nullptr);
    }

    FinalizeCameraCutSelection(cameraCandidates, outResult.ActiveCameraCut);
}

TakeRecorderSession::TakeRecorderSession(TakeRecorderConfig config)
    : m_Config(std::move(config))
{
}

void TakeRecorderSession::Configure(TakeRecorderConfig config)
{
    m_Config = std::move(config);
}

void TakeRecorderSession::Start()
{
    if (m_State == TakeRecorderState::Recording || m_State == TakeRecorderState::Paused)
        return;
    m_Tracks.clear();
    m_ElapsedTime = 0.0f;
    m_State = TakeRecorderState::Recording;
}

void TakeRecorderSession::Pause()
{
    if (m_State == TakeRecorderState::Recording)
        m_State = TakeRecorderState::Paused;
}

void TakeRecorderSession::Resume()
{
    if (m_State == TakeRecorderState::Paused)
        m_State = TakeRecorderState::Recording;
}

void TakeRecorderSession::Cancel()
{
    m_Tracks.clear();
    m_ElapsedTime = 0.0f;
    m_State = TakeRecorderState::Canceled;
}

void TakeRecorderSession::Reset()
{
    m_Tracks.clear();
    m_ElapsedTime = 0.0f;
    m_State = TakeRecorderState::Idle;
}

float32 TakeRecorderSession::Advance(float32 deltaSeconds)
{
    if (m_State == TakeRecorderState::Recording && deltaSeconds > 0.0f)
        m_ElapsedTime += deltaSeconds;
    return m_ElapsedTime;
}

uint32 TakeRecorderSession::FindOrCreateTrack(const std::string& name,
                                              TakeRecorderChannelType channel,
                                              const std::string& targetPath,
                                              const std::string& propertyPath)
{
    for (uint32 i = 0; i < static_cast<uint32>(m_Tracks.size()); ++i)
    {
        const TakeRecorderTrack& track = m_Tracks[i];
        if (track.Channel == channel &&
            track.TargetPath == targetPath &&
            track.PropertyPath == propertyPath &&
            track.Name == name)
        {
            return i;
        }
    }
    TakeRecorderTrack track;
    track.Name = name;
    track.Channel = channel;
    track.TargetPath = targetPath;
    track.PropertyPath = propertyPath;
    m_Tracks.push_back(std::move(track));
    return static_cast<uint32>(m_Tracks.size() - 1);
}

uint32 TakeRecorderSession::AddTrack(std::string name,
                                     TakeRecorderChannelType channel,
                                     std::string targetPath,
                                     std::string propertyPath)
{
    return FindOrCreateTrack(name, channel, targetPath, propertyPath);
}

float32 TakeRecorderSession::ResolveSampleTime(float32 timeOverride) const
{
    return (timeOverride >= 0.0f) ? timeOverride : m_ElapsedTime;
}

void TakeRecorderSession::RecordTransform(uint32 posTrack,
                                          uint32 rotTrack,
                                          uint32 scaleTrack,
                                          const Mathematics::Vector3& position,
                                          const Mathematics::Quaternion& rotation,
                                          const Mathematics::Vector3& scale,
                                          float32 timeOverride)
{
    if (m_State != TakeRecorderState::Recording)
        return;
    const float32 t = ResolveSampleTime(timeOverride);
    if (posTrack < m_Tracks.size())
    {
        TakeRecorderSample sample;
        sample.Time = t;
        sample.Value = Mathematics::Vector4(position.x, position.y, position.z, 0.0f);
        sample.ComponentCount = 3;
        m_Tracks[posTrack].Samples.push_back(std::move(sample));
    }
    if (rotTrack < m_Tracks.size())
    {
        TakeRecorderSample sample;
        sample.Time = t;
        sample.Value = PackQuaternion(rotation);
        sample.ComponentCount = 4;
        m_Tracks[rotTrack].Samples.push_back(std::move(sample));
    }
    if (scaleTrack < m_Tracks.size())
    {
        TakeRecorderSample sample;
        sample.Time = t;
        sample.Value = Mathematics::Vector4(scale.x, scale.y, scale.z, 0.0f);
        sample.ComponentCount = 3;
        m_Tracks[scaleTrack].Samples.push_back(std::move(sample));
    }
}

void TakeRecorderSession::RecordTransform(const std::string& targetPath,
                                          const Mathematics::Vector3& position,
                                          const Mathematics::Quaternion& rotation,
                                          const Mathematics::Vector3& scale,
                                          float32 timeOverride)
{
    if (m_State != TakeRecorderState::Recording)
        return;
    const std::string prefix = targetPath.empty() ? std::string{} : (targetPath + ".");
    const uint32 posTrack = FindOrCreateTrack(prefix + "position", TakeRecorderChannelType::Position3D,
                                              targetPath, "Transform.position");
    const uint32 rotTrack = FindOrCreateTrack(prefix + "rotation", TakeRecorderChannelType::Rotation3D,
                                              targetPath, kTransformRotationPropertyPath);
    const uint32 scaleTrack = FindOrCreateTrack(prefix + "scale", TakeRecorderChannelType::Scale3D,
                                                targetPath, "Transform.scale");
    RecordTransform(posTrack, rotTrack, scaleTrack, position, rotation, scale, timeOverride);
}

void TakeRecorderSession::RecordFloat(uint32 trackIndex, float32 value, float32 timeOverride)
{
    if (m_State != TakeRecorderState::Recording || trackIndex >= m_Tracks.size())
        return;
    TakeRecorderSample sample;
    sample.Time = ResolveSampleTime(timeOverride);
    sample.Value = Mathematics::Vector4(value, 0.0f, 0.0f, 0.0f);
    sample.ComponentCount = 1;
    m_Tracks[trackIndex].Samples.push_back(std::move(sample));
}

void TakeRecorderSession::RecordFloat(const std::string& targetPath,
                                      const std::string& propertyPath,
                                      float32 value,
                                      float32 timeOverride)
{
    if (m_State != TakeRecorderState::Recording)
        return;
    const std::string name = targetPath.empty() ? propertyPath : (targetPath + "." + propertyPath);
    const uint32 trackIndex = FindOrCreateTrack(name, TakeRecorderChannelType::FloatProperty,
                                                targetPath, propertyPath);
    RecordFloat(trackIndex, value, timeOverride);
}

void TakeRecorderSession::RecordValue(uint32 trackIndex,
                                      const Mathematics::Vector4& value,
                                      uint8 componentCount,
                                      float32 timeOverride)
{
    if (m_State != TakeRecorderState::Recording || trackIndex >= m_Tracks.size())
        return;
    TakeRecorderSample sample;
    sample.Time = ResolveSampleTime(timeOverride);
    sample.Value = value;
    sample.ComponentCount = std::clamp<uint8>(componentCount, 1, 4);
    m_Tracks[trackIndex].Samples.push_back(std::move(sample));
}

void TakeRecorderSession::RecordCameraCut(uint32 trackIndex,
                                          std::string cameraBindingId,
                                          const GUID& cameraEntityGuid,
                                          std::string clipName,
                                          float32 blendInDuration,
                                          float32 blendOutDuration,
                                          Math::TweenEasing blendInEasing,
                                          Math::TweenEasing blendOutEasing,
                                          int32 priority,
                                          bool lockToCut,
                                          float32 timeOverride)
{
    if (m_State != TakeRecorderState::Recording || trackIndex >= m_Tracks.size())
        return;
    TakeRecorderSample sample;
    sample.Time = ResolveSampleTime(timeOverride);
    sample.CameraBindingId = std::move(cameraBindingId);
    sample.CameraEntityGuid = cameraEntityGuid;
    sample.ClipName = std::move(clipName);
    sample.BlendInDuration = std::max(0.0f, blendInDuration);
    sample.BlendOutDuration = std::max(0.0f, blendOutDuration);
    sample.BlendInEasing = blendInEasing;
    sample.BlendOutEasing = blendOutEasing;
    sample.Priority = priority;
    sample.LockToCut = lockToCut;
    m_Tracks[trackIndex].Samples.push_back(std::move(sample));
}

bool TakeRecorderSession::Finalize(Timeline& outTimeline)
{
    if (m_State != TakeRecorderState::Recording && m_State != TakeRecorderState::Paused)
        return false;

    Timeline baked;
    baked.SchemaVersion = 1;
    baked.Tracks.reserve(m_Tracks.size());

    for (const TakeRecorderTrack& recTrack : m_Tracks)
    {
        if (recTrack.Samples.empty())
            continue;

        std::vector<TakeRecorderSample> sorted = recTrack.Samples;
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const TakeRecorderSample& a, const TakeRecorderSample& b) { return a.Time < b.Time; });

        TimelineTrack track;
        track.Type = ChannelToTimelineTrackType(recTrack.Channel);
        track.Name = recTrack.Name;
        track.TargetPath = recTrack.TargetPath;
        track.PropertyPath = recTrack.PropertyPath;
        track.UpdateMode = TimelineTrackUpdateMode::Capture;

        if (recTrack.Channel == TakeRecorderChannelType::CameraCut)
        {
            const float32 takeEnd = std::max(m_ElapsedTime, sorted.back().Time);
            for (const TakeRecorderSample& sample : sorted)
            {
                if (!track.CameraCuts.empty())
                {
                    CameraCutClip& prev = track.CameraCuts.back();
                    if (prev.CameraBindingId == sample.CameraBindingId &&
                        prev.CameraEntityGuid == sample.CameraEntityGuid)
                    {
                        prev.EndTime = std::max(prev.EndTime, sample.Time);
                        continue;
                    }
                    prev.EndTime = std::max(prev.StartTime, sample.Time);
                }

                CameraCutClip cut;
                cut.Name = sample.ClipName.empty() ? sample.CameraBindingId : sample.ClipName;
                cut.CameraBindingId = sample.CameraBindingId;
                cut.CameraEntityGuid = sample.CameraEntityGuid;
                cut.StartTime = std::max(0.0f, sample.Time);
                cut.EndTime = std::max(cut.StartTime, takeEnd);
                cut.BlendInDuration = sample.BlendInDuration;
                cut.BlendOutDuration = sample.BlendOutDuration;
                cut.BlendInEasing = sample.BlendInEasing;
                cut.BlendOutEasing = sample.BlendOutEasing;
                cut.Priority = sample.Priority;
                cut.LockToCut = sample.LockToCut;
                track.CameraCuts.push_back(std::move(cut));
            }
            if (!track.CameraCuts.empty())
                track.CameraCuts.back().EndTime = std::max(track.CameraCuts.back().StartTime, takeEnd);
        }
        else
        {
            std::vector<TakeRecorderSample> processed =
                (m_Config.FixedSampleInterval > 0.0f)
                    ? ResampleFixedInterval(sorted, recTrack.Channel, m_Config.FixedSampleInterval)
                    : std::move(sorted);

            if (m_Config.EnableKeyReduction)
                processed = SimplifyRdp(processed, recTrack.Channel, ChannelTolerance(m_Config, recTrack.Channel));

            const uint8 components = ChannelComponentCount(recTrack.Channel);
            track.ValueKeys.reserve(processed.size());
            for (const TakeRecorderSample& sample : processed)
            {
                TimelineValueKey key;
                key.Time = std::max(0.0f, sample.Time);
                key.ComponentCount = (recTrack.Channel == TakeRecorderChannelType::FloatProperty)
                                         ? std::clamp<uint8>(sample.ComponentCount, 1, 4)
                                         : components;
                key.Value = sample.Value;
                track.ValueKeys.push_back(std::move(key));
            }
        }

        baked.Tracks.push_back(std::move(track));
    }

    outTimeline = std::move(baked);
    m_State = TakeRecorderState::Finalized;
    return true;
}

bool TakeRecorderSession::FinalizeToAsset(TimelineAsset& outAsset)
{
    Timeline baked;
    if (!Finalize(baked))
        return false;
    const std::string text = SaveTimelineToJson(baked).dump();
    return outAsset.LoadFromData(std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size()));
}

} // namespace Animation
} // namespace GameEngine
