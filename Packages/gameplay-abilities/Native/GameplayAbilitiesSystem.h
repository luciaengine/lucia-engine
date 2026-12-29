#pragma once

#include "ECS/Systems.h"
#include "GameplayAbilities.h"

#include <cstdint>
#include <string_view>

namespace GameEngine::Components
{
struct GameplayAbilities;
}

namespace GameEngine::GameplayAbilities
{

// Play-Mode simulation system maintaining per-entity AbilitySystemComponent instances
// keyed by (worldId, entityBits). Initializes each entity from its GameplayAbilities
// component preset and overrides, then ticks active effects, periodic ticks, and cooldowns.
class GameplayAbilitiesSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    GameplayAbilitiesSystem() = default;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "GameplayAbilitiesSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;

    // Ensures an entity's AbilitySystemComponent is initialized from its ECS component.
    static void EnsureInitialized(const ECS::World& world,
                                  ECS::EntityHandle entity,
                                  const Components::GameplayAbilities& comp);

    // Runtime API keyed by (worldId, entityBits).
    static void GrantAbility(std::uint64_t worldId, std::uint64_t entityBits, const AbilitySpec& spec);
    static AbilityActivationResult TryActivateAbility(std::uint64_t worldId,
                                                      std::uint64_t entityBits,
                                                      std::string_view abilityId);
    static std::uint64_t ApplyEffect(std::uint64_t worldId,
                                     std::uint64_t entityBits,
                                     const GameplayEffect& effect);
    static float GetAttributeValue(std::uint64_t worldId,
                                   std::uint64_t entityBits,
                                   std::string_view attributeName,
                                   float fallback = 0.0f);
    static bool HasTag(std::uint64_t worldId, std::uint64_t entityBits, std::string_view tagName);
    static void ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseAll();

    // Convenience ECS handle overloads.
    static void GrantAbility(const ECS::World& world, ECS::EntityHandle entity, const AbilitySpec& spec);
    static AbilityActivationResult TryActivateAbility(const ECS::World& world,
                                                      ECS::EntityHandle entity,
                                                      std::string_view abilityId);
    static std::uint64_t ApplyEffect(const ECS::World& world,
                                     ECS::EntityHandle entity,
                                     const GameplayEffect& effect);
    static float GetAttributeValue(const ECS::World& world,
                                   ECS::EntityHandle entity,
                                   std::string_view attributeName,
                                   float fallback = 0.0f);
    static bool HasTag(const ECS::World& world, ECS::EntityHandle entity, std::string_view tagName);
    static void ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity);
};

} // namespace GameEngine::GameplayAbilities
