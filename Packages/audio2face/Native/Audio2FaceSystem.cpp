#include "Audio2FaceSystem.h"

#include "Audio2FaceComponent.h"
#include "Audio2FaceFormantSolver.h"
#include "Audio2FaceWavLoader.h"

#include "Animation/Facial/FacialChannel.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::Audio2Face
{
namespace
{

using Animation::FacialChannel;
using Animation::FacialPose;

constexpr float kMaxStepDt = 0.05f;
constexpr float kDefaultEvalDt = 1.0f / 30.0f;
constexpr float kSyntheticCycleSeconds = 4.0f;
constexpr uint32 kFrameSamples = 512u;

struct EntityKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityBits = 0u;

    bool operator==(const EntityKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& key) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, key.WorldId);
        h = Hashing::HashCombine(h, key.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct RuntimeEntry
{
    FormantAudio2FaceProvider Solver;
    LoadedWavAudio WavAudio;
    std::string LoadedWavPath;
    std::vector<float> ScratchPcm;
    FacialPose LastPose;
    AnimatorAuxOutputs LastAux;
    bool Initialized = false;
    bool SeenThisFrame = false;
};

std::mutex g_Mutex;
std::unordered_map<EntityKey, RuntimeEntry, EntityKeyHash> g_Entries;

bool IsDescendantOf(ECS::World& world, ECS::EntityHandle candidate, ECS::EntityHandle ancestor)
{
    ECS::EntityHandle current = candidate;
    for (int depth = 0; depth < 16; ++depth)
    {
        const auto* parent = world.GetComponent<Components::Parent>(current);
        if (!parent || !parent->Entity.IsValid() || !world.IsValid(parent->Entity))
            return false;
        if (parent->Entity == ancestor)
            return true;
        current = parent->Entity;
    }
    return false;
}

void WriteMorphTargetsValueGated(ECS::World& world, ECS::EntityHandle entity, const FacialPose& pose)
{
    const auto* existing = world.GetComponent<Components::MorphTargetWeights>(entity);
    if (!existing)
        return;

    bool changed = existing->weightCount < FacialPose::kChannelCount;
    if (!changed)
    {
        for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        {
            if (std::fabs(existing->weights[i] - pose.Weights[i]) > 1.0e-4f)
            {
                changed = true;
                break;
            }
        }
    }
    if (!changed)
        return;

    auto* writable = world.GetComponentForWrite<Components::MorphTargetWeights>(entity);
    if (!writable)
        return;
    writable->weightCount = std::max(writable->weightCount, static_cast<uint32>(FacialPose::kChannelCount));
    for (size_t i = 0u; i < FacialPose::kChannelCount; ++i)
        writable->weights[i] = pose.Weights[i];
    ++writable->version;
}

void DriveChildFaceIndicators(ECS::World& world,
                              ECS::EntityHandle rootEntity,
                              const FacialPose& pose,
                              const AnimatorAuxOutputs& aux)
{
    const float jaw = pose.GetWeight(FacialChannel::JawOpen);
    const float funnel = pose.GetWeight(FacialChannel::MouthFunnel);
    const float smile = 0.5f * (pose.GetWeight(FacialChannel::MouthSmileLeft) + pose.GetWeight(FacialChannel::MouthSmileRight));
    const float browUp = pose.GetWeight(FacialChannel::BrowInnerUp);
    const float browDown = 0.5f * (pose.GetWeight(FacialChannel::BrowDownLeft) + pose.GetWeight(FacialChannel::BrowDownRight));
    const float blinkL = pose.GetWeight(FacialChannel::EyeBlinkLeft);
    const float blinkR = pose.GetWeight(FacialChannel::EyeBlinkRight);

    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>, ECS::Write<Components::Transform>>().Each(
        [&](ECS::EntityHandle child, const Components::Parent&, const Components::Name& name, Components::Transform& xf)
        {
            if (!IsDescendantOf(world, child, rootEntity))
                return;
            const std::string_view label = name.View();
            const Mathematics::Vector3 pos(static_cast<float>(xf.Position.X), static_cast<float>(xf.Position.Y), static_cast<float>(xf.Position.Z));
            const Mathematics::Vector3 scale = xf.GetScale();
            if (label == "FaceJaw")
            {
                xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(
                        0.0f,
                        -0.055f - jaw * 0.045f + aux.LowerTeethOffsetY,
                        0.085f + aux.LowerTeethOffsetZ)),
                    Mathematics::Quaternion::Identity(),
                    Mathematics::Vector3(0.11f - funnel * 0.03f + smile * 0.03f, 0.022f + jaw * 0.035f, 0.035f));
            }
            else if (label == "FaceLeftBrow")
            {
                xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(-0.048f, 0.068f + (browUp - browDown) * 0.022f, 0.10f)),
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 0.0f, 1.0f), (browUp - browDown) * 0.25f),
                    scale);
            }
            else if (label == "FaceRightBrow")
            {
                xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.048f, 0.068f + (browUp - browDown) * 0.022f, 0.10f)),
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 0.0f, 1.0f), -(browUp - browDown) * 0.25f),
                    scale);
            }
            else if (label == "FaceLeftEye")
            {
                const Mathematics::Quaternion eyeRot =
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                                                           Mathematics::ToRadians(aux.LeftEyeYawDeg)) *
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f),
                                                           Mathematics::ToRadians(-aux.LeftEyePitchDeg));
                xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(pos.x, 0.035f, 0.10f)),
                    eyeRot.Normalized(),
                    Mathematics::Vector3(0.032f, std::max(0.004f, 0.024f * (1.0f - blinkL)), 0.018f));
            }
            else if (label == "FaceRightEye")
            {
                const Mathematics::Quaternion eyeRot =
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                                                           Mathematics::ToRadians(aux.RightEyeYawDeg)) *
                    Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1.0f, 0.0f, 0.0f),
                                                           Mathematics::ToRadians(-aux.RightEyePitchDeg));
                xf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(pos.x, 0.035f, 0.10f)),
                    eyeRot.Normalized(),
                    Mathematics::Vector3(0.032f, std::max(0.004f, 0.024f * (1.0f - blinkR)), 0.018f));
            }
        });
}

} // namespace

