#pragma once

#include "Networking/PhysicsRollback.h"
#include "Physics/PhysicsTypes.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <span>

namespace GameEngine::Physics
{
class PhysicsWorld;
}

namespace GameEngine::NetworkingECS
{

struct RollbackBodyBinding
{
    uint64 NetId = 0ull;
    Physics::BodyHandle Body{};
};

struct RollbackReconcileResult
{
    bool Corrected = false;
    uint32 ResimulatedTicks = 0u;
    float32 MaxPositionError = 0.0f;
};

// Backend-agnostic physics snapshot capture, restore, and rollback resimulation bridge
// compatible with both Jolt and Box3D PhysicsWorld backends.
class NetworkPhysicsRollbackBridge
{
  public:
    explicit NetworkPhysicsRollbackBridge(uint32 maxHistoryFrames = 128u);

    Networking::PhysicsWorldSnapshot CaptureSnapshot(const Physics::PhysicsWorld& physicsWorld, uint32 tick,
                                                     std::span<const RollbackBodyBinding> bodies);

    bool ApplySnapshot(Physics::PhysicsWorld& physicsWorld, const Networking::PhysicsWorldSnapshot& snapshot,
                       std::span<const RollbackBodyBinding> bodies) const;

    RollbackReconcileResult ReconcileAndResimulate(
        Physics::PhysicsWorld& physicsWorld,
        const Networking::PhysicsWorldSnapshot& authoritativeSnapshot,
        uint32 currentTick,
        float32 fixedDeltaSeconds,
        float32 positionErrorThreshold,
        std::span<const RollbackBodyBinding> bodies,
        const std::function<void(uint32 tick, float32 dt)>& onBeforeStep = {});

    const Networking::PhysicsSnapshotBuffer& History() const { return m_History; }
    Networking::PhysicsSnapshotBuffer& History() { return m_History; }
    void ClearHistory() { m_History.Clear(); }

  private:
    Networking::PhysicsSnapshotBuffer m_History;
};

} // namespace GameEngine::NetworkingECS
