#pragma once

namespace GameEngine::ECS
{
class SystemManager;
class SystemScheduleBuilder;
}

namespace GameEngine::NetworkingECS
{

// Registers networking ECS systems into a world-level execution schedule.
void AddNetworkingSystemsToSchedule(ECS::SystemScheduleBuilder& schedule);

// Idempotently installs NetworkReplicationSystem onto an existing SystemManager.
bool RegisterNetworkingSystems(ECS::SystemManager& systems);

} // namespace GameEngine::NetworkingECS
