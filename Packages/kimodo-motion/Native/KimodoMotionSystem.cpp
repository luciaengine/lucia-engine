#include "KimodoMotionSystem.h"

#include "KimodoBridge.h"
#include "KimodoMotionComponent.h"

#include "Animation/AnimationPose.h"
#include "Animation/PoseToSkinMatrices.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <numbers>
#include <unordered_map>
#include <vector>

namespace GameEngine::KimodoMotion
{
namespace
{

constexpr float kMaxStepDt = 0.05f;
constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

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
    uint32 LastRevision = 0u;
    bool Initialized = false;
    bool SeenThisFrame = false;
    bool MeshVisibilityInitialized = false;
    bool LastShowSkinnedMesh = true;
    bool UsedRemoteLastBuild = false;
    KimodoMotionClip Clip;
    Animation::CanonicalHumanoidPose LastPose;
    KimodoTrajectorySample LastRoot;
    Animation::AnimationPose AnimPose;
    Animation::PoseSampleWorkspace SkinWorkspace;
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

void DriveChildBoneTransforms(ECS::World& world,
                              ECS::EntityHandle rootEntity,
                              const Animation::CanonicalHumanoidPose& pose,
                              KimodoSkeletonKind kind,
                              bool stripRootHeading,
                              float headingRadians)
{
    const Mathematics::Quaternion invHeading = Mathematics::Quaternion::FromAxisAngle(
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), -headingRadians);
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>, ECS::Write<Components::Transform>>().Each(
        [&](ECS::EntityHandle childEntity,
            const Components::Parent& /*parent*/,
            const Components::Name& name,
            Components::Transform& transform)
        {
            if (!IsDescendantOf(world, childEntity, rootEntity))
                return;
            const std::string_view label = name.View();
            Animation::HumanBone bone = Animation::HumanBoneFromString(label);
            if (bone == Animation::HumanBone::None)
                bone = MapKimodoJointToHumanBone(kind, label);
            if (bone == Animation::HumanBone::None)
                return;

            const size_t slot = static_cast<size_t>(bone);
            if (!pose.HasRotation[slot])
                return;

            const Mathematics::Vector3 scale = transform.GetScale();
            Mathematics::WorldPosition pos = transform.GetPosition();
            Mathematics::Quaternion rot = pose.GetRotation(bone);
            if (bone == Animation::HumanBone::Hips)
            {
                if (pose.HasRootTranslation)
                {
                    pos = Mathematics::WorldPosition::FromVector3(
                        Mathematics::Vector3(0.0f, pose.RootTranslation.y, 0.0f));
                }
                if (stripRootHeading)
                    rot = (invHeading * rot).Normalized();
            }
            transform = Components::Transform::FromTRS(pos, rot, scale);
        });
}

void ApplySkinnedMeshVisibility(ECS::World& world, ECS::EntityHandle rootEntity, bool visible)
{
    std::vector<ECS::EntityHandle> meshEntities;
    if (world.HasComponent<Components::MeshRenderer>(rootEntity))
        meshEntities.push_back(rootEntity);

    // Query Parent+Name so disabled MeshRenderer children remain discoverable when re-enabling.
    world.Query<ECS::Read<Components::Parent>, ECS::Read<Components::Name>>().Each(
        [&](ECS::EntityHandle childEntity, const Components::Parent&, const Components::Name&)
        {
            if (world.HasComponent<Components::MeshRenderer>(childEntity) &&
                IsDescendantOf(world, childEntity, rootEntity))
            {
                meshEntities.push_back(childEntity);
            }
        });

    for (ECS::EntityHandle target : meshEntities)
    {
        ECS::Entity ent(&world, target);
        if (ent.IsEnabled<Components::MeshRenderer>() != visible)
            ent.SetEnabled<Components::MeshRenderer>(visible);
    }
}

} // namespace

bool KimodoMotionSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_Mutex);
        if (!g_Entries.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::KimodoMotion>>().Count() != 0u;
}

void KimodoMotionSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;

    std::lock_guard<std::mutex> lock(g_Mutex);
    for (auto& [key, entry] : g_Entries)
    {
        if (key.WorldId == worldId)
            entry.SeenThisFrame = false;
    }

    struct PendingChildDrive
    {
        ECS::EntityHandle Entity;
        Animation::CanonicalHumanoidPose Pose;
        KimodoSkeletonKind Kind;
        bool StripRootHeading;
        float HeadingRadians;
    };
    struct PendingMeshVisibility
    {
        ECS::EntityHandle Entity;
        bool Visible = true;
    };
    std::vector<PendingChildDrive> childDrives;
    std::vector<PendingMeshVisibility> meshVisibilityUpdates;

    world.Query<ECS::Write<Components::KimodoMotion>>().Each(
        [&](ECS::EntityHandle entity, Components::KimodoMotion& comp)
        {
            if (!comp.Enabled || !ECS::Entity(&world, entity).IsEnabled<Components::KimodoMotion>())
                return;

            const EntityKey key{worldId, entity.Bits()};
            RuntimeEntry& entry = g_Entries[key];
            entry.SeenThisFrame = true;

            if (!entry.Initialized || entry.LastRevision != comp.DirtyRevision)
            {
                const KimodoMotionRequest req = BuildKimodoRequestFromComponent(comp);
                if (comp.ModelVersion == KimodoModelVersion::RemotePyTorchServer && !comp.GetEndpointView().empty())
                {
                    KimodoRemoteEndpointConfig cfg;
                    cfg.EndpointUrl = std::string(comp.GetEndpointView());
                    cfg.Enabled = true;
                    cfg.SkeletonKind = comp.SkeletonKind;
                    cfg.Core30Only = comp.Core30Only;
                    RemoteKimodoMotionProvider provider(cfg);
                    provider.GenerateClip(req, entry.Clip, nullptr);
                    entry.UsedRemoteLastBuild = provider.UsedRemoteLastCall();
                }
                else
                {
                    entry.Clip = GenerateKimodoMotion(req);
                    entry.UsedRemoteLastBuild = false;
                }
                entry.LastRevision = comp.DirtyRevision;
                entry.Initialized = true;
            }

            if (comp.Playing && dt > 0.0f)
            {
                const float speed = std::isfinite(comp.PlaybackSpeed) ? comp.PlaybackSpeed : 1.0f;
                comp.PlaybackTime += dt * speed;
                const float dur = std::max(0.1f, entry.Clip.DurationSeconds);
                if (comp.Looping)
                {
                    comp.PlaybackTime = std::fmod(comp.PlaybackTime, dur);
                    if (comp.PlaybackTime < 0.0f) comp.PlaybackTime += dur;
                }
                else
                {
                    comp.PlaybackTime = std::clamp(comp.PlaybackTime, 0.0f, dur);
                }
            }

            Animation::CanonicalHumanoidPose pose;
            KimodoTrajectorySample rootSample;
            if (!SampleKimodoClip(entry.Clip, comp.PlaybackTime, comp.Looping, pose, rootSample))
                return;

            entry.LastPose = pose;
            entry.LastRoot = rootSample;

            const uint32 totalFrames = static_cast<uint32>(entry.Clip.Frames.size());
            const float dur = std::max(1e-4f, entry.Clip.DurationSeconds);
            const uint32 activeFrame = (totalFrames > 1u)
                ? std::min(totalFrames - 1u, static_cast<uint32>(std::round((rootSample.TimeSeconds / dur) * static_cast<float>(totalFrames - 1u))))
                : 0u;

            comp.ActiveRootX = rootSample.RootX;
            comp.ActiveRootY = rootSample.RootY;
            comp.ActiveRootZ = rootSample.RootZ;
            comp.ActiveHeadingDeg = rootSample.HeadingRadians * kRadToDeg;
            comp.ActiveFrameIndex = activeFrame;
            comp.TotalFrameCount = totalFrames;
            comp.ActiveIntent = static_cast<uint8>(entry.Clip.Intent);
            comp.LeftFootLocked = rootSample.LeftFootContact ? 1u : 0u;
            comp.RightFootLocked = rootSample.RightFootContact ? 1u : 0u;
            comp.UsedRemoteInference = entry.UsedRemoteLastBuild ? 1u : 0u;

            // Live SkeletonStore skin-matrix palette update.
            if (const auto* skelRef = world.GetComponent<Components::SkeletonRef>(entity))
            {
                if (skelRef->skeletonId != 0u && skelRef->runtimeId != 0u)
                {
                    auto& store = Engine::Renderer::SkeletonStore::Instance();
                    const Animation::SkeletonData* skel = store.Get(skelRef->skeletonId);
                    Engine::Renderer::SkeletonRuntimeState* runtime = store.GetRuntime(skelRef->runtimeId);
                    if (skel && runtime && skel->BoneCount > 0u)
                    {
                        ApplyCanonicalPoseToSkeletonPose(pose, *skel, comp.SkeletonKind, entry.AnimPose);
                        Animation::EmitSkinMatricesFromAnimationPose(
                            *skel, entry.AnimPose, runtime->CompactSkinMatrices, entry.SkinWorkspace);
                        runtime->ExternalPoseActive = true;
                    }
                }
            }

            if (comp.ApplyRootMotion)
            {
                if (auto* rootXf = world.GetComponentForWrite<Components::Transform>(entity))
                {
                    const Mathematics::Vector3 scale = rootXf->GetScale();
                    const Mathematics::Quaternion heading = Mathematics::Quaternion::FromAxisAngle(
                        Mathematics::Vector3(0.0f, 1.0f, 0.0f), rootSample.HeadingRadians);
                    *rootXf = Components::Transform::FromTRS(
                        Mathematics::WorldPosition::FromVector3(
                            Mathematics::Vector3(rootSample.RootX, rootSample.RootY, rootSample.RootZ)),
                        heading, scale);
                }
            }

            if (comp.DriveChildTransforms)
                childDrives.push_back({entity, pose, comp.SkeletonKind, comp.ApplyRootMotion, rootSample.HeadingRadians});

            if (!entry.MeshVisibilityInitialized || entry.LastShowSkinnedMesh != comp.ShowSkinnedMesh)
            {
                entry.MeshVisibilityInitialized = true;
                entry.LastShowSkinnedMesh = comp.ShowSkinnedMesh;
                meshVisibilityUpdates.push_back({entity, comp.ShowSkinnedMesh});
            }
        });

    for (const PendingChildDrive& drive : childDrives)
        DriveChildBoneTransforms(world, drive.Entity, drive.Pose, drive.Kind,
                                 drive.StripRootHeading, drive.HeadingRadians);

    for (const PendingMeshVisibility& vis : meshVisibilityUpdates)
        ApplySkinnedMeshVisibility(world, vis.Entity, vis.Visible);

    for (auto it = g_Entries.begin(); it != g_Entries.end();)
    {
        if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
            it = g_Entries.erase(it);
        else
            ++it;
    }
}

bool KimodoMotionSystem::GetLastClip(std::uint64_t worldId, ECS::EntityHandle entity, KimodoMotionClip& outClip)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    const auto it = g_Entries.find(EntityKey{worldId, entity.Bits()});
    if (it == g_Entries.end() || !it->second.Initialized)
        return false;
    outClip = it->second.Clip;
    return true;
}

bool KimodoMotionSystem::GetLastPose(std::uint64_t worldId,
                                     ECS::EntityHandle entity,
                                     Animation::CanonicalHumanoidPose& outPose,
                                     KimodoTrajectorySample& outRoot)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    const auto it = g_Entries.find(EntityKey{worldId, entity.Bits()});
    if (it == g_Entries.end() || !it->second.Initialized)
        return false;
    outPose = it->second.LastPose;
    outRoot = it->second.LastRoot;
    return true;
}

void KimodoMotionSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    g_Entries.erase(EntityKey{worldId, entity.Bits()});
}

void KimodoMotionSystem::ClearWorld(std::uint64_t worldId)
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

void KimodoMotionSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    g_Entries.clear();
}

} // namespace GameEngine::KimodoMotion
