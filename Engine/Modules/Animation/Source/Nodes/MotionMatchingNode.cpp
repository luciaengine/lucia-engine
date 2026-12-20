#include "Animation/Nodes/MotionMatchingNode.h"

#include "Animation/AnimationPose.h"
#include "Animation/Compression/AnimationClipData.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Skeleton/ClipChannelBones.h"
#include "kd_tree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::Animation
{
namespace
{
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kSampleRate = 30.0f;
constexpr float kSearchInterval = 0.1f;
constexpr float kHorizon = 0.2f;
constexpr uint32 kMissing = UINT32_MAX;
constexpr size_t kTrajectorySize = 12;
constexpr size_t kDimensions = kTrajectorySize + 12;
using Features = std::array<float, kDimensions>;

struct Frame
{
    size_t ClipIndex;
    float Time;
};

struct Sample
{
    Vector3 Root;
    Vector3 PlantedTravel;
    Quaternion Facing;
    std::array<Vector3, 2> Feet{};
};

struct Motion
{
    std::shared_ptr<AnimationClip> Clip;
    std::shared_ptr<const AnimationClipData> Data;
    ClipChannelBones Binding;
    size_t First = 0;
    size_t Count = 0;
    float Duration = 0;
    uint32 Pelvis = kMissing;
    bool Jump = false;
    bool Loop = false;
    Sample Start;
    Sample End;
};

float Parameter(const EvaluationContext& ctx, StringId id, float fallback = 0)
{
    if (ctx.Parameters)
    {
        const auto it = ctx.Parameters->find(id);
        if (it != ctx.Parameters->end())
        {
            const float value = ParamAsFloat(it->second.Value);
            if (std::isfinite(value))
                return value;
        }
    }
    return fallback;
}

void ReadPose(const Motion& motion, float time, const AnimationPose& rest, AnimationPose& pose)
{
    pose.CopyFrom(rest);
    const auto tracks = motion.Data->Tracks();
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const uint32 bone = motion.Binding.Bones[i];
        Mathematics::Vector4 v;
        if (bone >= pose.BoneCount || !motion.Data->Sample(tracks[i], time, v))
            continue;
        if (tracks[i].Path == AnimPath::Translation)
            pose.Positions[bone] = Vector3(v.x, v.y, v.z);
        else if (tracks[i].Path == AnimPath::Rotation)
            pose.Rotations[bone] = Quaternion(v.w, v.x, v.y, v.z);
        else if (tracks[i].Path == AnimPath::Scale)
            pose.Scales[bone] = Vector3(v.x, v.y, v.z);
    }

    // Some GLBs put all travel on the pelvis below an unanimated scene root.
    // Split horizontal travel onto bone zero while preserving the joint's world pose.
    if (motion.Pelvis != kMissing)
    {
        const auto hip = motion.Pelvis;
        const Vector3 delta = pose.Positions[hip] - rest.Positions[hip];
        const Vector3 planar(delta.x, 0, delta.z);
        pose.Positions[hip] = pose.Positions[hip] - planar;
        pose.Positions[0] = pose.Positions[0] + pose.Rotations[0].Rotate(planar);
    }
}

// Walk only the two leg chains. Imported node order need not be topological.
Vector3 FootPosition(const SkeletonData& skeleton, const AnimationPose& pose, uint32 bone)
{
    Vector3 point;
    for (uint32 i = 0; i < pose.BoneCount && bone > 0 && bone < pose.BoneCount; ++i)
    {
        const auto& scale = pose.Scales[bone];
        point = pose.Positions[bone] + pose.Rotations[bone].Rotate(
            Vector3(point.x * scale.x, point.y * scale.y, point.z * scale.z));
        if (bone >= skeleton.Parent.size())
            break;
        bone = static_cast<uint32>(skeleton.Parent[bone]);
    }
    return point;
}

void ComposeLaps(const Sample& start, const Sample& end, double laps, Quaternion& alignment, Vector3& origin)
{
    // Compose complete laps by squaring so a large step never needs one iteration per lap.
    Quaternion rotation = end.Facing * start.Facing.Conjugated();
    Vector3 translation = end.Root - rotation.Rotate(start.Root);
    for (; laps >= 1; laps = std::floor(laps / 2))
    {
        if (std::fmod(laps, 2) != 0)
        {
            origin = origin + alignment.Rotate(translation);
            alignment = (alignment * rotation).Normalized();
        }
        translation = translation + rotation.Rotate(translation);
        rotation = (rotation * rotation).Normalized();
    }
}

void WriteTrajectory(Features& features, size_t step, Vector3 displacement, Quaternion turn)
{
    const Vector3 forward = turn.Rotate(Vector3(0, 0, 1));
    const size_t offset = step * 4;
    features[offset] = displacement.x;
    features[offset + 1] = displacement.z;
    features[offset + 2] = forward.x;
    features[offset + 3] = forward.z;
}

void Predict(Features& features, const EvaluationContext& ctx)
{
    const Vector3 velocity(Parameter(ctx, HashStringId("VelocityX")), 0, Parameter(ctx, HashStringId("VelocityZ"),
                           Parameter(ctx, HashStringId("Speed"))));
    const float rate = Parameter(ctx, HashStringId("TurnRate"));
    Vector3 displacement;
    for (size_t step = 0; step < 3; ++step)
    {
        const float angle = rate * kHorizon;
        const Vector3 up(0, 1, 0);
        displacement = displacement + Quaternion::FromAxisAngle(up, angle * (step + 0.5f)).Rotate(velocity) * kHorizon;
        WriteTrajectory(features, step, displacement, Quaternion::FromAxisAngle(up, angle * (step + 1)));
    }
}

float Cost(const float* candidate, const Features& query, const std::vector<float>& weights)
{
    float cost = 0;
    for (size_t i = 0; i < query.size(); ++i)
    {
        const float diff = query[i] - candidate[i];
        cost += diff * diff * weights[i];
    }
    return cost;
}

struct Database
{
    AnimationPose Rest;
    uint32 Pelvis = kMissing;
    std::array<uint32, 2> Feet{kMissing, kMissing};
    std::vector<Frame> Frames;
    std::vector<float> Points;
    std::vector<float> Weights;
    std::unique_ptr<MotionSearch::KDTree> Tree;

    void Build(const SkeletonData& skeleton, std::vector<Motion>& motions);
    void Index(const SkeletonData& skeleton, Motion& motion, size_t index);
};

void Database::Build(const SkeletonData& skeleton, std::vector<Motion>& motions)
{
    *this = Database{};
    Rest.Resize(skeleton.BoneCount);
    HumanoidNameMatcher matcher;
    for (uint32 i = 0; i < skeleton.BoneCount; ++i)
    {
        const size_t t = i * 3;
        const size_t r = i * 4;
        const auto& p = skeleton.RestTranslation;
        const auto& q = skeleton.RestRotation;
        const auto& s = skeleton.RestScale;
        if (t + 2 < p.size())
            Rest.Positions[i] = Vector3(p[t], p[t + 1], p[t + 2]);
        if (r + 3 < q.size())
            Rest.Rotations[i] = Quaternion(q[r + 3], q[r], q[r + 1], q[r + 2]);
        if (t + 2 < s.size())
            Rest.Scales[i] = Vector3(s[t], s[t + 1], s[t + 2]);
        if (i < skeleton.BoneNames.size())
        {
            const auto bone = matcher.Match(skeleton.BoneNames[i]);
            if (bone == HumanBone::Hips && i > 0 && i < skeleton.Parent.size() && skeleton.Parent[i] == 0)
                Pelvis = i;
            if (bone == HumanBone::LeftFoot || bone == HumanBone::RightFoot)
                Feet[bone == HumanBone::LeftFoot ? 0 : 1] = i;
        }
    }
    for (size_t i = 0; i < motions.size(); ++i)
        Index(skeleton, motions[i], i);
    Weights.assign(kDimensions, 1.0f);
    if (!Frames.empty())
        Tree = std::make_unique<MotionSearch::KDTree>(Points.data(), static_cast<int>(kDimensions),
                                                       static_cast<int>(Frames.size()));
}

void Database::Index(const SkeletonData& skeleton, Motion& motion, size_t index)
{
    motion.Data = motion.Clip->GetRuntimeData();
    motion.Duration = motion.Clip->GetDuration();
    motion.Count = 0;
    motion.Jump = false;
    // Keep the search tree's signed component offsets representable, even for malformed durations.
    constexpr size_t kMaxFrames = 1'000'000;
    if (!motion.Data || !std::isfinite(motion.Duration) || motion.Duration < 0 ||
        motion.Duration * kSampleRate > kMaxFrames - Frames.size())
        return;

    motion.Binding = BindClipChannels(skeleton, motion.Data.get());
    const auto& bones = motion.Binding.Bones;
    if (std::none_of(bones.begin(), bones.end(), [](uint32 b) { return b != kMissing; }))
        return;

    motion.Pelvis = Pelvis;
    for (size_t i = 0; i < bones.size(); ++i)
    {
        if (bones[i] == 0 && motion.Data->Tracks()[i].Path == AnimPath::Translation)
            motion.Pelvis = kMissing;
    }
    const size_t count = std::max<size_t>(1, static_cast<size_t>(std::ceil(motion.Duration * kSampleRate)));
    const float dt = std::max(0.0001f, motion.Duration / count);
    AnimationPose pose;
    std::vector<Sample> samples(count + 1);
    float peak = 0;
    float initialHeight = 0;
    float rise = 0;

    for (size_t i = 0; i <= count; ++i)
    {
        ReadPose(motion, std::min(i * dt, motion.Duration), Rest, pose);
        auto& sample = samples[i];
        sample.Root = pose.Positions[0];
        sample.Facing = pose.Rotations[0];
        const float height = sample.Root.y + (Pelvis == kMissing ? 0 : pose.Positions[Pelvis].y);
        if (!i)
            initialHeight = height;
        rise = height - initialHeight;
        peak = std::max(peak, rise);
        for (size_t foot = 0; foot < Feet.size(); ++foot)
            sample.Feet[foot] = FootPosition(skeleton, pose, Feet[foot]);
        if (i && Feet[0] != kMissing && Feet[1] != kMissing)
        {
            const size_t planted = sample.Feet[0].y < sample.Feet[1].y ? 0 : 1;
            sample.PlantedTravel = samples[i - 1].PlantedTravel + (samples[i - 1].Feet[planted] - sample.Feet[planted]);
        }
    }

    motion.Start = samples.front();
    motion.End = samples.back();
    const auto& start = motion.Start;
    const auto& end = motion.End;
    motion.Jump = peak > 0.25f && rise < peak * 0.5f;
    const float seam = (start.Feet[0] - end.Feet[0]).LengthSquared() +
                       (start.Feet[1] - end.Feet[1]).LengthSquared();
    motion.Loop = !motion.Jump && motion.Clip->GetSettings().Loop.value_or(seam < 0.04f);
    if (motion.Jump)
        return;

    // Estimate intent for in-place cycles from planted feet without synthesizing root keys.
    const Vector3 travelDelta = end.Root - start.Root;
    const bool inPlace = std::hypot(travelDelta.x, travelDelta.z) < 0.08f;
    if (inPlace && motion.Pelvis != kMissing)
    {
        motion.Pelvis = kMissing;
        motion.Start.Root = motion.End.Root = Rest.Positions[0];
    }
    motion.First = Frames.size();
    for (size_t i = 0; i < count; ++i)
    {
        if (i && !motion.Loop && (count - i) * dt < kHorizon)
            break;
        Features point{};
        const auto& sample = samples[i];
        const Quaternion inverse = sample.Facing.Conjugated();
        for (size_t step = 0; step < 3; ++step)
        {
            const float horizon = (step + 1) * kHorizon;
            const size_t ahead = i + static_cast<size_t>(std::round(horizon / dt));
            const size_t laps = motion.Loop ? ahead / count : 0;
            const auto& future = samples[motion.Loop ? ahead % count : std::min(count, ahead)];
            Vector3 origin;
            Quaternion alignment;
            if (laps)
                ComposeLaps(start, end, laps, alignment, origin);
            Vector3 travel = inverse.Rotate(origin + alignment.Rotate(future.Root) - sample.Root);
            const Quaternion turn = inverse * alignment * future.Facing;
            if (inPlace)
                travel = end.PlantedTravel * static_cast<float>(laps) + future.PlantedTravel - sample.PlantedTravel;
            WriteTrajectory(point, step, travel, turn);
        }
        for (size_t foot = 0; foot < 2; ++foot)
        {
            const auto& position = sample.Feet[foot];
            const Vector3 velocity = (samples[i + 1].Feet[foot] - position) * (1 / dt);
            for (size_t axis = 0; axis < 3; ++axis)
            {
                point[kTrajectorySize + foot * 6 + axis] = position[axis];
                point[kTrajectorySize + foot * 6 + 3 + axis] = velocity[axis] * kSearchInterval;
            }
        }
        if (!std::all_of(point.begin(), point.end(), [](float v) { return std::isfinite(v); }))
        {
            Frames.resize(motion.First);
            Points.resize(motion.First * kDimensions);
            return;
        }
        Frames.push_back({index, i * dt});
        Points.insert(Points.end(), point.begin(), point.end());
    }
    motion.Count = Frames.size() - motion.First;
}
} // namespace

