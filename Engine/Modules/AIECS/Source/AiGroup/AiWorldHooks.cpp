#include "AIECS/AiGroupKnowledge.h"

#include "AIECS/Components/AiGroup.h"
#include "AIECS/Components/AiSmartObjectComponent.h"
#include "AiGroup/AiGroupStore.h"
#include "ECS/Entity.h"
#include "SmartObject/AiSmartObjectStore.h"

namespace GameEngine::AIECS
{

namespace
{

// A hook runs under the lock of the world, so it reads only the world id and the component.
void ReleaseGroupKnowledge(const ECS::World& world, ECS::EntityHandle entity, Components::AiGroup& group)
{
    AiGroupStore::ReleaseInWorld(world.GetWorldId(), entity, group.Knowledge);
}

void UnregisterSmartObject(const ECS::World& world,
                           ECS::EntityHandle entity,
                           Components::AiSmartObjectComponent& smartObject)
{
    AiSmartObjectStore::UnregisterOwnerInWorld(world.GetWorldId(), entity, smartObject.RuntimeObjectId,
                                               smartObject.RegisteredWorldId);
}

void ReleaseSmartObjectActor(const ECS::World& world,
                             ECS::EntityHandle entity,
                             Components::AiSmartObjectAgentComponent&)
{
    AiSmartObjectStore::ReleaseActorInWorld(world.GetWorldId(), entity);
}

} // namespace

void RegisterAiWorldHooks(ECS::World& world)
{
    world.RegisterOnRemove<Components::AiGroup>(&ReleaseGroupKnowledge);
    world.RegisterOnRemove<Components::AiSmartObjectComponent>(&UnregisterSmartObject);
    world.RegisterOnRemove<Components::AiSmartObjectAgentComponent>(&ReleaseSmartObjectActor);
}

} // namespace GameEngine::AIECS
