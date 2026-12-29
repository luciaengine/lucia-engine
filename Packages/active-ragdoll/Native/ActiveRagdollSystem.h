#pragma once

#include "BalanceRecovery.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "FallBracing.h"
#include "ProceduralGait.h"

#include <cstdint>

namespace GameEngine::ActiveRagdoll
{

/// Advances procedural gait planning, capture-point balance recovery, and protective fall bracing
/// for every entity with WorldTransform + ActiveRagdoll, and applies safe stabilizing force hints
/// when the entity holds a valid dynamic PhysicsBody.
class ActiveRagdollSystem : public ECS::ISystem
{
public:
    ActiveRagdollSystem() = default;
    ~ActiveRagdollSystem() override = default;

    const char* GetName() const override { return "ActiveRagdollSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    /// Returns a snapshot of the most recent balance solver state for `(worldId, entity)`.
    static bool GetLastBalanceOutput(std::uint64_t worldId,
                                     ECS::EntityHandle entity,
                                     BalanceSnapshot& outSnapshot);

    /// Injects an external contact impulse into an entity's balance recovery controller.
    /// Returns false if the entity does not currently have initialized runtime state.
    static bool TriggerPushImpulse(std::uint64_t worldId,
                                   ECS::EntityHandle entity,
                                   const ContactImpulse& contact);

    /// Releases cached solver state for a single entity.
    static void ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity);

    /// Releases cached solver state for every entity belonging to `worldId`.
    static void ClearWorld(std::uint64_t worldId);

    /// Releases cached solver state across all worlds.
    static void ClearAll();
};

} // namespace GameEngine::ActiveRagdoll