struct MotionMatchingNode::State
{
    std::vector<Motion> Motions;
    Database Index;
    const SkeletonData* Skeleton = nullptr;
    Motion* Active = nullptr;
    float Time = 0;
    float UntilSearch = 0;
    bool JumpHeld = false;
    AnimationPose Last;
    AnimationPose Previous;
    AnimationPose Next;
    AnimationPose Offset;
    std::vector<Vector3> Velocity;
    float LastStep = 0;
    float Age = 0;
    Vector3 Origin;
    Quaternion Alignment;

    void Select(const EvaluationContext& ctx);
    void Seek(Motion& motion, float time);
    void Advance(const EvaluationContext& ctx, float dt, AnimationPose& pose);
};

void MotionMatchingNode::State::Seek(Motion& motion, float time)
{
    AnimationPose& incoming = Offset;
    ReadPose(motion, time, Index.Rest, incoming);
    const bool switching = Last.BoneCount != 0;
    const auto& anchor = switching ? Last : Index.Rest;
    Alignment = anchor.Rotations[0] * incoming.Rotations[0].Conjugated();
    Origin = anchor.Positions[0] - Alignment.Rotate(incoming.Positions[0]);
    if (switching)
    {
        // Decay outgoing offsets and the velocity difference against the moving incoming pose.
        constexpr float kStep = 1 / kSampleRate;
        AnimationPose& next = Next;
        ReadPose(motion, std::min(time + kStep, motion.Duration), Index.Rest, next);
        Velocity.resize(Last.BoneCount);
        for (uint32 i = 1; i < Last.BoneCount; ++i)
        {
            const Vector3 outgoing = LastStep > 0 && Previous.BoneCount == Last.BoneCount
                ? (Last.Positions[i] - Previous.Positions[i]) * (1 / LastStep) : Vector3{};
            Velocity[i] = outgoing - (next.Positions[i] - incoming.Positions[i]) * kSampleRate;
            Offset.Positions[i] = Last.Positions[i] - incoming.Positions[i];
            Offset.Rotations[i] = Last.Rotations[i] * incoming.Rotations[i].Conjugated();
            Offset.Scales[i] = Last.Scales[i] - incoming.Scales[i];
        }
    }
    else
        Offset.Resize(0);
    Age = 0;
    Time = time;
    Active = &motion;
    UntilSearch = kSearchInterval;
}

