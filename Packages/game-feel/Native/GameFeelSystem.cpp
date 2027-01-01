#include "GameFeelSystem.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/SimulationClock.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "GameFeelComponent.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace GameEngine::GameFeel
{
namespace
{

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

struct EntityRuntimeState
{
    ImpactJuiceController Controller;
    GameFeelSettings LastSettings;
    GameFeelOutput LastOutput;
    Mathematics::Vector3 RestScale{1.0f, 1.0f, 1.0f};
    bool SettingsInitialized = false;
    bool HasRestScale = false;
    bool TransformModified = false;
    bool Enabled = true;
};

struct RuntimeStore
{
    std::mutex Mutex;
    std::unordered_map<EntityKey, EntityRuntimeState, EntityKeyHash> Entities;
};

RuntimeStore& GetStore()
{
    static RuntimeStore s_Store;
    return s_Store;
}

} // namespace

bool GameFeelSystem::HasScheduledWork(ECS::World& world)
{
    return world.Query<ECS::Read<Components::GameFeel>>().Count() != 0u;
}

void GameFeelSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    auto& store = GetStore();

    world.Query<ECS::Read<Components::GameFeel>>().Each(
        [&](ECS::EntityHandle entity, const Components::GameFeel& comp)
        {
            const EntityKey key{worldId, entity.Bits()};
            const GameFeelSettings settings = ToSettings(comp);
            auto* transform = world.GetComponentForWrite<Components::Transform>(entity);

            Mathematics::Vector3 targetScale{1.0f, 1.0f, 1.0f};
            bool applyScale = false;
            bool restoreScale = false;
            Mathematics::Vector3 restScale{1.0f, 1.0f, 1.0f};

            {
                std::lock_guard<std::mutex> lock(store.Mutex);
                EntityRuntimeState& state = store.Entities[key];
                if (!state.SettingsInitialized || !(settings == state.LastSettings))
                {
                    state.Controller.ApplySettings(settings);
                    state.LastSettings = settings;
                    state.SettingsInitialized = true;
                }

                state.Enabled = comp.Enabled;
                if (!comp.Enabled)
                {
                    if (transform && state.HasRestScale && state.TransformModified)
                    {
                        restScale = state.RestScale;
                        restoreScale = true;
                        state.TransformModified = false;
                    }
                    state.LastOutput = state.Controller.Evaluate();
                    state.LastOutput.TimeScale = 1.0f;
                    state.LastOutput.HitstopActive = false;
                }
                else
                {
                    if (transform && !state.HasRestScale)
                    {
                        state.RestScale = transform->GetScale();
                        state.HasRestScale = true;
                    }

                    state.LastOutput = state.Controller.Tick(deltaTime);

                    if (transform && state.HasRestScale)
                    {
                        targetScale = Mathematics::Vector3(
                            state.RestScale.x * state.LastOutput.VisualScale.x,
                            state.RestScale.y * state.LastOutput.VisualScale.y,
                            state.RestScale.z * state.LastOutput.VisualScale.z);
                        applyScale = true;
                        state.TransformModified = true;
                    }
                }
            }

            if (transform && restoreScale)
            {
                *transform = Components::Transform::FromTRS(
                    transform->Position, transform->GetRotation(), restScale);
            }
            else if (transform && applyScale)
            {
                *transform = Components::Transform::FromTRS(
                    transform->Position, transform->GetRotation(), targetScale);
            }
        });
    if (!m_Trial.expired())
        ObserveTrial(world, deltaTime);
}

bool GameFeelSystem::StartTrial(const std::shared_ptr<ImpactTrial>& trial)
{
    if (!trial || !m_Trial.expired() || trial->Started || trial->Complete || trial->Interrupted)
        return false;
    m_Trial = trial;
    return true;
}

