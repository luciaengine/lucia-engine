#pragma once

#include "ECS/Systems.h"
#include "GameFeel.h"

#include <cstdint>
#include <optional>

namespace GameEngine::GameFeel
{

// Play-Mode simulation system maintaining per-entity ImpactJuiceController instances
// keyed by (worldId, entityBits). Ticks hitstop, coyote time, input buffers, recoil,
// flash, shake, and volume-preserving squash-and-stretch relative to captured rest scale.
class GameFeelSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    GameFeelSystem() = default;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "GameFeelSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;

    // Runtime API keyed by (worldId, entityBits).
    static void TriggerImpact(std::uint64_t worldId,
                              std::uint64_t entityBits,
                              float strength = 1.0f,
                              const Mathematics::Vector3& direction = {0.0f, 0.0f, 0.0f},
                              float hitstopScale = 1.0f);
    static void TriggerHeavyCrit(std::uint64_t worldId, std::uint64_t entityBits);
    static float GetActiveTimeScale(std::uint64_t worldId, std::uint64_t entityBits);
    static std::optional<GameFeelOutput> GetLastOutput(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits);
    static void ReleaseAll();

    // Convenience ECS handle overloads.
    static void TriggerImpact(const ECS::World& world,
                              ECS::EntityHandle entity,
                              float strength = 1.0f,
                              const Mathematics::Vector3& direction = {0.0f, 0.0f, 0.0f},
                              float hitstopScale = 1.0f);
    static void TriggerHeavyCrit(const ECS::World& world, ECS::EntityHandle entity);
    static float GetActiveTimeScale(const ECS::World& world, ECS::EntityHandle entity);
    static std::optional<GameFeelOutput> GetLastOutput(const ECS::World& world, ECS::EntityHandle entity);
    static void ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity);
};

} // namespace GameEngine::GameFeel