void MotionMatchingNode::State::Select(const EvaluationContext& ctx)
{
    const bool jump = Parameter(ctx, HashStringId("Jump")) > 0;
    const bool takeoff = jump && !JumpHeld;
    JumpHeld = jump;
    if (Active && Active->Jump && Time + 0.00001f < Active->Duration)
        return;

    Features query{};
    Predict(query, ctx);
    if (takeoff)
    {
        Motion* best = nullptr;
        float distance = std::numeric_limits<float>::max();
        for (auto& motion : Motions)
        {
            if (!motion.Jump)
                continue;
            const Vector3 delta = motion.Start.Facing.Conjugated().Rotate(motion.End.Root - motion.Start.Root);
            const Vector3 desired(query[8], 0, query[9]);
            const float cost = (delta - desired * (motion.Duration / (3 * kHorizon))).LengthSquared();
            if (cost < distance)
            {
                best = &motion;
                distance = cost;
            }
        }
        if (best)
        {
            Seek(*best, 0);
            return;
        }
    }
    if (!Index.Tree || (Active && UntilSearch > 0 && Time < Active->Duration))
        return;

    UntilSearch = kSearchInterval;
    const float* current = nullptr;
    if (Active && Active->Count)
    {
        const size_t frame = std::min(Active->Count - 1, static_cast<size_t>(Time * kSampleRate));
        current = Index.Points.data() + (Active->First + frame) * kDimensions;
        std::copy(current + kTrajectorySize, current + kDimensions, query.begin() + kTrajectorySize);
    }
    std::fill(Index.Weights.begin() + kTrajectorySize, Index.Weights.end(), current ? 1.0f : 0.0f);
    const int choice = Index.Tree->search_nn(Index.Points.data(), query.data(), Index.Weights);
    if (choice < 0)
        return;
    const Frame& frame = Index.Frames[choice];
    auto& motion = Motions[frame.ClipIndex];
    if (current && Time < Active->Duration)
    {
        constexpr float kSwitchPenalty = 0.025f;
        const float candidate = Cost(Index.Points.data() + choice * kDimensions, query, Index.Weights);
        if (candidate + kSwitchPenalty >= Cost(current, query, Index.Weights))
            return;
    }
    if (Active == &motion && (motion.Duration == 0 || (Time < motion.Duration && std::abs(Time - frame.Time) < kSearchInterval)))
        return;
    Seek(motion, frame.Time);
}

