#pragma once

#include "Networking/NetworkSession.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::ECS
{
class SystemManager;
class SystemScheduleBuilder;
class World;
}

namespace GameEngine::NetworkingECS
{

// Editor Play-In-Editor multiplayer configuration controlled from the Play button dropdown.
struct NetworkPieSettings
{
    bool Enabled = false;
    uint32 ClientCount = 1u;
    Networking::NetConditionerPreset Conditioner = Networking::NetConditionerPreset::None;
    uint16 BasePort = 27900u;
};

// Registry associating ECS worlds with active Networking::NetworkSession instances
// and storing editor multiplayer PIE settings without modifying Engine.cpp.
class NetworkWorldService
{
  public:
    static void RegisterWorldSession(ECS::World& world, Networking::NetworkSession* session);
    static void UnregisterWorldSession(ECS::World& world);
    static Networking::NetworkSession* FindSession(const ECS::World& world);

    // Ensures NetworkReplicationSystem is installed on `systems` once.
    static bool EnsureNetworkingSystemsRegistered(ECS::SystemManager& systems);

    static NetworkPieSettings& GetPieSettings();
    static void SetPieSettings(const NetworkPieSettings& settings);
};

// Registers networking ECS systems into a world-level execution schedule.
void AddNetworkingSystemsToSchedule(ECS::SystemScheduleBuilder& schedule);

} // namespace GameEngine::NetworkingECS
