#include "SmartObject/AiSmartObjectStore.h"

#include "Types/FlatMap.h"

#include <memory>
#include <mutex>

namespace GameEngine::AIECS
{
namespace
{

struct WorldRegistries
{
    std::mutex Mutex;
    FlatMap<uint64, std::unique_ptr<AI::SmartObjectRegistry>> Registries;
};

WorldRegistries& GetWorldRegistries()
{
    static WorldRegistries registries;
    return registries;
}

} // namespace

AI::SmartObjectRegistry* AiSmartObjectStore::FindForWorld(uint64 worldId)
{
    WorldRegistries& worlds = GetWorldRegistries();
    std::lock_guard<std::mutex> lock(worlds.Mutex);
    std::unique_ptr<AI::SmartObjectRegistry>* found = worlds.Registries.Find(worldId);
    return (found != nullptr) ? found->get() : nullptr;
}

AI::SmartObjectRegistry& AiSmartObjectStore::FindOrMakeForWorld(uint64 worldId)
{
    WorldRegistries& worlds = GetWorldRegistries();
    std::lock_guard<std::mutex> lock(worlds.Mutex);
    std::unique_ptr<AI::SmartObjectRegistry>* found = worlds.Registries.Find(worldId);
    if (found == nullptr)
        found = &worlds.Registries.InsertOrAssign(worldId, std::make_unique<AI::SmartObjectRegistry>());
    return **found;
}

void AiSmartObjectStore::UnregisterOwnerInWorld(uint64 worldId,
                                                ECS::EntityHandle entity,
                                                uint64 runtimeObjectId,
                                                uint64 registeredWorldId)
{
    if (registeredWorldId != worldId || runtimeObjectId == AI::kInvalidSmartObjectId)
        return;

    WorldRegistries& worlds = GetWorldRegistries();
    std::lock_guard<std::mutex> lock(worlds.Mutex);
    std::unique_ptr<AI::SmartObjectRegistry>* found = worlds.Registries.Find(worldId);
    if (found == nullptr)
        return;

    AI::SmartObjectRegistry& registry = **found;
    registry.UnregisterByOwner(entity.Bits());
    if (registry.GetObjectCount() == 0u)
        worlds.Registries.Erase(worldId);
}

void AiSmartObjectStore::ReleaseActorInWorld(uint64 worldId, ECS::EntityHandle entity)
{
    if (!entity.IsValid())
        return;

    WorldRegistries& worlds = GetWorldRegistries();
    std::lock_guard<std::mutex> lock(worlds.Mutex);
    std::unique_ptr<AI::SmartObjectRegistry>* found = worlds.Registries.Find(worldId);
    if (found == nullptr)
        return;
    (*found)->ReleaseAllByActor(entity.Bits());
}

void AiSmartObjectStore::PruneIfEmpty(uint64 worldId)
{
    WorldRegistries& worlds = GetWorldRegistries();
    std::lock_guard<std::mutex> lock(worlds.Mutex);
    std::unique_ptr<AI::SmartObjectRegistry>* found = worlds.Registries.Find(worldId);
    if (found != nullptr && (*found)->GetObjectCount() == 0u)
        worlds.Registries.Erase(worldId);
}

} // namespace GameEngine::AIECS