void MotionMatchingNode::State::Advance(const EvaluationContext& ctx, float dt, AnimationPose& pose)
{
    const auto& motion = *Active;
    const float duration = motion.Duration;
    const double next = static_cast<double>(Time) + dt;
    PlaybackStep step{Time, static_cast<float>(std::min<double>(next, duration)), 0, duration, PlaybackStepKind::Forward};
    if (motion.Loop && duration > 0 && next >= duration)
    {
        step.Kind = dt >= duration ? PlaybackStepKind::WholeLap : PlaybackStepKind::Wrapped;
        step.To = static_cast<float>(std::fmod(next, duration));
        const auto& start = motion.Start;
        const auto& end = motion.End;
        ComposeLaps(start, end, std::floor(next / duration), Alignment, Origin);
    }
    if (ctx.Events && ctx.Weight > 0)
        CollectCrossedEvents(motion.Clip->GetEventTrack(), step, *ctx.Events);
    Time = step.To;
    UntilSearch = std::max(0.0f, UntilSearch - dt);
    ReadPose(motion, Time, Index.Rest, pose);
    pose.Positions[0] = Origin + Alignment.Rotate(pose.Positions[0]);
    pose.Rotations[0] = Alignment * pose.Rotations[0];
    Age += dt;
    if (Age < 0.5f && Offset.BoneCount)
    {
        constexpr float kDecay = 25.0f;
        const float decay = std::exp(-kDecay * Age);
        const float weight = (1 + kDecay * Age) * decay;
        for (uint32 i = 1; i < pose.BoneCount; ++i)
        {
            pose.Positions[i] = pose.Positions[i] + Offset.Positions[i] * weight + Velocity[i] * (Age * decay);
            pose.Scales[i] = pose.Scales[i] + Offset.Scales[i] * weight;
            pose.Rotations[i] = Quaternion::Slerp(Quaternion::Identity(), Offset.Rotations[i], weight) * pose.Rotations[i];
        }
    }
    std::swap(Previous, Last);
    Last.CopyFrom(pose);
    LastStep = dt;
}

