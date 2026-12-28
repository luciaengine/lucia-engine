#include "AIECS/Systems/AiSmartObjectSystem.h"

#include "AIECS/Components/AiSmartObjectComponent.h"
#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"
#include "SmartObject/AiSmartObjectStore.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::AIECS
{
namespace
{

Mathematics::Quaternion RotationFromBasis(const Mathematics::Matrix3x3& basis)
{
    const glm::mat3& m = basis.GetGLM();
    const float32 l0 = glm::dot(m[0], m[0]);
    const float32 l1 = glm::dot(m[1], m[1]);
    const float32 l2 = glm::dot(m[2], m[2]);
    if (l0 <= 1.0e-12f || l1 <= 1.0e-12f || l2 <= 1.0e-12f)
        return Mathematics::Quaternion::Identity();
    const glm::mat3 ortho(m[0] * (1.0f / std::sqrt(l0)),
                          m[1] * (1.0f / std::sqrt(l1)),
                          m[2] * (1.0f / std::sqrt(l2)));
    return Mathematics::Quaternion(glm::quat_cast(ortho)).Normalized();
}

void BuildSlotDefs(const Components::AiSmartObjectComponent& component,
                   std::vector<AI::SmartObjectSlotDef>& outSlots,
                   std::vector<AI::SmartObjectTag>& outObjectTags)
{
    outSlots.clear();
    outObjectTags.clear();

    const uint32 slotCount = std::min<uint32>(component.SlotCount, Components::AiSmartObjectComponent::kMaxSlots);
    outSlots.reserve(slotCount);
    for (uint32 i = 0u; i < slotCount; ++i)
    {
        const Components::AiSmartObjectSlotConfig& cfg = component.Slots[i];
        AI::SmartObjectSlotDef def;
        def.SlotType = cfg.SlotType;
        def.LocalOffset = cfg.LocalOffset;
        def.LocalFacing = cfg.LocalFacing;
        const uint32 tagCount = std::min<uint32>(cfg.TagCount, Components::AiSmartObjectSlotConfig::kMaxTags);
        for (uint32 t = 0u; t < tagCount; ++t)
        {
            if (cfg.InteractionTags[t] != 0u)
                def.InteractionTags.push_back(cfg.InteractionTags[t]);
        }
        def.EntryCooldownSeconds = cfg.EntryCooldownSeconds;
        def.ReservationTimeoutSeconds = cfg.ReservationTimeoutSeconds;
        def.MaxUseDurationSeconds = cfg.MaxUseDurationSeconds;
        def.Priority = cfg.Priority;
        outSlots.push_back(std::move(def));
    }

    const uint32 objTagCount =
        std::min<uint32>(component.ObjectTagCount, Components::AiSmartObjectComponent::kMaxObjectTags);
    for (uint32 t = 0u; t < objTagCount; ++t)
    {
        if (component.ObjectTags[t] != 0u)
            outObjectTags.push_back(component.ObjectTags[t]);
    }
}

} // namespace

AI::SmartObjectRegistry* AiSmartObjectSystem::FindRegistry(const ECS::World& world)
{
    return AiSmartObjectStore::FindForWorld(world.GetWorldId());
}

AI::SmartObjectRegistry& AiSmartObjectSystem::GetOrCreateRegistry(ECS::World& world)
{
    return AiSmartObjectStore::FindOrMakeForWorld(world.GetWorldId());
}

bool AiSmartObjectSystem::ClaimBestSlot(ECS::World& world,
                                        ECS::EntityHandle actor,
                                        const Mathematics::Vector3& position,
                                        float32 maxRadius,
                                        std::span<const AI::SmartObjectTag> requiredTags,
                                        uint32 requiredSlotType,
                                        AI::SmartObjectSlotMatch& outMatch)
{
    outMatch = {};
    if (!actor.IsValid())
        return false;
    AI::SmartObjectRegistry* registry = AiSmartObjectStore::FindForWorld(world.GetWorldId());
    if (registry == nullptr)
        return false;

    std::vector<AI::SmartObjectTag> actorTags;
    if (const auto* agent = world.GetComponent<Components::AiSmartObjectAgentComponent>(actor))
    {
        const uint32 count = std::min<uint32>(agent->TagCount, Components::AiSmartObjectAgentComponent::kMaxActorTags);
        actorTags.reserve(count);
        for (uint32 i = 0u; i < count; ++i)
        {
            if (agent->ActorTags[i] != 0u)
                actorTags.push_back(agent->ActorTags[i]);
        }
    }

    AI::SmartObjectQuery query;
    query.Position = position;
    query.MaxRadius = maxRadius;
    query.ActorTags = actorTags;
    query.RequiredTags = requiredTags;
    query.RequiredSlotType = requiredSlotType;
    query.RequireFree = true;

    if (!registry->ClaimBestSlot(query, actor.Bits(), outMatch))
        return false;

    if (auto* agent = world.GetComponentForWrite<Components::AiSmartObjectAgentComponent>(actor))
    {
        if (agent->ClaimedSlot.IsValid() && agent->ClaimedSlot != outMatch.Handle)
            registry->ReleaseSlot(agent->ClaimedSlot, actor.Bits());
        agent->ClaimedSlot = outMatch.Handle;
        agent->UsingSlot = false;
    }
    return true;
}

bool AiSmartObjectSystem::BeginUse(ECS::World& world, ECS::EntityHandle actor, AI::SmartObjectSlotHandle handle)
{
    AI::SmartObjectRegistry* registry = AiSmartObjectStore::FindForWorld(world.GetWorldId());
    if (registry == nullptr || !registry->BeginUse(handle, actor.Bits()))
        return false;
    if (auto* agent = world.GetComponentForWrite<Components::AiSmartObjectAgentComponent>(actor))
    {
        if (agent->ClaimedSlot == handle)
            agent->UsingSlot = true;
    }
    return true;
}

bool AiSmartObjectSystem::ReleaseSlot(ECS::World& world, ECS::EntityHandle actor, AI::SmartObjectSlotHandle handle)
{
    AI::SmartObjectRegistry* registry = AiSmartObjectStore::FindForWorld(world.GetWorldId());
    if (registry == nullptr || !registry->ReleaseSlot(handle, actor.Bits()))
        return false;
    if (auto* agent = world.GetComponentForWrite<Components::AiSmartObjectAgentComponent>(actor))
    {
        if (agent->ClaimedSlot == handle)
        {
            agent->ClaimedSlot = {};
            agent->UsingSlot = false;
        }
    }
    return true;
}

uint32 AiSmartObjectSystem::ReleaseAllForActor(ECS::World& world, ECS::EntityHandle actor)
{
    AI::SmartObjectRegistry* registry = AiSmartObjectStore::FindForWorld(world.GetWorldId());
    const uint32 released = (registry != nullptr) ? registry->ReleaseAllByActor(actor.Bits()) : 0u;
    if (auto* agent = world.GetComponentForWrite<Components::AiSmartObjectAgentComponent>(actor))
    {
        agent->ClaimedSlot = {};
        agent->UsingSlot = false;
    }
    return released;
}

void AiSmartObjectSystem::Update(ECS::World& world, float32 deltaTime)
{
    m_ObjectEntities.clear();
    m_AgentEntities.clear();

    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::AiSmartObjectComponent>>().Each(
        [this](ECS::EntityHandle entity,
               const Components::WorldTransform&,
               const Components::AiSmartObjectComponent&) { m_ObjectEntities.push_back(entity); });

    const uint64 worldId = world.GetWorldId();
    if (!m_ObjectEntities.empty())
    {
        std::sort(m_ObjectEntities.begin(), m_ObjectEntities.end());
        AI::SmartObjectRegistry& registry = AiSmartObjectStore::FindOrMakeForWorld(worldId);
        const Mathematics::WorldPosition origin;
        std::vector<AI::SmartObjectSlotDef> slotDefs;
        std::vector<AI::SmartObjectTag> objectTags;

        for (ECS::EntityHandle entity : m_ObjectEntities)
        {
            const auto* transform = world.GetComponent<Components::WorldTransform>(entity);
            auto* comp = world.GetComponentForWrite<Components::AiSmartObjectComponent>(entity);
            if (transform == nullptr || comp == nullptr)
                continue;

            if (!comp->Enabled)
            {
                if (comp->RuntimeObjectId != AI::kInvalidSmartObjectId && comp->RegisteredWorldId == worldId)
                    registry.UnregisterByOwner(entity.Bits());
                comp->RuntimeObjectId = AI::kInvalidSmartObjectId;
                comp->RegisteredWorldId = 0u;
                continue;
            }

            const Mathematics::Vector3 pos = transform->Position - origin;
            const Mathematics::Quaternion rot = RotationFromBasis(transform->Basis);
            const bool alreadyRegistered = comp->RuntimeObjectId != AI::kInvalidSmartObjectId &&
                                           comp->RegisteredWorldId == worldId &&
                                           registry.IsObjectRegistered(comp->RuntimeObjectId);
            if (!alreadyRegistered)
            {
                BuildSlotDefs(*comp, slotDefs, objectTags);
                comp->RuntimeObjectId = registry.RegisterObject(entity.Bits(), pos, rot, slotDefs, objectTags);
                comp->RegisteredWorldId = worldId;
            }
            else
            {
                registry.UpdateObjectTransform(comp->RuntimeObjectId, pos, rot);
            }
        }
    }

    AI::SmartObjectRegistry* registry = AiSmartObjectStore::FindForWorld(worldId);
    if (registry == nullptr)
        return;

    registry->Update(deltaTime);

    world.Query<ECS::Read<Components::AiSmartObjectAgentComponent>>().Each(
        [this](ECS::EntityHandle entity, const Components::AiSmartObjectAgentComponent& agent) {
            if (agent.ClaimedSlot.IsValid())
                m_AgentEntities.push_back(entity);
        });

    for (ECS::EntityHandle actor : m_AgentEntities)
    {
        auto* agent = world.GetComponentForWrite<Components::AiSmartObjectAgentComponent>(actor);
        if (agent == nullptr || !agent->ClaimedSlot.IsValid())
            continue;
        AI::SmartObjectSlotStatus status;
        const bool alive = registry->GetSlotStatus(agent->ClaimedSlot, status);
        const bool owned = alive &&
                           (status.State == AI::SmartObjectSlotState::Reserved ||
                            status.State == AI::SmartObjectSlotState::Occupied) &&
                           status.ClaimedByActorId == actor.Bits() &&
                           status.Generation == agent->ClaimedSlot.Generation;
        if (!owned)
        {
            agent->ClaimedSlot = {};
            agent->UsingSlot = false;
        }
    }

    AiSmartObjectStore::PruneIfEmpty(worldId);
}

} // namespace GameEngine::AIECS
