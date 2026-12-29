#include "CutsceneSequencerSystem.h"

#include "Components/Transform.h"
#include "CutscenePlayerComponent.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;

struct EntityKey
{
    std::uint64_t WorldId = 0;
    std::uint64_t EntityBits = 0;

    bool operator==(const EntityKey& other) const = default;
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& k) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
        h = Hashing::HashCombine(h, k.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct EntityCutsceneState
{
    CutsceneSequencer Sequencer;
    std::vector<CueDefinition> Cues;
    Mathematics::WorldPosition BasePosition;
    Mathematics::Quaternion BaseRotation{};
    Mathematics::Vector3 BaseScale{1.0f, 1.0f, 1.0f};
    std::uint64_t CapturedTargetBits = 0;
    bool HasBasePose = false;
    bool WasPlaying = false;
};

struct RuntimeStore
{
    std::mutex Mutex;
    std::unordered_map<EntityKey, EntityCutsceneState, EntityKeyHash> Entities;
};

RuntimeStore& GetStore()
{
    static RuntimeStore s_Store;
    return s_Store;
}

} // namespace

bool CutsceneSequencerSystem::HasScheduledWork(ECS::World& world)
{
    return world.Query<ECS::Read<Components::CutscenePlayer>>().Count() != 0u;
}

void CutsceneSequencerSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float safeDt = (std::isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    auto& store = GetStore();

    world.Query<ECS::Write<Components::CutscenePlayer>>().Each(
        [&](ECS::EntityHandle entity, Components::CutscenePlayer& player)
        {
            const EntityKey key{worldId, entity.Bits()};
            ECS::EntityHandle target = entity;
            if (player.TargetEntityBits != 0)
            {
                const ECS::EntityHandle candidate = ECS::EntityHandle::FromBits(player.TargetEntityBits);
                if (world.IsValid(candidate))
                    target = candidate;
            }
            auto* transform = world.GetComponentForWrite<Components::Transform>(target);

            bool applyPose = false;
            Mathematics::WorldPosition targetPos;
            Mathematics::Quaternion targetRot;
            Mathematics::Vector3 targetScale{1.0f, 1.0f, 1.0f};

            {
                std::lock_guard<std::mutex> lock(store.Mutex);
                EntityCutsceneState& state = store.Entities[key];

                if (!player.Playing)
                {
                    if (state.WasPlaying)
                    {
                        state.Sequencer.Interrupt();
                        state.WasPlaying = false;
                    }
                    return;
                }

                const float rate = (std::isfinite(player.PlaybackRate) && player.PlaybackRate > 0.0f)
                    ? player.PlaybackRate
                    : 0.0f;
                const float scaledDt = safeDt * rate;

                if (!state.WasPlaying)
                {
                    if (transform && (!state.HasBasePose || state.CapturedTargetBits != target.Bits()))
                    {
                        state.BasePosition = transform->Position;
                        state.BaseRotation = transform->GetRotation();
                        state.BaseScale = transform->GetScale();
                        state.CapturedTargetBits = target.Bits();
                        state.HasBasePose = true;
                    }
                    if (!state.Cues.empty())
                        (void)state.Sequencer.BeginLine(state.Cues);
                    state.WasPlaying = true;
                }

                player.CurrentTimeSec += scaledDt;
                const float duration = (std::isfinite(player.DurationSec) && player.DurationSec > 0.0f)
                    ? player.DurationSec
                    : 0.0f;
                if (duration > 0.0f && player.CurrentTimeSec >= duration)
                {
                    if (player.Looping)
                    {
                        player.CurrentTimeSec = std::fmod(player.CurrentTimeSec, duration);
                        if (!state.Cues.empty())
                            (void)state.Sequencer.BeginLine(state.Cues);
                    }
                    else
                    {
                        player.CurrentTimeSec = duration;
                        player.Playing = false;
                        state.WasPlaying = false;
                    }
                }

                state.Sequencer.Step(scaledDt);

                if (transform && state.HasBasePose && duration > 0.0f)
                {
                    const float u = std::clamp(player.CurrentTimeSec / duration, 0.0f, 1.0f);
                    const float angle = u * kTwoPi;
                    const Mathematics::Vector3 dollyOffset(
                        std::sin(angle) * 0.5f,
                        (1.0f - std::cos(angle)) * 0.1f,
                        0.0f);
                    const Mathematics::Quaternion yawDelta = Mathematics::Quaternion::FromAxisAngle(
                        Mathematics::Vector3(0.0f, 1.0f, 0.0f),
                        std::sin(angle) * 0.15f);

                    targetPos = state.BasePosition + dollyOffset;
                    targetRot = state.BaseRotation * yawDelta;
                    targetScale = state.BaseScale;
                    applyPose = true;
                }
            }

            if (transform && applyPose)
                *transform = Components::Transform::FromTRS(targetPos, targetRot, targetScale);
        });
}

void CutsceneSequencerSystem::SetCues(std::uint64_t worldId,
                                      std::uint64_t entityBits,
                                      std::vector<CueDefinition> cues)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities[EntityKey{worldId, entityBits}].Cues = std::move(cues);
}

void CutsceneSequencerSystem::PostMessage(std::uint64_t worldId,
                                          std::uint64_t entityBits,
                                          std::string_view message)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it != store.Entities.end())
        it->second.Sequencer.PostMessage(message);
}

void CutsceneSequencerSystem::SkipLine(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it != store.Entities.end())
        it->second.Sequencer.SkipLine();
}

std::size_t CutsceneSequencerSystem::GetLiveCueCount(std::uint64_t worldId,
                                                     std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    return it != store.Entities.end() ? it->second.Sequencer.GetLiveCueCount() : 0u;
}

std::size_t CutsceneSequencerSystem::GetCompletedCueCount(std::uint64_t worldId,
                                                          std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    return it != store.Entities.end() ? it->second.Sequencer.GetCompletedCount() : 0u;
}

void CutsceneSequencerSystem::ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it != store.Entities.end())
    {
        it->second.Sequencer.Reset();
        store.Entities.erase(it);
    }
}

void CutsceneSequencerSystem::ReleaseAll()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    for (auto& [key, state] : store.Entities)
        state.Sequencer.Reset();
    store.Entities.clear();
}

void CutsceneSequencerSystem::SetCues(const ECS::World& world,
                                      ECS::EntityHandle entity,
                                      std::vector<CueDefinition> cues)
{
    SetCues(world.GetWorldId(), entity.Bits(), std::move(cues));
}

void CutsceneSequencerSystem::PostMessage(const ECS::World& world,
                                          ECS::EntityHandle entity,
                                          std::string_view message)
{
    PostMessage(world.GetWorldId(), entity.Bits(), message);
}

std::size_t CutsceneSequencerSystem::GetLiveCueCount(const ECS::World& world,
                                                     ECS::EntityHandle entity)
{
    return GetLiveCueCount(world.GetWorldId(), entity.Bits());
}

std::size_t CutsceneSequencerSystem::GetCompletedCueCount(const ECS::World& world,
                                                          ECS::EntityHandle entity)
{
    return GetCompletedCueCount(world.GetWorldId(), entity.Bits());
}

void CutsceneSequencerSystem::ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity)
{
    ReleaseEntity(world.GetWorldId(), entity.Bits());
}

} // namespace GameEngine::DialogueAndCutscenes