MotionMatchingNode::MotionMatchingNode(const GUID& model) : m_Model(model), m_State(std::make_unique<State>()) {}
MotionMatchingNode::~MotionMatchingNode() = default;

void MotionMatchingNode::AddClip(std::shared_ptr<AnimationClip> clip)
{
    if (!clip)
        return;
    m_State->Motions.emplace_back().Clip = std::move(clip);
    m_State->Skeleton = nullptr;
    m_State->Active = nullptr;
}

void MotionMatchingNode::Evaluate(EvaluationContext& ctx, AnimationPose& outPose)
{
    State& state = *m_State;
    if (!ctx.TargetSkeleton || !ctx.TargetSkeleton->BoneCount)
    {
        outPose.Resize(0);
        return;
    }
    if (state.Skeleton != ctx.TargetSkeleton || state.Index.Rest.BoneCount != ctx.TargetSkeleton->BoneCount ||
        std::any_of(state.Motions.begin(), state.Motions.end(), [](const Motion& motion) {
            return motion.Data != motion.Clip->GetRuntimeData() || motion.Duration != motion.Clip->GetDuration();
        }))
    {
        state.Active = nullptr;
        state.Last.Resize(0);
        state.Previous.Resize(0);
        state.JumpHeld = false;
        state.Skeleton = ctx.TargetSkeleton;
        state.Index.Build(*ctx.TargetSkeleton, state.Motions);
    }
    const float dt = std::isfinite(ctx.DeltaTime) ? std::max(0.0f, ctx.DeltaTime) : 0;
    if (!state.Active || dt > 0)
        state.Select(ctx);
    if (!state.Active)
        outPose.CopyFrom(state.Index.Rest);
    else if (dt == 0 && state.Last.BoneCount)
        outPose.CopyFrom(state.Last);
    else
        state.Advance(ctx, dt, outPose);
}
} // namespace GameEngine::Animation