void GameFeelSystem::ObserveTrial(ECS::World& world, float32 deltaTime)
{
    const auto trial = m_Trial.lock();
    if (!trial)
        return;
    const auto* comp = world.GetEntityHandleRun() == trial->Run &&
                       world.GetLifecycleResetGeneration() == trial->Generation && world.IsValid(trial->Entity)
        ? world.GetComponent<Components::GameFeel>(trial->Entity) : nullptr;
    auto output = GetLastOutput(world, trial->Entity);
    if (!comp || !comp->Enabled || !output || comp->HitstopMs != trial->RequestedMs || !(deltaTime > 0) ||
        (trial->Started && (deltaTime != trial->StepSeconds || comp->HitstopRecoveryMs != trial->RecoveryMs)))
    {
        trial->Interrupted = true;
        m_Trial.reset();
        return;
    }
    const auto tick = world.GetSimulationClock().GetTick();
    if (!trial->Started)
    {
        if (output->HitstopActive)
        {
            trial->Interrupted = true;
            m_Trial.reset();
            return;
        }
        trial->StartTick = tick;
        trial->Started = true;
        trial->StepSeconds = deltaTime;
        trial->RecoveryMs = comp->HitstopRecoveryMs;
        TriggerImpact(world, trial->Entity);
        output = GetLastOutput(world, trial->Entity);
        trial->ObservedMs = output->FreezeRemainingSeconds * 1000;
    }
    else
    {
        ++trial->Ticks;
        trial->PeakDeformation = std::max(trial->PeakDeformation, std::abs(output->VisualScale.y - 1.0f));
    }
    trial->MinimumScale = std::min(trial->MinimumScale, output->TimeScale);
    // The sample at the beginning of a tick determines that tick's effective dt.
    if (output->FreezeRemainingSeconds > 0)
        ++trial->FrozenTicks;
    if (!output->HitstopActive)
    {
        trial->EndTick = tick;
        trial->Complete = true;
        m_Trial.reset();
    }
}

void GameFeelSystem::TriggerImpact(std::uint64_t worldId,
                                   std::uint64_t entityBits,
                                   float strength,
                                   const Mathematics::Vector3& direction,
                                   float hitstopScale)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityRuntimeState& state = store.Entities[EntityKey{worldId, entityBits}];
    state.Controller.TriggerImpact(strength, direction, hitstopScale);
    state.LastOutput = state.Controller.Evaluate();
}

void GameFeelSystem::TriggerHeavyCrit(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityRuntimeState& state = store.Entities[EntityKey{worldId, entityBits}];
    state.Controller.TriggerHeavyCrit();
    state.LastOutput = state.Controller.Evaluate();
}

float GameFeelSystem::GetActiveTimeScale(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end() || !it->second.Enabled)
        return 1.0f;
    return it->second.Controller.GetHitstop().GetTimeScale();
}

std::optional<GameFeelOutput> GameFeelSystem::GetLastOutput(std::uint64_t worldId,
                                                            std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return std::nullopt;
    return it->second.LastOutput;
}

void GameFeelSystem::ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.erase(EntityKey{worldId, entityBits});
}

void GameFeelSystem::ReleaseAll()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.clear();
}

void GameFeelSystem::TriggerImpact(const ECS::World& world,
                                   ECS::EntityHandle entity,
                                   float strength,
                                   const Mathematics::Vector3& direction,
                                   float hitstopScale)
{
    TriggerImpact(world.GetWorldId(), entity.Bits(), strength, direction, hitstopScale);
}

void GameFeelSystem::TriggerHeavyCrit(const ECS::World& world, ECS::EntityHandle entity)
{
    TriggerHeavyCrit(world.GetWorldId(), entity.Bits());
}

float GameFeelSystem::GetActiveTimeScale(const ECS::World& world, ECS::EntityHandle entity)
{
    return GetActiveTimeScale(world.GetWorldId(), entity.Bits());
}

std::optional<GameFeelOutput> GameFeelSystem::GetLastOutput(const ECS::World& world,
                                                            ECS::EntityHandle entity)
{
    return GetLastOutput(world.GetWorldId(), entity.Bits());
}

void GameFeelSystem::ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity)
{
    ReleaseEntity(world.GetWorldId(), entity.Bits());
}

} // namespace GameEngine::GameFeel
