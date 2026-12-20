#include "Animation/Nodes/MotionMatchingNode.h"

#include "Animation/AnimationPose.h"
#include "Animation/Compression/AnimationClipData.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Skeleton/ClipChannelBones.h"
#include "Animation/Nodes/TwoBoneIKNode.h"
#include "Mathematics/Interpolation.h"
#include "kd_tree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <mutex>
#include <span>
#include <vector>

namespace GameEngine::Animation
{
namespace
{
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr size_t kFootCount = 2;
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
    std::array<Vector3, kFootCount> Feet{};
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
    std::array<float, kFootCount> Floor{};
    bool Jump = false;
    bool Loop = false;
    bool InPlaceStride = false;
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

float Cost(std::span<const float> candidate, const Features& query, const std::vector<float>& weights)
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
    std::array<uint32, kFootCount> Feet{kMissing, kMissing};
    std::vector<Frame> Frames;
    std::vector<float> Points;
    std::vector<Motion> Motions;
    std::vector<int32> Parents;
    std::vector<std::string> Names;
    std::vector<float> RestTranslation;
    std::vector<float> RestRotation;
    std::vector<float> RestScale;
    std::unique_ptr<MotionSearch::KDTree> Tree;

    std::span<const float> Point(size_t frame) const
    {
        return std::span<const float>(Points).subspan(frame * kDimensions, kDimensions);
    }

