#pragma once

#include "ECS/Systems.h"
#include "Types/FlatSet.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::Networking
{
class NetworkSession;
}

namespace GameEngine::NetworkingECS
{

// Authoritative Host -> Client ECS replication system operating on NetIdentity,
// ReplicatedTransform, ReplicatedState, and Components::Transform during Play.
class NetworkReplicationSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Gameplay;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "NetworkReplication"; }
    bool RequiresExclusiveUpdate() const override { return true; }

  private:
    void StepHost(ECS::World& world, Networking::NetworkSession& session);
    void StepClient(ECS::World& world, Networking::NetworkSession& session, float32 deltaTime);

    FlatSet<uint64> m_HostTrackedNetIds;
    FlatSet<uint64> m_ClientSpawnedNetIds;
};

} // namespace GameEngine::NetworkingECS
