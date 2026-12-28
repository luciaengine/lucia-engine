#pragma once

#include "AI/SmartObjectRegistry.h"
#include "ECS/ECS.h"
#include "Types/Types.h"

namespace GameEngine::AIECS
{

/// Per-world AI::SmartObjectRegistry lifetime container, mirroring AiGroupStore.
/// Ensures deterministic cleanup when smart object or actor entities are removed from a world.
class AiSmartObjectStore
{
public:
    AiSmartObjectStore() = default;
    AiSmartObjectStore(const AiSmartObjectStore&) = delete;
    AiSmartObjectStore& operator=(const AiSmartObjectStore&) = delete;

    static AI::SmartObjectRegistry* FindForWorld(uint64 worldId);
    static AI::SmartObjectRegistry& FindOrMakeForWorld(uint64 worldId);

    /// Called by RegisterOnRemove<Components::AiSmartObjectComponent>.
    static void UnregisterOwnerInWorld(uint64 worldId,
                                       ECS::EntityHandle entity,
                                       uint64 runtimeObjectId,
                                       uint64 registeredWorldId);

    /// Called by RegisterOnRemove<Components::AiSmartObjectAgentComponent>.
    static void ReleaseActorInWorld(uint64 worldId, ECS::EntityHandle entity);

    /// Drops the registry for `worldId` when it holds no registered objects.
    static void PruneIfEmpty(uint64 worldId);
};

} // namespace GameEngine::AIECS