    bool Matches(const SkeletonData& skeleton, const std::vector<std::shared_ptr<AnimationClip>>& clips) const;
    void Build(const SkeletonData& skeleton, const std::vector<std::shared_ptr<AnimationClip>>& clips);
    void Index(const SkeletonData& skeleton, Motion& motion, size_t index);
};

bool Database::Matches(const SkeletonData& skeleton, const std::vector<std::shared_ptr<AnimationClip>>& clips) const
{
    if (Rest.BoneCount != skeleton.BoneCount || clips.size() != Motions.size())
        return false;
    for (size_t i = 0; i < clips.size(); ++i)
    {
        if (clips[i] != Motions[i].Clip || clips[i]->GetRuntimeData() != Motions[i].Data ||
            clips[i]->GetDuration() != Motions[i].Duration)
            return false;
    }
    return Parents == skeleton.Parent && Names == skeleton.BoneNames && RestTranslation == skeleton.RestTranslation &&
           RestRotation == skeleton.RestRotation && RestScale == skeleton.RestScale;
}

// Only graph players retain a database. Build outside the cache lock, then publish
// once even if two graphs first use the same clip set on different threads.
std::shared_ptr<const Database> AcquireDatabase(const SkeletonData& skeleton,
                                                const std::vector<std::shared_ptr<AnimationClip>>& clips)
{
    static std::mutex s_Mutex;
    static std::vector<std::weak_ptr<const Database>> s_Entries;
    std::shared_ptr<Database> built;
    for (;;)
    {
        {
            std::lock_guard lock(s_Mutex);
            std::erase_if(s_Entries, [](const auto& entry) { return entry.expired(); });
            for (const auto& entry : s_Entries)
            {
                if (auto match = entry.lock(); match && match->Matches(skeleton, clips))
                    return match;
            }
            if (built)
            {
                s_Entries.emplace_back(built);
                return built;
            }
        }
        built = std::make_shared<Database>();
        built->Build(skeleton, clips);
    }
}

void Database::Build(const SkeletonData& skeleton, const std::vector<std::shared_ptr<AnimationClip>>& clips)
{
    Parents = skeleton.Parent;
    Names = skeleton.BoneNames;
    RestTranslation = skeleton.RestTranslation;
    RestRotation = skeleton.RestRotation;
    RestScale = skeleton.RestScale;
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
    Motions.resize(clips.size());
    for (size_t i = 0; i < clips.size(); ++i)
    {
        Motions[i].Clip = clips[i];
        Index(skeleton, Motions[i], i);
    }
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
    motion.Floor.fill(std::numeric_limits<float>::max());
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
        {
            sample.Feet[foot] = FootPosition(skeleton, pose, Feet[foot]);
            motion.Floor[foot] = std::min(motion.Floor[foot], sample.Feet[foot].y);
        }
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
    motion.InPlaceStride = inPlace && motion.Loop &&
                           std::hypot(end.PlantedTravel.x, end.PlantedTravel.z) > 0.15f;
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
    std::vector<std::shared_ptr<AnimationClip>> Clips;
    std::shared_ptr<const Database> Index;
    std::vector<float> Weights = std::vector<float>(kDimensions, 1.0f);
    const SkeletonData* Skeleton = nullptr;
    const Motion* Active = nullptr;
    float Time = 0;
    float UntilSearch = 0;
    bool JumpHeld = false;
    AnimationPose Displayed;
    AnimationPose Last;
    AnimationPose Previous;
    AnimationPose Next;
    AnimationPose Offset;
    std::vector<Vector3> Velocity;
    float LastStep = 0;
    float Age = 0;
    Mathematics::WorldPosition LastPosition{};
    float SupportHeight = 0;
    uint32 SupportParent = kMissing;
    struct Contact
    {
        Mathematics::WorldPosition Anchor{};
        bool Planted = false;
    };
    std::array<Contact, kFootCount> Feet{};
    Vector3 Travel;
    void AvoidCrowd(const MotionEnvironment* frame, AnimationPose& pose, float dt);
    bool Waiting = false;
    Vector3 Origin;
    Quaternion Alignment;

    void Select(const EvaluationContext& ctx);
    void LockFeet(const EvaluationContext& ctx, AnimationPose& pose);
    bool Blocked(const MotionEnvironment* environment, std::span<const float> path) const;
    int FindClearFrame(const MotionEnvironment* environment, const Features& query) const;
    void Seek(const Motion& motion, float time);
    void Advance(const EvaluationContext& ctx, float dt, AnimationPose& pose);
};

void MotionMatchingNode::State::Seek(const Motion& motion, float time)
{
    AnimationPose& incoming = Offset;
    ReadPose(motion, time, Index->Rest, incoming);
    const bool switching = Last.BoneCount != 0;
    const auto& anchor = switching ? Last : Index->Rest;
    Alignment = anchor.Rotations[0] * incoming.Rotations[0].Conjugated();
    Origin = anchor.Positions[0] - Alignment.Rotate(incoming.Positions[0]);
    if (switching)
    {
        // Decay outgoing offsets and the velocity difference against the moving incoming pose.
        constexpr float kStep = 1 / kSampleRate;
        AnimationPose& next = Next;
        ReadPose(motion, std::min(time + kStep, motion.Duration), Index->Rest, next);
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
    Waiting = false;
    Time = time;
    Active = &motion;
    UntilSearch = kSearchInterval;
}

void MotionMatchingNode::State::LockFeet(const EvaluationContext& ctx, AnimationPose& pose)
{
    const auto& parents = Index->Parents;
    const auto* environment = ctx.Environment;
    if (Active->Jump || parents.size() != pose.BoneCount)
    {
        Feet = {};
        SupportHeight = 0;
        SupportParent = kMissing;
        return;
    }
    const Quaternion rotation = environment ? environment->Rotation : Quaternion::Identity();
    const auto position = environment ? environment->Position : Mathematics::WorldPosition{};
    // With no actor travel to cancel an in-place stride, a world lock
    // repeatedly catches and releases the ankle during the same stance.
    const bool stationaryStride = Active->InPlaceStride &&
        (!Previous.BoneCount || (position.X == LastPosition.X && position.Z == LastPosition.Z));
    LastPosition = position;
    const bool extracted = environment && environment->ExtractRoot;
    const Vector3 root = extracted ? (Previous.BoneCount ? pose.Positions[0] - Previous.Positions[0] : Vector3{})
                                   : pose.Positions[0];
    const Quaternion facing = extracted ? Quaternion::Identity() : pose.Rotations[0];
    struct Placement
    {
        Vector3 Local;
        bool Valid = false;
        Vector3 Correction;
        Quaternion Tilt;
        float Weight = 0;
    };
    std::array<Placement, kFootCount> placements{};
    const auto body = rotation * facing;
    float elevation = 0;
    uint32 raisedParent = kMissing;
    float raisedHeight = 0;
    uint32 pelvis = kMissing;
    for (size_t side = 0; side < Feet.size(); ++side)
    {
        const uint32 foot = Index->Feet[side];
        if (foot >= pose.BoneCount)
            continue;
        const uint32 knee = static_cast<uint32>(parents[foot]);
        if (knee >= foot)
            continue;
        const uint32 hip = static_cast<uint32>(parents[knee]);
        if (hip >= knee || hip == 0)
            continue;
        auto& contact = Feet[side];
        auto& placement = placements[side];
        const Vector3 local = FootPosition(*Skeleton, pose, foot);
        placement.Local = local;
        placement.Valid = true;
        const auto world = position + rotation.Rotate(root + facing.Rotate(local));
        const float lift = local.y - Active->Floor[side];
        constexpr float kPlantHeight = 0.025f;
        constexpr float kReleaseHeight = 0.065f;
        constexpr float kMaxReach = 0.18f;
        if (lift >= kReleaseHeight || (contact.Planted && (contact.Anchor - world).LengthSquared() > kMaxReach * kMaxReach))
            contact.Planted = false;
        if (!contact.Planted && lift <= kPlantHeight)
            contact = {world, true};

        if (stationaryStride && contact.Planted)
            contact.Anchor = world;

        Vector3 delta = contact.Planted ? contact.Anchor - world : Vector3{};
        // Fade out a strained lock before the reach limit releases it.
        const float reach = delta.Length() / kMaxReach;
        const float release = Math::Clamp01((reach - .5f) * 2);
        delta = delta * (1 - release * release * (3 - 2 * release));
        placement.Weight = contact.Planted ? Math::Clamp01((kReleaseHeight - lift) / (kReleaseHeight - kPlantHeight)) : 0;

        // Sample below the locked point, keeping the authored ankle-to-sole
        // distance. Raised ground also lifts a swinging toe before it plants.
        auto probe = contact.Planted ? contact.Anchor : world;
        probe.Y = position.Y;
        float height = 0;
        Vector3 normal;
        if (environment && environment->Ground(probe, height, normal))
        {
            // A raised surface can require full vertical correction even
            // when the horizontal lock is fading out.
            if (height > 0)
                delta = delta * placement.Weight;
            delta.y = height;
            if (height > 0)
            {
                if (!contact.Planted)
                    delta.y = std::max(0.0f, height - std::max(lift, 0.0f));
                placement.Weight = 1;
            }
            if (contact.Planted)
            {
                const Vector3 up(0, 1, 0);
                const Vector3 axis = Vector3::Cross(up, normal);
                const Quaternion tilt = Quaternion(1 + normal.y, axis.x, axis.y, axis.z).Normalized();
                placement.Tilt = body.Conjugated() * tilt * body;
            }
            // Follow the lower support. A single high step bends one knee,
            // while shared raised ground should lift the whole pelvis.
            uint32 ancestor = hip;
            while (parents[ancestor] > 0 && static_cast<uint32>(parents[ancestor]) < ancestor)
                ancestor = static_cast<uint32>(parents[ancestor]);
            if (parents[ancestor] == 0 && height > 0)
            {
                if (raisedParent == ancestor)
                {
                    pelvis = ancestor;
                    elevation = std::min(raisedHeight, height);
                }
                raisedParent = ancestor;
                raisedHeight = height;
            }
            else if (parents[ancestor] == 0 && height * placement.Weight < elevation)
            {
                pelvis = ancestor;
                elevation = height * placement.Weight;
            }
        }
        placement.Correction = delta * placement.Weight;
    }

    // Steering can carry a locked foot into the swing leg. Keep the
    // common sideways translation of two planted feet, but never let
    // the lock narrow the authored stride. A free foot contributes zero.
    const auto lateral = body.Rotate(Vector3(1, 0, 0));
    auto& left = placements[0];
    auto& right = placements[1];
    if (left.Valid && right.Valid)
    {
        const float a = Vector3::Dot(left.Correction, lateral);
        const float b = Vector3::Dot(right.Correction, lateral);
        if ((left.Local.x - right.Local.x) * (a - b) < 0)
        {
            const float common = std::clamp(0.0f, std::min(a,b), std::max(a,b));
            left.Correction = left.Correction + lateral * (common - a);
            right.Correction = right.Correction + lateral * (common - b);
        }
    }

    // A ground probe changes discontinuously at a step edge. Ease the
    // shared pelvis offset in either direction, including back to level
    // ground where neither probe requests an offset.
    if (pelvis == kMissing)
        pelvis = SupportParent;
    if (Previous.BoneCount && pelvis != kMissing)
    {
        const float dt = std::max(0.f, ctx.DeltaTime);
        const float maxStep = 1.5f * dt;
        const float change = (elevation - SupportHeight) * (1 - std::exp(-20.f * dt));
        elevation = SupportHeight + std::clamp(change, -maxStep, maxStep);
        if (std::abs(elevation) < .00001f)
            elevation = 0;
    }
    SupportHeight = elevation;
    SupportParent = elevation != 0 ? pelvis : kMissing;
    const Vector3 shift = body.Conjugated().Rotate(Vector3(0, elevation, 0));
    if (pelvis != kMissing)
        pose.Positions[pelvis] = pose.Positions[pelvis] + shift;
    for (size_t side = 0; side < Feet.size(); ++side)
    {
        const auto& placement = placements[side];
        const uint32 foot = Index->Feet[side];
        if (foot >= pose.BoneCount || placement.Weight <= 0)
            continue;
        const uint32 knee = static_cast<uint32>(parents[foot]);
        const uint32 hip = static_cast<uint32>(parents[knee]);
        Quaternion parentRotation;
        for (uint32 bone = hip; parents[bone] > 0 && static_cast<uint32>(parents[bone]) < bone;)
        {
            bone = static_cast<uint32>(parents[bone]);
            parentRotation = pose.Rotations[bone] * parentRotation;
        }
        const Quaternion ankle = pose.Rotations[hip] * pose.Rotations[knee] * pose.Rotations[foot];
        const auto tilt = Quaternion::Slerp(Quaternion::Identity(), placement.Tilt, placement.Weight);
        auto delta = placement.Correction;
        if (elevation > 0)
            delta.y = std::max(delta.y, elevation);
        const auto correction = body.Conjugated().Rotate(delta);
        const auto target = pose.Positions[0] + pose.Rotations[0].Rotate(placement.Local + correction);
        if ((correction - shift).LengthSquared() > 1e-10f)
            TwoBoneIKNode::SolveTwoBoneIK(pose, parents, hip, knee, foot, target, 1);
        pose.Rotations[foot] = (pose.Rotations[hip] * pose.Rotations[knee]).Conjugated() *
                               parentRotation.Conjugated() * tilt * parentRotation * ankle;
    }
}

MotionEnvironment::Agent MotionMatchingNode::DescribeAgent(const MotionEnvironment& frame) const
{
    MotionEnvironment::Agent agent{frame.Position, frame.Rotation.Rotate(m_State->Travel), frame.Owner};
    if (!frame.ExtractRoot && m_State->Last.BoneCount)
        agent.Position = agent.Position + frame.Rotation.Rotate(m_State->Last.Positions[0]);
    return agent;
}

void MotionMatchingNode::State::AvoidCrowd(const MotionEnvironment* frame, AnimationPose& pose, float dt)
{
    Travel = {};
    if (!Last.BoneCount || dt <= 0)
        return;

    const Vector3 step = pose.Positions[0] - Last.Positions[0];
    Travel = Vector3(step.x, 0, step.z) / dt;
    if (!frame || frame->Crowd.empty() || Active->Jump || Travel.LengthSquared() < 0.0001f)
        return;

    const auto origin = frame->ExtractRoot ? frame->Position : frame->Position + frame->Rotation.Rotate(Last.Positions[0]);
    const Vector3 forward = frame->Rotation.Rotate(Travel);
    constexpr float kClearance = 0.72f;
    constexpr float kLookAhead = 1.15f;
    const auto safe = [&](Vector3 velocity) {
        for (const auto& peer : frame->Crowd)
        {
            if (peer.Owner == frame->Owner)
                continue;
            Vector3 separation = peer.Position - origin;
            if (std::abs(separation.y) > 1.6f)
                continue;
            separation.y = 0;
            Vector3 approach = velocity - peer.Velocity;
            approach.y = 0;
            const float closing = Vector3::Dot(separation, approach);
            if (closing <= 0)
                continue;
            const float time = std::min(kLookAhead, closing / std::max(approach.LengthSquared(), 1e-8f));
            if ((separation - approach * time).LengthSquared() < kClearance * kClearance)
                return false;
        }
        return true;
    };
    if (safe(forward))
        return;

    // Prefer the same local passing side for head-on traffic. Keep the stride
    // length when possible, then try shorter steps before yielding in place.
    Vector3 chosen;
    bool found = false;
    for (float scale : {1.0f, 0.5f})
    {
        for (int turn : {0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -6})
        {
            const auto yaw = Quaternion::FromAxisAngle(Vector3(0, 1, 0), turn * 0.24f);
            const auto velocity = yaw.Rotate(forward) * scale;
            if (!safe(velocity) || frame->Blocked(origin, origin + velocity * (3 * kHorizon)))
                continue;
            chosen = frame->Rotation.Conjugated().Rotate(velocity);
            found = true;
            break;
        }
        if (found)
            break;
    }
    const Vector3 correction = (chosen - Travel) * dt;
    // Carry the correction through sampling and loop wraps. A one-frame offset
    // would be paid back by the next extracted root delta.
    Origin = Origin + correction;
    pose.Positions[0] = pose.Positions[0] + correction;
    Travel = chosen;
}

bool MotionMatchingNode::State::Blocked(const MotionEnvironment* environment, std::span<const float> path) const
{
    if (!environment)
        return false;
    auto origin = environment->Position;
    Quaternion facing = environment->Rotation;
    if (Last.BoneCount && !environment->ExtractRoot)
    {
        origin = origin + facing.Rotate(Last.Positions[0]);
        facing = facing * Last.Rotations[0];
    }
    auto from = origin;
    for (size_t step = 0; step < kTrajectorySize; step += 4)
    {
        const auto to = origin + facing.Rotate(Vector3(path[step], 0, path[step + 1]));
        if ((to - from).LengthSquared() > 0.0001f && environment->Blocked(from, to))
            return true;
        from = to;
    }
    return false;
}

int MotionMatchingNode::State::FindClearFrame(const MotionEnvironment* environment, const Features& query) const
{
    const auto nearest = [&](const Features& target) {
        return Index->Tree->search_nn(Index->Points.data(), target.data(), Weights);
    };
    const int first = nearest(query);
    if (first < 0 || !Blocked(environment, Index->Point(first)))
        return first;

    // Bound the number of scene queries independently of the size of the clip library.
    // Probe slower paths, sidesteps and a stop, scoring against the original intent.
    constexpr std::array directions = {
        Vector3(0, 0, 0.5f), Vector3(0.707f, 0, 0.707f), Vector3(-0.707f, 0, 0.707f),
        Vector3(1, 0, 0), Vector3(-1, 0, 0), Vector3(0, 0, 0)};
    float bestCost = std::numeric_limits<float>::max();
    int best = -1;
    for (const Vector3& direction : directions)
    {
        Features alternative = query;
        for (size_t i = 0; i < kTrajectorySize; i += 4)
        {
            alternative[i] = direction.z * query[i] + direction.x * query[i + 1];
            alternative[i + 1] = direction.z * query[i + 1] - direction.x * query[i];
        }
        const int frame = nearest(alternative);
        if (frame < 0 || frame == first || frame == best)
            continue;
        const auto point = Index->Point(frame);
        const float cost = Cost(point, query, Weights);
        if (cost < bestCost && !Blocked(environment, point))
        {
            best = frame;
            bestCost = cost;
        }
    }
    return best;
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
        const Motion* best = nullptr;
        float distance = std::numeric_limits<float>::max();
        for (const auto& motion : Index->Motions)
        {
            if (!motion.Jump)
                continue;
            const Vector3 delta = motion.Start.Facing.Conjugated().Rotate(motion.End.Root - motion.Start.Root);
            Features jumpPath{};
            for (size_t step = 0; step < 3; ++step)
                WriteTrajectory(jumpPath, step, delta * ((step + 1) / 3.0f), Quaternion::Identity());
            if (Blocked(ctx.Environment, jumpPath))
                continue;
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
    if (!Index->Tree || (Active && UntilSearch > 0 && Time < Active->Duration))
        return;

    UntilSearch = kSearchInterval;
    std::span<const float> current;
    if (Active && Active->Count)
    {
        const size_t frame = std::min(Active->Count - 1, static_cast<size_t>(Time * kSampleRate));
        current = Index->Point(Active->First + frame);
        std::copy(current.begin() + kTrajectorySize, current.end(), query.begin() + kTrajectorySize);
    }
    std::fill(Weights.begin() + kTrajectorySize, Weights.end(), !current.empty() ? 1.0f : 0.0f);
    const int choice = FindClearFrame(ctx.Environment, query);
    Waiting = choice < 0;
    if (Waiting)
        return;
    const Frame& frame = Index->Frames[choice];
    const auto& motion = Index->Motions[frame.ClipIndex];
    if (!current.empty() && Time < Active->Duration && !Blocked(ctx.Environment, current))
    {
        constexpr float kSwitchPenalty = 0.025f;
        const float candidate = Cost(Index->Point(choice), query, Weights);
        if (candidate + kSwitchPenalty >= Cost(current, query, Weights))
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
    ReadPose(motion, Time, Index->Rest, pose);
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
    AvoidCrowd(ctx.Environment, pose, dt);
    // Transition offsets and velocities must come from the animation.
    // Feeding terrain IK back into Seek applies the height a second time.
    std::swap(Previous, Last);
    Last.CopyFrom(pose);
    LockFeet(ctx, pose);
    Displayed.CopyFrom(pose);
    LastStep = dt;
}

MotionMatchingNode::MotionMatchingNode(const GUID& model) : m_Model(model), m_State(std::make_unique<State>()) {}
MotionMatchingNode::~MotionMatchingNode() = default;

void MotionMatchingNode::AddClip(std::shared_ptr<AnimationClip> clip)
{
    if (!clip)
        return;
    m_State->Clips.push_back(std::move(clip));
    m_State->Index.reset();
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
    if (state.Skeleton != ctx.TargetSkeleton || state.Index->Rest.BoneCount != ctx.TargetSkeleton->BoneCount ||
        std::any_of(state.Index->Motions.begin(), state.Index->Motions.end(), [](const Motion& motion) {
            return motion.Data != motion.Clip->GetRuntimeData() || motion.Duration != motion.Clip->GetDuration();
        }))
    {
        state.Active = nullptr;
        state.SupportHeight = 0;
        state.SupportParent = kMissing;
        state.Last.Resize(0);
        state.Previous.Resize(0);
        state.JumpHeld = false;
        state.Feet = {};
        state.Waiting = false;
        state.Skeleton = ctx.TargetSkeleton;
        state.Index = AcquireDatabase(*ctx.TargetSkeleton, state.Clips);
    }
    const float dt = std::isfinite(ctx.DeltaTime) ? std::max(0.0f, ctx.DeltaTime) : 0;
    if (!state.Active || dt > 0)
        state.Select(ctx);
    if (state.Waiting)
    {
        state.Travel = {};
        state.UntilSearch -= dt;
        outPose.CopyFrom(state.Last.BoneCount ? state.Displayed : state.Index->Rest);
    }
    else if (!state.Active)
        outPose.CopyFrom(state.Index->Rest);
    else if (dt == 0 && state.Last.BoneCount)
        outPose.CopyFrom(state.Displayed);
    else
        state.Advance(ctx, dt, outPose);
}
} // namespace GameEngine::Animation
