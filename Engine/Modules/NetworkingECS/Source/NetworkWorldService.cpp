#include "NetworkingECS/NetworkWorldService.h"

#include "ECS/SystemScheduling.h"
#include "ECS/Systems.h"
#include "ECS/World.h"
#include "NetworkingECS/Systems/NetworkReplicationSystem.h"
#include "Types/FlatMap.h"

#include <cstring>
#include <memory>
#include <mutex>

namespace GameEngine::NetworkingECS
{

namespace
{

std::mutex& RegistryMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

FlatMap<const ECS::World*, Networking::NetworkSession*>& WorldSessions()
{
    static FlatMap<const ECS::World*, Networking::NetworkSession*> s_Map;
    return s_Map;
}

NetworkPieSettings& MutablePieSettings()
{
    static NetworkPieSettings s_Settings{};
    return s_Settings;
}

} // namespace

void NetworkWorldService::RegisterWorldSession(ECS::World& world, Networking::NetworkSession* session)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());
    if (session)
        WorldSessions().InsertOrAssign(&world, session);
    else
        WorldSessions().Erase(&world);
}

void NetworkWorldService::UnregisterWorldSession(ECS::World& world)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());
    WorldSessions().Erase(&world);
}

Networking::NetworkSession* NetworkWorldService::FindSession(const ECS::World& world)
{
    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto* found = WorldSessions().Find(&world);
    return found ? *found : nullptr;
}

bool NetworkWorldService::EnsureNetworkingSystemsRegistered(ECS::SystemManager& systems)
{
    const size_t count = systems.GetSequentialSystemCount();
    for (size_t i = 0; i < count; ++i)
    {
        const char* name = systems.GetSequentialSystemName(i);
        if (name && std::strcmp(name, "NetworkReplication") == 0)
            return false;
    }

    systems.InstallSystem(
        std::make_unique<NetworkReplicationSystem>(),
        ECS::SystemManager::kAppendSystem,
        NetworkReplicationSystem::Cadence,
        NetworkReplicationSystem::Time,
        NetworkReplicationSystem::RunsIn);
    return true;
}

NetworkPieSettings& NetworkWorldService::GetPieSettings()
{
    return MutablePieSettings();
}

void NetworkWorldService::SetPieSettings(const NetworkPieSettings& settings)
{
    MutablePieSettings() = settings;
}

void AddNetworkingSystemsToSchedule(ECS::SystemScheduleBuilder& schedule)
{
    using namespace ECS;
    schedule.Add<NetworkReplicationSystem>(
        "NetworkReplication",
        SystemPhase::Extraction,
        10,
        {OptionalDependency("PhysicsWriteback")});
}

} // namespace GameEngine::NetworkingECS
