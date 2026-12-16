#include "NetworkingECS/Systems/RegisterNetworkingSystems.h"

#include "ECS/SystemScheduling.h"
#include "ECS/Systems.h"
#include "NetworkingECS/Systems/NetworkReplicationSystem.h"

#include <cstring>
#include <memory>

namespace GameEngine::NetworkingECS
{

void AddNetworkingSystemsToSchedule(ECS::SystemScheduleBuilder& schedule)
{
    using namespace ECS;
    schedule.Add<NetworkReplicationSystem>(
        "NetworkReplication",
        SystemPhase::Extraction,
        10,
        {OptionalDependency("PhysicsWriteback")});
}

bool RegisterNetworkingSystems(ECS::SystemManager& systems)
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

} // namespace GameEngine::NetworkingECS
