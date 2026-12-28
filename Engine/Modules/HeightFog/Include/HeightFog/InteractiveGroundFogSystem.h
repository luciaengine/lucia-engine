// SPDX-License-Identifier: MIT

#pragma once

#include "HeightFog/InteractiveGroundFog.h"

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector4.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace GameEngine::HeightFog
{

// Thread-safe immutable RGBA32F-packed grid snapshot ready for GPU texture upload.
// Channel layout per cell: (velocityX, velocityZ, density, heightOffset).
struct GroundFogGridSnapshot
{
    uint64 Generation = 0u;
    uint32 Width = 0u;
    uint32 Height = 0u;
    Mathematics::Vector2 WorldMin{ 0.0f, 0.0f };
    Mathematics::Vector2 WorldMax{ 0.0f, 0.0f };
    float SimulationTime = 0.0f;
    std::vector<Mathematics::Vector4> Cells;
};

struct InteractiveGroundFogSystemConfig
{
    InteractiveGroundFogConfig SolverConfig{};
    float EntityWakeRadius = 2.0f;
    float EntityWakeStrength = 1.0f;
    float EntityDensityClearing = 0.5f;
    float EntityVerticalLift = 0.8f;
    // Minimum horizontal speed (m/s) required to emit a directional drag wake.
    float MinEntitySpeed = 0.25f;
    // Speed cap (m/s) suppressing teleport spikes.
    float MaxTrackedSpeed = 30.0f;
    // Frames an absent entity stays cached before eviction.
    uint32 StaleEntityFrames = 2u;
};

// ECS system advancing InteractiveGroundFogSolver from moving WorldTransform entities
// and publishing an immutable, thread-safe density/velocity grid snapshot for GPU upload.
class InteractiveGroundFogSystem : public ECS::ISystem
{
public:
    explicit InteractiveGroundFogSystem(const InteractiveGroundFogSystemConfig& config = {});

    const char* GetName() const override { return "InteractiveGroundFogSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    void Reset();
    void EnqueueRadialBurst(const GroundFogRadialBurst& burst);

    // Acquires the latest immutable density/velocity grid snapshot (lock-free-friendly copy).
    [[nodiscard]] std::shared_ptr<const GroundFogGridSnapshot> AcquireSnapshot() const;

    // Lock-free generation check indicating whether a new snapshot was published.
    [[nodiscard]] uint64 GetSnapshotGeneration() const noexcept
    {
        return m_SnapshotGeneration.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint32 GetLastWakeCount() const noexcept { return m_LastWakeCount; }
    [[nodiscard]] const InteractiveGroundFogSolver& GetSolver() const { return m_Solver; }

private:
    struct TrackedEntity
    {
        Mathematics::WorldPosition LastPosition{};
        uint64 LastSeenFrame = 0u;
    };

    void PublishSnapshotLocked(uint64 generation);

    InteractiveGroundFogSystemConfig m_Config{};
    InteractiveGroundFogSolver m_Solver;
    std::unordered_map<ECS::EntityHandle, TrackedEntity, ECS::EntityHandleHash> m_TrackedEntities;
    uint64 m_FrameIndex = 0u;
    uint32 m_LastWakeCount = 0u;

    mutable std::mutex m_PendingMutex;
    std::vector<GroundFogRadialBurst> m_ExternalBursts;

    mutable std::mutex m_SnapshotMutex;
    std::shared_ptr<const GroundFogGridSnapshot> m_Snapshot;
    std::atomic<uint64> m_SnapshotGeneration{ 0u };
};

} // namespace GameEngine::HeightFog
