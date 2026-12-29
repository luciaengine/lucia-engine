#pragma once

#include "ECS/Systems.h"
#include "MlsMpmSolver.h"
#include "Types/FlatMap.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>

namespace GameEngine::Components
{

struct MlsMpmVolumeComponent
{
    std::uint64_t VolumeId = 0u;
    float FixedTimeStep = 1.0f / 240.0f;
    float MaxFrameDelta = 1.0f / 30.0f;
    std::uint32_t MaxSubstepsPerTick = 8u;
    bool Active = true;
    bool DrainFractureEvents = true;
    std::uint8_t Reserved[2] = {};

    bool operator==(const MlsMpmVolumeComponent&) const = default;
};

static_assert(std::is_trivially_copyable_v<MlsMpmVolumeComponent>,
              "MlsMpmVolumeComponent must remain trivially copyable for ECS snapshots.");
static_assert(sizeof(MlsMpmVolumeComponent) <= 64u,
              "MlsMpmVolumeComponent must remain compact POD (<= 64 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::FluidPhysics
{

struct MlsMpmFractureNotification
{
    std::uint64_t VolumeId = 0u;
    MpmFractureEvent Event{};
};

struct MlsMpmVolumeConfig
{
    MpmSolverParameters SolverParams{};
    float FixedTimeStep = 1.0f / 240.0f;
    float MaxFrameDelta = 1.0f / 30.0f;
    std::uint32_t MaxSubstepsPerTick = 8u;
    bool Active = true;
    bool DrainFractureEvents = true;
};

struct MlsMpmTickResult
{
    std::uint32_t VolumesStepped = 0u;
    std::uint32_t TotalSubsteps = 0u;
    std::size_t FractureEventsEmitted = 0u;
    std::size_t CoupledBodiesSynced = 0u;
};

using MlsMpmFractureCallback = std::function<void(const MlsMpmFractureNotification&)>;
using MlsMpmCoupledBodyPullCallback =
    std::function<void(std::uint64_t volumeId, std::vector<MpmCoupledBody>& bodies)>;
using MlsMpmCoupledBodyPushCallback =
    std::function<void(std::uint64_t volumeId, std::span<const MpmCoupledBody> bodies)>;

/// Manages active MlsMpmSolver volumes with fixed-timestep accumulation, brittle-fracture
/// event draining to callbacks, and coupled rigid/cloth body synchronization.
class MlsMpmSimulationSystem : public ECS::ISystem
{
public:
    MlsMpmSimulationSystem() = default;
    ~MlsMpmSimulationSystem() override = default;

    const char* GetName() const override { return "MlsMpmSimulationSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    void RegisterVolume(std::uint64_t volumeId, const MlsMpmVolumeConfig& config = {});
    bool UnregisterVolume(std::uint64_t volumeId);
    bool HasVolume(std::uint64_t volumeId) const;
    void SetVolumeActive(std::uint64_t volumeId, bool active);

    MlsMpmSolver* GetSolver(std::uint64_t volumeId);
    const MlsMpmSolver* GetSolver(std::uint64_t volumeId) const;
    float GetAccumulator(std::uint64_t volumeId) const;
    std::size_t GetVolumeCount() const noexcept { return m_Volumes.Size(); }

    void SetFractureCallback(MlsMpmFractureCallback callback);
    void SetCoupledBodySyncCallbacks(MlsMpmCoupledBodyPullCallback pullCallback,
                                     MlsMpmCoupledBodyPushCallback pushCallback);

    void SetCoupledBodies(std::uint64_t volumeId, std::span<const MpmCoupledBody> bodies);
    std::span<const MpmCoupledBody> GetCoupledBodies(std::uint64_t volumeId) const;

    MlsMpmTickResult Tick(float deltaTime);
    void Clear();

private:
    struct VolumeEntry
    {
        MlsMpmVolumeConfig Config{};
        std::unique_ptr<MlsMpmSolver> Solver;
        std::vector<MpmCoupledBody> CoupledBodies;
        float Accumulator = 0.0f;
    };

    void StepVolume(std::uint64_t volumeId,
                    VolumeEntry& entry,
                    float deltaTime,
                    MlsMpmTickResult& inOutResult);

    FlatMap<std::uint64_t, VolumeEntry> m_Volumes;
    MlsMpmFractureCallback m_FractureCallback;
    MlsMpmCoupledBodyPullCallback m_PullCoupledBodies;
    MlsMpmCoupledBodyPushCallback m_PushCoupledBodies;
};

} // namespace GameEngine::FluidPhysics
