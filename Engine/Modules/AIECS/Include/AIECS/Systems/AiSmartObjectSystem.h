#pragma once

#include "AI/SmartObjectRegistry.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::AIECS
{

/// Synchronizes Components::AiSmartObjectComponent entities with the world's AI::SmartObjectRegistry,
/// advances reservation/occupation/cooldown timers, and clears expired actor handles deterministically.
class AiSmartObjectSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "AiSmartObjectSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }

    static AI::SmartObjectRegistry* FindRegistry(const ECS::World& world);
    static AI::SmartObjectRegistry& GetOrCreateRegistry(ECS::World& world);

    /// Atomically finds and claims the best matching Free slot for `actor`, updating its AiSmartObjectAgentComponent if present.
    static bool ClaimBestSlot(ECS::World& world,
                              ECS::EntityHandle actor,
                              const Mathematics::Vector3& position,
                              float32 maxRadius,
                              std::span<const AI::SmartObjectTag> requiredTags,
                              uint32 requiredSlotType,
                              AI::SmartObjectSlotMatch& outMatch);

    static bool BeginUse(ECS::World& world, ECS::EntityHandle actor, AI::SmartObjectSlotHandle handle);
    static bool ReleaseSlot(ECS::World& world, ECS::EntityHandle actor, AI::SmartObjectSlotHandle handle);
    static uint32 ReleaseAllForActor(ECS::World& world, ECS::EntityHandle actor);

private:
    std::vector<ECS::EntityHandle> m_ObjectEntities;
    std::vector<ECS::EntityHandle> m_AgentEntities;
};

} // namespace GameEngine::AIECS
