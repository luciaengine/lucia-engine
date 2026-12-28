#include "Engine/Rendering/TimelinePlayback.h"

#include "Animation/AnimationTimeline.h"
#include "Animation/TimelineAsset.h"
#include "AssetCore/Asset.h"
#include "AssetCore/AssetTypes.h"
#include "Assets/AssetManager.h"
#include "Audio/AudioSystem.h"
#include "Components/Animation/AnimatedSprite2D.h"
#include "Components/Animation/AnimatorRef.h"
#include "Sprite2D/SpriteFrames.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Animation/TimelinePlaybackState.h"
#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/ClipStore.h"
#include "Logger/Logger.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <atomic>
#include <cstring>
#include <future>
#include <glm/gtc/quaternion.hpp>
#include <mutex>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
namespace
{

using namespace GameEngine::Components;
using Mathematics::Quaternion;
using Mathematics::Vector3;

std::mutex g_MethodCallbackMutex;
std::unordered_map<std::string, TimelineMethodCallback> g_MethodCallbacks;
std::atomic<ManagedTimelineMethodListener> g_ManagedMethodListener{nullptr};

std::atomic<bool> g_HasAnyActiveCameraCut{false};
std::mutex g_ActiveCameraCutMutex;
FlatMap<uint64_t, ActiveCameraCut> g_ActiveCameraCuts;

void ResetActiveCameraCut(ActiveCameraCut& cut)
{
    cut.hasActiveCut = false;
    cut.isBlending = false;
    cut.lockToCut = false;
    cut.primaryCamera = ECS::EntityHandle{};
    cut.primaryCameraGuid = GUID();
    cut.primaryBindingId.clear();
    cut.primaryClipName.clear();
    cut.primaryLocalTime = 0.0f;
    cut.primaryPriority = 0;

    cut.hasSecondaryCut = false;
    cut.secondaryCamera = ECS::EntityHandle{};
    cut.secondaryCameraGuid = GUID();
    cut.secondaryBindingId.clear();
    cut.secondaryClipName.clear();
    cut.secondaryLocalTime = 0.0f;
    cut.secondaryPriority = 0;

    cut.blendWeight = 0.0f;
}

float32 DbToLinear(float32 volumeDb)
{
    return std::pow(10.0f, volumeDb / 20.0f);
}

Quaternion RotationFromSample(const Mathematics::Vector4& value, uint8 componentCount)
{
    if (componentCount >= 4)
    {
        return Quaternion(value[3], value[0], value[1], value[2]).Normalized();
    }
    const float32 degToRad = 3.14159265358979323846f / 180.0f;
    const glm::quat q = glm::quat(glm::vec3(value[0] * degToRad,
                                             value[1] * degToRad,
                                             value[2] * degToRad));
    return Quaternion(q);
}

bool PathSegmentEquals(std::string_view segment, std::string_view entityName)
{
    return !segment.empty() && segment == entityName;
}

ECS::EntityHandle FindChildByName(ECS::World& world,
                                  ECS::EntityHandle parent,
                                  std::string_view segment)
{
    ECS::EntityHandle found;
    // Path binding resolves names against the authored hierarchy, which
    // includes branches that are currently switched off.
    world.Query<ECS::Read<Parent>, ECS::Read<Name>>().IncludeDisabled().Each([&](ECS::EntityHandle entity, const Parent& p, const Name& name)
    {
        if (found.IsValid())
            return;
        if (p.Entity != parent)
            return;
        if (PathSegmentEquals(segment, name.View()))
            found = entity;
    });
    return found;
}

void ApplyAnimatorClipToSubtree(ECS::World& world,
                                const std::vector<ECS::EntityHandle>& subtree,
                                uint32_t clipIndex,
                                float32 localTimeSeconds,
                                float32 speedScale,
                                bool loop)
{
    for (ECS::EntityHandle entity : subtree)
    {
        auto* anim = world.GetComponent<AnimatorRef>(entity);
        auto* skel = world.GetComponent<SkeletonRef>(entity);
        if (!anim || !skel)
            continue;

        AnimatorRef updated = *anim;
        updated.ClipIndex = clipIndex;
        updated.Time = localTimeSeconds;
        updated.Speed = speedScale;
        // Timeline drives absolute clip time each frame; AnimationSystem must not add deltaTime.
        updated.Flags |= AnimatorRef::kFlag_Paused;
        if (loop)
            updated.Flags |= AnimatorRef::kFlag_Loop;
        else
            updated.Flags &= ~AnimatorRef::kFlag_Loop;
        world.AddComponentImmediate(entity, updated);
    }
}

void ApplyScalarPropertyPath(Components::Light* light,
                             Components::PostProcessVolume* postProcess,
                             std::string_view propertyPath,
                             float32 value)
{
    if (propertyPath == "Light.intensity" || propertyPath == "Light.Intensity")
    {
        if (light)
            light->Intensity = value;
        return;
    }
    if (propertyPath == "PostProcessVolume.weight" || propertyPath == "PostProcess.Weight")
    {
        if (postProcess)
            postProcess->Weight = value;
        return;
    }
    // Any other track path matches nothing and is ignored. Exposure is a property of the camera,
    // so "PostProcessVolume.exposure" is such a path.
}

// `propertyPath` is the property path of the sample's track.
void ApplyValueSample(ECS::World& world,
                      ECS::EntityHandle target,
                      std::string_view propertyPath,
                      Animation::TimelineTrackType trackType,
                      const Mathematics::Vector4& value,
                      uint8 componentCount)
{
    // Write grants are branch-scoped: each track type dirties only the column it
    // actually writes (a Light-only track must not re-trigger Changed<Transform> gates).
    switch (trackType)
    {
    case Animation::TimelineTrackType::Position3D:
    {
        auto* transform = world.GetComponentForWrite<Transform>(target);
        if (!transform)
            return;
        const Mathematics::WorldPosition position{value[0], value[1], value[2]};
        *transform = Transform::FromTRS(position, transform->GetRotation(), transform->GetScale());
        return;
    }
    case Animation::TimelineTrackType::Rotation3D:
    {
        auto* transform = world.GetComponentForWrite<Transform>(target);
        if (!transform)
            return;
        const Quaternion rotation = RotationFromSample(value, componentCount);
        *transform = Transform::FromTRS(transform->GetPosition(), rotation, transform->GetScale());
        return;
    }
    case Animation::TimelineTrackType::Scale3D:
    {
        auto* transform = world.GetComponentForWrite<Transform>(target);
        if (!transform)
            return;
        const Vector3 scale(value[0], value[1], value[2]);
        *transform = Transform::FromTRS(transform->GetPosition(), transform->GetRotation(), scale);
        return;
    }
    case Animation::TimelineTrackType::Property:
    case Animation::TimelineTrackType::Bezier:
    {
        // ApplyScalarPropertyPath only addresses Light.* / PostProcessVolume.* paths;
        // Transform.* paths are handled below and must not grant those columns.
        const bool transformPath = propertyPath.starts_with("Transform.");
        if (componentCount >= 1 && !propertyPath.empty() && !transformPath)
        {
            auto* light = world.GetComponentForWrite<Light>(target);
            auto* postProcess = world.GetComponentForWrite<PostProcessVolume>(target);
            ApplyScalarPropertyPath(light, postProcess, propertyPath, value[0]);
        }

        if (!transformPath)
            return;

        auto* transform = world.GetComponentForWrite<Transform>(target);
        if (!transform)
            return;

        if (propertyPath == "Transform.position" && componentCount >= 3)
        {
            const Mathematics::WorldPosition position{value[0], value[1], value[2]};
            *transform = Transform::FromTRS(position, transform->GetRotation(), transform->GetScale());
            return;
        }
        if (propertyPath == "Transform.scale" && componentCount >= 3)
        {
            const Vector3 scale(value[0], value[1], value[2]);
            *transform = Transform::FromTRS(transform->GetPosition(), transform->GetRotation(), scale);
            return;
        }
        if (propertyPath == Animation::kTransformRotationPropertyPath && componentCount >= 3)
        {
            const Quaternion rotation = RotationFromSample(value, componentCount);
            *transform = Transform::FromTRS(transform->GetPosition(), rotation, transform->GetScale());
            return;
        }
        return;
    }
    case Animation::TimelineTrackType::BlendShape:
    {
        auto* morph = world.GetComponentForWrite<MorphTargetWeights>(target);
        if (!morph || componentCount < 1)
            return;
        if (morph->weightCount > 0)
        {
            morph->weights[0] = value[0];
            ++morph->version;
            world.AddComponentImmediate(target, *morph);
        }
        return;
    }
    default:
        return;
    }
}

void ApplySpriteSampleToTarget(ECS::World& world,
                               AssetManager& assetManager,
                               const TimelinePlaybackApplyContext& context,
                               std::string_view targetPath,
                               const GUID& spriteFramesGuid,
                               const std::string& animationName,
                               int32 frameIndex,
                               float32 localTime,
                               float32 speedScale,
                               bool flipX,
                               bool flipY)
{
    auto applyToEntity = [&](ECS::EntityHandle entity)
    {
        auto* sprite = world.GetComponentForWrite<AnimatedSprite2D>(entity);
        if (!sprite)
            return;
        if (!spriteFramesGuid.IsNull())
            sprite->SpriteFrames.Set(spriteFramesGuid);
        if (!animationName.empty())
            sprite->SetAnimationName(animationName);
        sprite->SpeedScale = speedScale;
        sprite->FlipX = flipX;
        sprite->FlipY = flipY;
        sprite->Playing = false;

        float32 timeSeconds = std::max(0.0f, localTime);
        if (frameIndex >= 0 && !sprite->SpriteFrames.IsNull())
        {
            if (auto asset = assetManager.GetAsset(sprite->SpriteFrames.ToGuid()))
            {
                if (const auto frames = std::dynamic_pointer_cast<Sprite2D::SpriteFrames>(asset))
                {
                    if (const auto* anim = frames->FindAnimation(std::string(sprite->GetAnimationName()));
                        anim && !anim->Frames.empty())
                    {
                        const size_t idx = std::min<size_t>(static_cast<size_t>(frameIndex),
                                                            anim->Frames.size() - 1);
                        timeSeconds = 0.0f;
                        for (size_t i = 0; i < idx; ++i)
                            timeSeconds += std::max(0.0f, anim->Frames[i].DurationSeconds);
                    }
                }
            }
        }
        sprite->TimeSeconds = timeSeconds;
    };

    if (targetPath.empty())
    {
        for (ECS::EntityHandle entity : *context.subtree)
            applyToEntity(entity);
    }
    else
    {
        const ECS::EntityHandle target = ResolveEntityByTargetPath(world,
                                                                   context.rootEntity,
                                                                   targetPath,
                                                                   *context.subtree,
                                                                   context.rootNodePath);
        if (target.IsValid())
            applyToEntity(target);
    }
}

void UpdateCameraCutFromEvaluation(ECS::World& world,
                                   const Animation::CameraCutEvaluation& cutEval,
                                   const TimelinePlaybackApplyContext& context)
{
    if (!cutEval.HasActiveCut)
    {
        if (context.outActiveCameraCut)
            ResetActiveCameraCut(*context.outActiveCameraCut);
        if (g_HasAnyActiveCameraCut.load(std::memory_order_acquire) && context.rootEntity.IsValid())
        {
            ActiveCameraCut empty;
            SetTimelineActiveCameraCut(context.rootEntity, empty);
        }
        return;
    }

    ActiveCameraCut localCut;
    ActiveCameraCut& targetCut = context.outActiveCameraCut ? *context.outActiveCameraCut : localCut;
    ResolveActiveCameraCut(world,
                           context.rootEntity,
                           *context.subtree,
                           context.rootNodePath,
                           cutEval,
                           targetCut);
    if (context.rootEntity.IsValid())
        SetTimelineActiveCameraCut(context.rootEntity, targetCut);
}

void PlayTimelineAudioEvent(Audio::AudioSystem& audio,
                           const Animation::TimelineAudioEvent& event,
                           ECS::World& world,
                           ECS::EntityHandle rootEntity,
                           std::vector<Audio::AudioEmitterHandle>& activeVoices,
                           uint32_t maxPolyphony)
{
    if (event.AudioGuid.IsNull())
        return;

    Audio::PlayOptions options;
    options.volume = DbToLinear(event.VolumeDb);
    options.pitch = std::max(0.01f, event.PitchScale);
    options.loop = false;

    // An entity with a Transform always has a WorldTransform (Transform requires it), so an entity
    // without a WorldTransform has no place and its event plays in 2D.
    Audio::AudioEmitterHandle voice{};
    if (const auto* worldTransform = world.GetComponent<WorldTransform>(rootEntity))
        voice = audio.Play3D(event.AudioGuid, 0, worldTransform->GetPosition(), Vector3{}, options);
    else
        voice = audio.Play2D(event.AudioGuid, options);

    if (!voice.IsValid())
        return;

    activeVoices.push_back(voice);
    while (activeVoices.size() > maxPolyphony)
    {
        audio.Stop(activeVoices.front());
        activeVoices.erase(activeVoices.begin());
    }
}

} // namespace

