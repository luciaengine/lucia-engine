#include "NetworkingECS/NetworkPhysicsRollbackBridge.h"

#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::NetworkingECS
{

namespace
{

float32 VectorDistance(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    const float32 dx = a.x - b.x;
    const float32 dy = a.y - b.y;
    const float32 dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

const Networking::PhysicsBodySnapshot* FindBodySnapshot(const Networking::PhysicsWorldSnapshot& snap,
                                                        uint64 netId)
{
    for (const auto& b : snap.Bodies)
    {
        if (b.BodyId == netId)
            return &b;
    }
    return nullptr;
}

} // namespace

NetworkPhysicsRollbackBridge::NetworkPhysicsRollbackBridge(uint32 maxHistoryFrames)
    : m_History(maxHistoryFrames)
{
}

Networking::PhysicsWorldSnapshot NetworkPhysicsRollbackBridge::CaptureSnapshot(
    const Physics::PhysicsWorld& physicsWorld, uint32 tick,
    std::span<const RollbackBodyBinding> bodies)
{
    Networking::PhysicsWorldSnapshot snapshot{};
    snapshot.Tick = tick;
    snapshot.Bodies.reserve(bodies.size());

    for (const RollbackBodyBinding& binding : bodies)
    {
        if (binding.NetId == 0ull || !physicsWorld.IsBodyValid(binding.Body))
            continue;

        const Physics::Transform tx = physicsWorld.GetBodyTransform(binding.Body);
        const Physics::Vector3 linVel = physicsWorld.GetLinearVelocity(binding.Body);
        const Physics::Vector3 angVel = physicsWorld.GetAngularVelocity(binding.Body);

        Networking::PhysicsBodySnapshot entry{};
        entry.BodyId = binding.NetId;
        entry.Position = Mathematics::Vector3(static_cast<float32>(tx.position.X),
                                              static_cast<float32>(tx.position.Y),
                                              static_cast<float32>(tx.position.Z));
        entry.Orientation = tx.rotation;
        entry.LinearVelocity = linVel;
        entry.AngularVelocity = angVel;
        entry.IsAwake = true;
        snapshot.Bodies.push_back(entry);
    }

    m_History.Capture(snapshot);
    return snapshot;
}

bool NetworkPhysicsRollbackBridge::ApplySnapshot(Physics::PhysicsWorld& physicsWorld,
                                                 const Networking::PhysicsWorldSnapshot& snapshot,
                                                 std::span<const RollbackBodyBinding> bodies) const
{
    bool appliedAny = false;
    for (const RollbackBodyBinding& binding : bodies)
    {
        if (binding.NetId == 0ull || !physicsWorld.IsBodyValid(binding.Body))
            continue;

        const auto* bodySnap = FindBodySnapshot(snapshot, binding.NetId);
        if (!bodySnap)
            continue;

        Physics::Transform tx{};
        tx.position = Mathematics::WorldPosition::FromVector3(bodySnap->Position);
        tx.rotation = bodySnap->Orientation;
        physicsWorld.SetBodyTransform(binding.Body, tx, Physics::ActivationMode::Activate);
        physicsWorld.SetLinearVelocity(binding.Body, bodySnap->LinearVelocity);
        physicsWorld.SetAngularVelocity(binding.Body, bodySnap->AngularVelocity);
        appliedAny = true;
    }
    return appliedAny;
}

RollbackReconcileResult NetworkPhysicsRollbackBridge::ReconcileAndResimulate(
    Physics::PhysicsWorld& physicsWorld,
    const Networking::PhysicsWorldSnapshot& authoritativeSnapshot,
    uint32 currentTick,
    float32 fixedDeltaSeconds,
    float32 positionErrorThreshold,
    std::span<const RollbackBodyBinding> bodies,
    const std::function<void(uint32 tick, float32 dt)>& onBeforeStep)
{
    RollbackReconcileResult result{};

    const auto* localAtTick = m_History.FindTick(authoritativeSnapshot.Tick);
    bool needsCorrection = (localAtTick == nullptr);

    if (localAtTick)
    {
        for (const auto& authBody : authoritativeSnapshot.Bodies)
        {
            const auto* localBody = FindBodySnapshot(*localAtTick, authBody.BodyId);
            if (!localBody)
            {
                needsCorrection = true;
                break;
            }
            const float32 dist = VectorDistance(authBody.Position, localBody->Position);
            result.MaxPositionError = std::max(result.MaxPositionError, dist);
            if (dist > positionErrorThreshold)
                needsCorrection = true;
        }
    }

    if (!needsCorrection)
        return result;

    result.Corrected = ApplySnapshot(physicsWorld, authoritativeSnapshot, bodies);
    if (!result.Corrected)
        return result;

    m_History.Capture(authoritativeSnapshot);

    if (currentTick > authoritativeSnapshot.Tick && fixedDeltaSeconds > 0.0f)
    {
        for (uint32 tick = authoritativeSnapshot.Tick + 1u; tick <= currentTick; ++tick)
        {
            if (onBeforeStep)
                onBeforeStep(tick, fixedDeltaSeconds);
            physicsWorld.Step(fixedDeltaSeconds);
            CaptureSnapshot(physicsWorld, tick, bodies);
            ++result.ResimulatedTicks;
        }
    }

    return result;
}

} // namespace GameEngine::NetworkingECS