bool Audio2FaceSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_Mutex);
        if (!g_Entries.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::Audio2Face>>().Count() != 0u;
}

void Audio2FaceSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;
    const float evalDt = (dt > 1e-4f) ? dt : kDefaultEvalDt;

    std::lock_guard<std::mutex> lock(g_Mutex);
    for (auto& [key, entry] : g_Entries)
    {
        if (key.WorldId == worldId)
            entry.SeenThisFrame = false;
    }

    struct PendingFaceDrive
    {
        ECS::EntityHandle Entity;
        FacialPose Pose;
        AnimatorAuxOutputs Aux;
    };
    std::vector<PendingFaceDrive> childDrives;

    world.Query<ECS::Write<Components::Audio2Face>>().Each(
        [&](ECS::EntityHandle entity, Components::Audio2Face& comp)
        {
            if (!comp.Enabled || !ECS::Entity(&world, entity).IsEnabled<Components::Audio2Face>())
                return;

            const EntityKey key{worldId, entity.Bits()};
            RuntimeEntry& entry = g_Entries[key];
            entry.SeenThisFrame = true;
            entry.Initialized = true;

            const std::string requestedWav(comp.GetWavPathView());
            if (!requestedWav.empty() && requestedWav != entry.LoadedWavPath)
            {
                entry.LoadedWavPath = requestedWav;
                LoadedWavAudio loaded;
                if (LoadWavMono16kHz(requestedWav, loaded, nullptr))
                {
                    entry.WavAudio = std::move(loaded);
                    comp.WavLoadedSamples = static_cast<uint32>(entry.WavAudio.Samples.size());
                    comp.WavDurationSeconds = entry.WavAudio.DurationSeconds;
                }
                else
                {
                    entry.WavAudio = LoadedWavAudio{};
                    comp.WavLoadedSamples = 0u;
                    comp.WavDurationSeconds = 0.0f;
                }
            }
            else if (requestedWav.empty() && !entry.LoadedWavPath.empty())
            {
                entry.LoadedWavPath.clear();
                entry.WavAudio = LoadedWavAudio{};
                comp.WavLoadedSamples = 0u;
                comp.WavDurationSeconds = 0.0f;
            }

            if (!std::isfinite(comp.PlaybackTime) || comp.PlaybackTime < 0.0f)
                comp.PlaybackTime = 0.0f;

            const bool useWav = !entry.WavAudio.Samples.empty() && !comp.UseSyntheticSpeech;
            const float clipDuration = useWav ? entry.WavAudio.DurationSeconds : kSyntheticCycleSeconds;
            if (!useWav)
                comp.WavDurationSeconds = kSyntheticCycleSeconds;

            if (comp.Playing)
            {
                comp.PlaybackTime += dt;
                if (clipDuration > 1e-4f)
                {
                    if (comp.Looping)
                        comp.PlaybackTime = Math::Wrap(comp.PlaybackTime, clipDuration);
                    else if (comp.PlaybackTime > clipDuration)
                        comp.PlaybackTime = clipDuration;
                }
            }

            AudioPcmFrame frame;
            frame.SampleRateHz = kTargetSampleRateHz;
            frame.ChannelCount = 1u;

            if (useWav)
            {
                const size_t total = entry.WavAudio.Samples.size();
                const size_t start = static_cast<size_t>(comp.PlaybackTime * static_cast<float>(kTargetSampleRateHz));
                entry.ScratchPcm.resize(kFrameSamples);
                if (comp.Looping)
                {
                    for (size_t i = 0u; i < kFrameSamples; ++i)
                        entry.ScratchPcm[i] = entry.WavAudio.Samples[(start + i) % total];
                }
                else if (start < total)
                {
                    for (size_t i = 0u; i < kFrameSamples; ++i)
                        entry.ScratchPcm[i] = (start + i < total) ? entry.WavAudio.Samples[start + i] : 0.0f;
                }
                else
                {
                    std::fill(entry.ScratchPcm.begin(), entry.ScratchPcm.end(), 0.0f);
                }
                frame.Samples = entry.ScratchPcm;
            }
            else if (comp.UseSyntheticSpeech && (comp.Looping || comp.PlaybackTime < kSyntheticCycleSeconds))
            {
                GenerateSyntheticSpeechFrame(comp.PlaybackTime, kFrameSamples, kTargetSampleRateHz, entry.ScratchPcm);
                frame.Samples = entry.ScratchPcm;
            }
            else
            {
                entry.ScratchPcm.assign(kFrameSamples, 0.0f);
                frame.Samples = entry.ScratchPcm;
            }

            entry.Solver.SetConfig(BuildSolverConfigFromComponent(comp));
            entry.Solver.SetEmotion(BuildEmotionWeightsFromComponent(comp));
            entry.Solver.SetTimeSeconds(comp.PlaybackTime);
            entry.Solver.SetDeltaTimeSeconds(evalDt);

            FacialPose pose;
            if (!entry.Solver.Evaluate(frame, pose))
                return;

            entry.LastPose = pose;
            entry.LastAux = entry.Solver.GetLastAuxOutputs();
            FillComponentReadouts(pose, entry.Solver.GetLastFeatures(), entry.LastAux, comp);

            WriteMorphTargetsValueGated(world, entity, pose);

            if (comp.DriveChildFaceRig)
                childDrives.push_back({entity, pose, entry.LastAux});
        });

    for (const PendingFaceDrive& drive : childDrives)
        DriveChildFaceIndicators(world, drive.Entity, drive.Pose, drive.Aux);

    for (auto it = g_Entries.begin(); it != g_Entries.end();)
    {
        if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
            it = g_Entries.erase(it);
        else
            ++it;
    }
}

bool Audio2FaceSystem::GetLastPose(std::uint64_t worldId,
                                   ECS::EntityHandle entity,
                                   FacialPose& outPose)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    const auto it = g_Entries.find(EntityKey{worldId, entity.Bits()});
    if (it == g_Entries.end() || !it->second.Initialized)
        return false;
    outPose = it->second.LastPose;
    return true;
}

void Audio2FaceSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    g_Entries.erase(EntityKey{worldId, entity.Bits()});
}

void Audio2FaceSystem::ClearWorld(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    for (auto it = g_Entries.begin(); it != g_Entries.end();)
    {
        if (it->first.WorldId == worldId)
            it = g_Entries.erase(it);
        else
            ++it;
    }
}

void Audio2FaceSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    g_Entries.clear();
}

} // namespace GameEngine::Audio2Face