uint32_t ResolveClipIndex(const GUID& clipGuid, AssetManager& assetManager)
{
    if (clipGuid.IsNull())
        return 0;

    auto& clipStore = ClipStore::Instance();
    if (uint32_t idx = clipStore.GetIndexIfPresent(clipGuid); idx != 0)
        return idx;

    return clipStore.GetOrLoadClipIndex(clipGuid, assetManager);
}

TimelineRequest RequestCompiledTimeline(AssetManager& assetManager,
                                        const GUID& timelineGuid,
                                        std::shared_ptr<const Animation::CompiledTimeline>& outCompiled)
{
    if (timelineGuid.IsNull())
        return TimelineRequest::Failed;
    SharedPtr<Asset> asset = assetManager.GetAsset(timelineGuid);
    if (!asset)
    {
        // The asset manager joins a load already in flight and refuses a failed one until its
        // file changes, so asking again each frame reads the file once.
        AssetFuture load = assetManager.LoadAssetAsync(timelineGuid, AssetLoadPriority::High);
        if (!load.Valid())
            return TimelineRequest::Failed;
        if (load.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return TimelineRequest::Pending;
        asset = load.get();
    }
    const auto* timeline = asset ? dynamic_cast<const Animation::TimelineAsset*>(asset.get()) : nullptr;
    std::shared_ptr<const Animation::CompiledTimeline> compiled = timeline ? timeline->GetCompiled() : nullptr;
    if (!compiled)
        return TimelineRequest::Failed;
    outCompiled = std::move(compiled);
    return TimelineRequest::Ready;
}

void CollectEntitiesInSubtree(ECS::World& world, ECS::EntityHandle root, std::vector<ECS::EntityHandle>& outSubtree)
{
    outSubtree.clear();
    if (!root.IsValid())
        return;

    outSubtree.push_back(root);
    std::vector<ECS::EntityHandle> descendants;
    DescendantsOf(world, root, descendants);
    outSubtree.insert(outSubtree.end(), descendants.begin(), descendants.end());
}

void CollectEntitiesInSubtree(ECS::World& world,
                              ECS::EntityHandle root,
                              Components::ParentRelationIndex& index,
                              std::vector<ECS::EntityHandle>& outSubtree)
{
    DescendantsOf(world, root, index, outSubtree);
    if (root.IsValid())
        outSubtree.insert(outSubtree.begin(), root);
}

ECS::EntityHandle ResolveEntityByTargetPath(ECS::World& world,
                                            ECS::EntityHandle rootEntity,
                                            std::string_view targetPath,
                                            const std::vector<ECS::EntityHandle>& subtree,
                                            std::string_view rootNodeOverride)
{
    ECS::EntityHandle bindRoot = rootEntity;
    if (!rootNodeOverride.empty())
    {
        const ECS::EntityHandle resolved = ResolveEntityByTargetPath(world, rootEntity, rootNodeOverride, subtree, {});
        if (resolved.IsValid())
            bindRoot = resolved;
    }

    if (targetPath.empty())
        return bindRoot;

    size_t start = 0;
    ECS::EntityHandle current = bindRoot;
    while (start <= targetPath.size())
    {
        const size_t slash = targetPath.find('/', start);
        const std::string_view segment = (slash == std::string_view::npos)
                                             ? targetPath.substr(start)
                                             : targetPath.substr(start, slash - start);
        if (!segment.empty())
        {
            const auto* currentName = world.GetComponent<Name>(current);
            if (currentName && PathSegmentEquals(segment, currentName->View()))
            {
                // Path segment names the current node.
            }
            else
            {
                const ECS::EntityHandle child = FindChildByName(world, current, segment);
                if (!child.IsValid())
                    return ECS::EntityHandle{};
                current = child;
            }
        }
        if (slash == std::string_view::npos)
            break;
        start = slash + 1;
    }
    return current;
}

bool PickDominantAnimationClip(const Animation::TimelineEvaluationResult& evaluation,
                               AssetManager& assetManager,
                               ResolvedTimelineAnimationClip& outClip)
{
    float32 bestWeight = -1.0f;
    ResolvedTimelineAnimationClip best;
    for (const auto& sample : evaluation.ActiveClips)
    {
        if (sample.ClipAssetType != AssetType::Animation)
            continue;
        const uint32_t clipIndex = ResolveClipIndex(sample.ClipGuid, assetManager);
        if (clipIndex == 0)
            continue;
        if (sample.Weight >= bestWeight)
        {
            bestWeight = sample.Weight;
            best.clipIndex = clipIndex;
            best.localTimeSeconds = sample.LocalTime;
            best.weight = sample.Weight;
        }
    }
    if (best.clipIndex == 0)
        return false;
    outClip = best;
    return true;
}

void ResolveActiveCameraCut(ECS::World& world,
                            ECS::EntityHandle rootEntity,
                            const std::vector<ECS::EntityHandle>& subtree,
                            std::string_view rootNodeOverride,
                            const Animation::CameraCutEvaluation& cutEval,
                            ActiveCameraCut& outCut)
{
    ResetActiveCameraCut(outCut);
    if (!cutEval.HasActiveCut)
        return;

    outCut.hasActiveCut = true;
    outCut.isBlending = cutEval.IsBlending;
    outCut.lockToCut = cutEval.LockToCut;
    outCut.primaryCameraGuid = cutEval.PrimaryCameraGuid;
    outCut.primaryBindingId.assign(cutEval.PrimaryBindingId);
    outCut.primaryClipName.assign(cutEval.PrimaryClipName);
    outCut.primaryLocalTime = cutEval.PrimaryLocalTime;
    outCut.primaryPriority = cutEval.PrimaryPriority;
    outCut.blendWeight = cutEval.BlendWeight;
    if (!cutEval.PrimaryBindingId.empty())
    {
        outCut.primaryCamera = ResolveEntityByTargetPath(
            world, rootEntity, cutEval.PrimaryBindingId, subtree, rootNodeOverride);
    }

    if (cutEval.HasSecondaryCut)
    {
        outCut.hasSecondaryCut = true;
        outCut.secondaryCameraGuid = cutEval.SecondaryCameraGuid;
        outCut.secondaryBindingId.assign(cutEval.SecondaryBindingId);
        outCut.secondaryClipName.assign(cutEval.SecondaryClipName);
        outCut.secondaryLocalTime = cutEval.SecondaryLocalTime;
        outCut.secondaryPriority = cutEval.SecondaryPriority;
        if (!cutEval.SecondaryBindingId.empty())
        {
            outCut.secondaryCamera = ResolveEntityByTargetPath(
                world, rootEntity, cutEval.SecondaryBindingId, subtree, rootNodeOverride);
        }
    }
}

void ApplyTimelineEvaluation(const Animation::Timeline& timeline,
                             const Animation::TimelineEvaluationResult& evaluation,
                             const TimelinePlaybackApplyContext& context)
{
    if (!context.world || !context.assetManager || !context.subtree)
        return;

    ECS::World& world = *context.world;
    ResolvedTimelineAnimationClip clip;
    if (PickDominantAnimationClip(evaluation, *context.assetManager, clip))
    {
        ApplyAnimatorClipToSubtree(world,
                                   *context.subtree,
                                   clip.clipIndex,
                                   clip.localTimeSeconds,
                                   context.speedScale,
                                   context.loop);
    }

    for (const auto& spriteSample : evaluation.SpriteSamples)
    {
        const Animation::TimelineTrack& track = timeline.Tracks[spriteSample.TrackIndex];
        ApplySpriteSampleToTarget(world,
                                  *context.assetManager,
                                  context,
                                  track.TargetPath,
                                  spriteSample.SpriteFramesGuid,
                                  spriteSample.AnimationName,
                                  spriteSample.FrameIndex,
                                  spriteSample.LocalTime,
                                  spriteSample.SpeedScale,
                                  spriteSample.FlipX,
                                  spriteSample.FlipY);
    }

    for (const auto& sample : evaluation.ValueSamples)
    {
        const Animation::TimelineTrack& track = timeline.Tracks[sample.TrackIndex];
        const ECS::EntityHandle target = ResolveEntityByTargetPath(world,
                                                                   context.rootEntity,
                                                                   track.TargetPath,
                                                                   *context.subtree,
                                                                   context.rootNodePath);
        if (!target.IsValid())
            continue;
        ApplyValueSample(world, target, track.PropertyPath, sample.TrackType, sample.Value, sample.ComponentCount);
    }

    UpdateCameraCutFromEvaluation(world, evaluation.ActiveCameraCut, context);

    if (context.audioSystem && context.activeVoices)
    {
        for (const auto& audioEvent : evaluation.AudioEvents)
            PlayTimelineAudioEvent(*context.audioSystem,
                                   audioEvent,
                                   world,
                                   context.rootEntity,
                                   *context.activeVoices,
                                   context.audioMaxPolyphony);
    }

    DispatchTimelineMethodEvents(world, context.rootEntity, evaluation.MethodEvents);
}

void ApplyFlattenedSequenceEvaluation(const Animation::FlattenedSequenceResult& evaluation,
                                      const TimelinePlaybackApplyContext& context)
{
    if (!context.world || !context.assetManager || !context.subtree)
        return;

    ECS::World& world = *context.world;

    float32 bestWeight = -1.0f;
    ResolvedTimelineAnimationClip bestClip;
    for (const auto& sample : evaluation.ActiveClips)
    {
        if (sample.ClipAssetType != AssetType::Animation)
            continue;
        const uint32_t clipIndex = ResolveClipIndex(sample.ClipGuid, *context.assetManager);
        if (clipIndex == 0)
            continue;
        if (sample.Weight >= bestWeight)
        {
            bestWeight = sample.Weight;
            bestClip.clipIndex = clipIndex;
            bestClip.localTimeSeconds = sample.LocalTime;
            bestClip.weight = sample.Weight;
        }
    }
    if (bestClip.clipIndex != 0)
    {
        ApplyAnimatorClipToSubtree(world,
                                   *context.subtree,
                                   bestClip.clipIndex,
                                   bestClip.localTimeSeconds,
                                   context.speedScale,
                                   context.loop);
    }

    for (const auto& spriteSample : evaluation.SpriteSamples)
    {
        ApplySpriteSampleToTarget(world,
                                  *context.assetManager,
                                  context,
                                  spriteSample.TargetPath,
                                  spriteSample.SpriteFramesGuid,
                                  spriteSample.AnimationName,
                                  spriteSample.FrameIndex,
                                  spriteSample.LocalTime,
                                  spriteSample.SpeedScale,
                                  spriteSample.FlipX,
                                  spriteSample.FlipY);
    }

    for (const auto& sample : evaluation.ValueSamples)
    {
        const ECS::EntityHandle target = ResolveEntityByTargetPath(world,
                                                                   context.rootEntity,
                                                                   sample.TargetPath,
                                                                   *context.subtree,
                                                                   context.rootNodePath);
        if (!target.IsValid())
            continue;
        ApplyValueSample(world, target, sample.PropertyPath, sample.TrackType, sample.Value, sample.ComponentCount);
    }

    UpdateCameraCutFromEvaluation(world, evaluation.ActiveCameraCut, context);

    if (context.audioSystem && context.activeVoices)
    {
        for (const auto& audioEvent : evaluation.AudioEvents)
            PlayTimelineAudioEvent(*context.audioSystem,
                                   audioEvent,
                                   world,
                                   context.rootEntity,
                                   *context.activeVoices,
                                   context.audioMaxPolyphony);
    }

    DispatchTimelineMethodEvents(world, context.rootEntity, evaluation.MethodEvents);
}

void SetTimelineActiveCameraCut(ECS::EntityHandle playerEntity, const ActiveCameraCut& cut)
{
    if (!playerEntity.IsValid())
        return;
    if (!cut.hasActiveCut && !g_HasAnyActiveCameraCut.load(std::memory_order_acquire))
        return;

    std::lock_guard lock(g_ActiveCameraCutMutex);
    const uint64_t key = playerEntity.Bits();
    if (!cut.hasActiveCut)
    {
        g_ActiveCameraCuts.Erase(key);
        if (g_ActiveCameraCuts.Empty())
            g_HasAnyActiveCameraCut.store(false, std::memory_order_release);
        return;
    }

    ActiveCameraCut& slot = g_ActiveCameraCuts.GetOrInsert(key);
    slot.hasActiveCut = cut.hasActiveCut;
    slot.isBlending = cut.isBlending;
    slot.lockToCut = cut.lockToCut;
    slot.primaryCamera = cut.primaryCamera;
    slot.primaryCameraGuid = cut.primaryCameraGuid;
    slot.primaryBindingId.assign(cut.primaryBindingId);
    slot.primaryClipName.assign(cut.primaryClipName);
    slot.primaryLocalTime = cut.primaryLocalTime;
    slot.primaryPriority = cut.primaryPriority;
    slot.hasSecondaryCut = cut.hasSecondaryCut;
    slot.secondaryCamera = cut.secondaryCamera;
    slot.secondaryCameraGuid = cut.secondaryCameraGuid;
    slot.secondaryBindingId.assign(cut.secondaryBindingId);
    slot.secondaryClipName.assign(cut.secondaryClipName);
    slot.secondaryLocalTime = cut.secondaryLocalTime;
    slot.secondaryPriority = cut.secondaryPriority;
    slot.blendWeight = cut.blendWeight;
    g_HasAnyActiveCameraCut.store(true, std::memory_order_release);
}

bool TryGetTimelineActiveCameraCut(ECS::EntityHandle playerEntity, ActiveCameraCut& outCut)
{
    ResetActiveCameraCut(outCut);
    if (!playerEntity.IsValid() || !g_HasAnyActiveCameraCut.load(std::memory_order_acquire))
        return false;

    std::lock_guard lock(g_ActiveCameraCutMutex);
    const ActiveCameraCut* found = g_ActiveCameraCuts.Find(playerEntity.Bits());
    if (!found || !found->hasActiveCut)
        return false;
    outCut = *found;
    return true;
}

bool TryGetActiveCameraCut(ActiveCameraCut& outCut)
{
    ResetActiveCameraCut(outCut);
    if (!g_HasAnyActiveCameraCut.load(std::memory_order_acquire))
        return false;

    std::lock_guard lock(g_ActiveCameraCutMutex);
    const ActiveCameraCut* winner = nullptr;
    uint64_t winnerKey = 0;
    for (const auto& [key, cut] : g_ActiveCameraCuts)
    {
        if (!cut.hasActiveCut)
            continue;
        if (!winner ||
            cut.primaryPriority > winner->primaryPriority ||
            (cut.primaryPriority == winner->primaryPriority && key > winnerKey))
        {
            winner = &cut;
            winnerKey = key;
        }
    }
    if (!winner)
        return false;
    outCut = *winner;
    return true;
}

void ClearTimelineActiveCameraCuts()
{
    std::lock_guard lock(g_ActiveCameraCutMutex);
    g_ActiveCameraCuts.Clear();
    g_HasAnyActiveCameraCut.store(false, std::memory_order_release);
}

void RegisterTimelineMethodCallback(std::string methodName, TimelineMethodCallback callback)
{
    std::lock_guard lock(g_MethodCallbackMutex);
    g_MethodCallbacks[std::move(methodName)] = std::move(callback);
}

void UnregisterTimelineMethodCallback(std::string_view methodName)
{
    std::lock_guard lock(g_MethodCallbackMutex);
    g_MethodCallbacks.erase(std::string(methodName));
}

void ClearTimelineMethodCallbacks()
{
    std::lock_guard lock(g_MethodCallbackMutex);
    g_MethodCallbacks.clear();
}

void SetManagedTimelineMethodListener(ManagedTimelineMethodListener listener)
{
    g_ManagedMethodListener.store(listener, std::memory_order_release);
}

void DispatchTimelineMethodEvents(ECS::World& world,
                                  ECS::EntityHandle rootEntity,
                                  const std::vector<Animation::TimelineMethodEvent>& events)
{
    for (const auto& event : events)
    {
        if (const auto listener = g_ManagedMethodListener.load(std::memory_order_acquire))
        {
            listener(rootEntity.Bits(),
                                    event.MethodName.c_str(),
                                    event.Arguments.c_str());
        }
    }

    std::lock_guard lock(g_MethodCallbackMutex);
    for (const auto& event : events)
    {
        const auto it = g_MethodCallbacks.find(event.MethodName);
        if (it != g_MethodCallbacks.end())
            it->second(world, rootEntity, event);
        else if (!g_ManagedMethodListener.load(std::memory_order_acquire))
            Logger::Log::Debug("Timeline method event '{}' had no registered callback", event.MethodName);
    }
}

void EnsureTimelinePlaybackState(ECS::World& world, ECS::EntityHandle entity, const TimelinePlaybackState& initial)
{
    if (world.GetComponent<TimelinePlaybackState>(entity))
        world.AddComponentImmediate(entity, initial);
    else
        world.AddComponentImmediate(entity, initial);
}

} // namespace GameEngine::Engine::Renderer
