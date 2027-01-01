#pragma once

#include "ECS/Systems.h"
#include "GameFeel.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace GameEngine::GameFeel
{

/// A single, fixed-strength impact observed on the simulation thread. The requester
/// reads the result between frames and can cancel by releasing the trial.
struct ImpactTrial
{
    ECS::EntityHandleRun Run;
    uint64_t Generation = 0;
    ECS::EntityHandle Entity;
    float RequestedMs = 0;
    float ObservedMs = 0;
    float RecoveryMs = 0;
    float MinimumScale = 1;
    float PeakDeformation = 0;
    float StepSeconds = 0;
    uint64_t StartTick = 0;
    uint64_t EndTick = 0;
    uint32_t FrozenTicks = 0;
    uint32_t Ticks = 0;
    bool Started = false;
    bool Complete = false;
    bool Interrupted = false;
};

/// The editor connects to the scheduled system through this interface. The
/// controller and the runtime store belong to the game module.
class IImpactTrials
{
public:
    virtual ~IImpactTrials() = default;
    virtual bool StartTrial(const std::shared_ptr<ImpactTrial>& trial) = 0;
};

// Play-Mode simulation system maintaining per-entity ImpactJuiceController instances
// keyed by (worldId, entityBits). Ticks hitstop, coyote time, input buffers, recoil,
// flash, shake, and volume-preserving squash-and-stretch relative to captured rest scale.
class GameFeelSystem : public ECS::ISystem, public IImpactTrials
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    GameFeelSystem() = default;
    bool StartTrial(const std::shared_ptr<ImpactTrial>& trial) override;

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

private:
    void ObserveTrial(ECS::World& world, float32 deltaTime);
    std::weak_ptr<ImpactTrial> m_Trial;
};

} // namespace GameEngine::GameFeel
