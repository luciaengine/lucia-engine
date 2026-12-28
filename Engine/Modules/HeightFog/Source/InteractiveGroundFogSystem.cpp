// SPDX-License-Identifier: MIT

#include "HeightFog/InteractiveGroundFogSystem.h"

#include "Components/Rendering/PostProcessEffects/HeightFogEffect.h"
#include "Components/Transform.h"
#include "ECS/World.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::HeightFog
{
namespace
{

bool IsFiniteWorldPosition(const Mathematics::WorldPosition& pos) noexcept
{
    return std::isfinite(pos.X) && std::isfinite(pos.Y) && std::isfinite(pos.Z);
}

InteractiveGroundFogSystemConfig SanitizeSystemConfig(const InteractiveGroundFogSystemConfig& raw) noexcept
{
    InteractiveGroundFogSystemConfig cfg = raw;
    if (!std::isfinite(cfg.EntityWakeRadius) || cfg.EntityWakeRadius <= 0.0f)
        cfg.EntityWakeRadius = 2.0f;
    if (!std::isfinite(cfg.EntityWakeStrength) || cfg.EntityWakeStrength < 0.0f)
        cfg.EntityWakeStrength = 1.0f;
    if (!std::isfinite(cfg.EntityDensityClearing))
        cfg.EntityDensityClearing = 0.5f;
    cfg.EntityDensityClearing = std::clamp(cfg.EntityDensityClearing, 0.0f, 1.0f);
    if (!std::isfinite(cfg.EntityVerticalLift) || cfg.EntityVerticalLift < 0.0f)
        cfg.EntityVerticalLift = 0.8f;
    if (!std::isfinite(cfg.MinEntitySpeed) || cfg.MinEntitySpeed < 0.0f)
        cfg.MinEntitySpeed = 0.25f;
    if (!std::isfinite(cfg.MaxTrackedSpeed) || cfg.MaxTrackedSpeed <= cfg.MinEntitySpeed)
        cfg.MaxTrackedSpeed = std::max(cfg.MinEntitySpeed + 1.0f, 30.0f);
    cfg.StaleEntityFrames = std::max(1u, cfg.StaleEntityFrames);
    return cfg;
}

} // namespace

InteractiveGroundFogSystem::InteractiveGroundFogSystem(const InteractiveGroundFogSystemConfig& config)
    : m_Config(SanitizeSystemConfig(config))
    , m_Solver(m_Config.SolverConfig)
{
    PublishSnapshotLocked(1u);
}

void InteractiveGroundFogSystem::Reset()
{
    m_Solver.Reset();
    m_TrackedEntities.clear();
    m_FrameIndex = 0u;
    m_LastWakeCount = 0u;
    {
        std::lock_guard<std::mutex> lock(m_PendingMutex);
        m_ExternalBursts.clear();
    }
    const uint64 nextGen = m_SnapshotGeneration.load(std::memory_order_relaxed) + 1u;
    PublishSnapshotLocked(nextGen);
}

void InteractiveGroundFogSystem::EnqueueRadialBurst(const GroundFogRadialBurst& burst)
{
    std::lock_guard<std::mutex> lock(m_PendingMutex);
    m_ExternalBursts.push_back(burst);
}

bool InteractiveGroundFogSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_TrackedEntities.empty() || m_LastWakeCount > 0u)
        return true;
    {
        std::lock_guard<std::mutex> lock(m_PendingMutex);
        if (!m_ExternalBursts.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::HeightFogEffect>>().Count() != 0u;
}

void InteractiveGroundFogSystem::Update(ECS::World& world, float32 deltaTime)
{
    ++m_FrameIndex;
    m_LastWakeCount = 0u;

    std::vector<GroundFogRadialBurst> burstsToApply;
    {
        std::lock_guard<std::mutex> lock(m_PendingMutex);
        burstsToApply.swap(m_ExternalBursts);
    }
    for (const GroundFogRadialBurst& burst : burstsToApply)
        m_Solver.EnqueueRadialBurst(burst);

    const float safeDt = (std::isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    const InteractiveGroundFogConfig& solverCfg = m_Solver.GetConfig();
    const float margin = m_Config.EntityWakeRadius;
    const float minX = solverCfg.worldMin.x - margin;
    const float maxX = solverCfg.worldMax.x + margin;
    const float minZ = solverCfg.worldMin.y - margin;
    const float maxZ = solverCfg.worldMax.y + margin;

    world.Query<ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::WorldTransform& transform)
        {
            if (!IsFiniteWorldPosition(transform.Position))
                return;

            auto [it, inserted] = m_TrackedEntities.emplace(entity, TrackedEntity{
                .LastPosition = transform.Position,
                .LastSeenFrame = m_FrameIndex,
            });
            if (inserted)
                return;

            const Mathematics::Vector3 delta = transform.Position - it->second.LastPosition;
            it->second.LastPosition = transform.Position;
            it->second.LastSeenFrame = m_FrameIndex;

            if (safeDt <= 1.0e-6f)
                return;

            const Mathematics::Vector2 deltaXZ(delta.x, delta.z);
            const float distXZ = deltaXZ.Length();
            if (!std::isfinite(distXZ))
                return;

            const float speed = distXZ / safeDt;
            if (speed < m_Config.MinEntitySpeed)
                return;

            const float clampedSpeed = std::min(speed, m_Config.MaxTrackedSpeed);
            const Mathematics::Vector2 dirXZ = deltaXZ / distXZ;
            const float worldX = static_cast<float>(transform.Position.X);
            const float worldZ = static_cast<float>(transform.Position.Z);
            if (worldX < minX || worldX > maxX || worldZ < minZ || worldZ > maxZ)
                return;

            GroundFogDragWake wake{};
            wake.worldPosition = Mathematics::Vector2(worldX, worldZ);
            wake.velocity = dirXZ * clampedSpeed;
            wake.radius = m_Config.EntityWakeRadius;
            wake.strength = m_Config.EntityWakeStrength;
            wake.densityClearing = m_Config.EntityDensityClearing;
            wake.verticalLift = m_Config.EntityVerticalLift;
            m_Solver.EnqueueDragWake(wake);
            ++m_LastWakeCount;
        });

    for (auto it = m_TrackedEntities.begin(); it != m_TrackedEntities.end();)
    {
        if (m_FrameIndex > it->second.LastSeenFrame &&
            (m_FrameIndex - it->second.LastSeenFrame) >= static_cast<uint64>(m_Config.StaleEntityFrames))
        {
            it = m_TrackedEntities.erase(it);
        }
        else
        {
            ++it;
        }
    }

    if (safeDt > 0.0f)
        m_Solver.Step(safeDt);

    if (safeDt > 0.0f || !burstsToApply.empty())
    {
        const uint64 nextGen = m_SnapshotGeneration.load(std::memory_order_relaxed) + 1u;
        PublishSnapshotLocked(nextGen);
    }
}

std::shared_ptr<const GroundFogGridSnapshot> InteractiveGroundFogSystem::AcquireSnapshot() const
{
    std::lock_guard<std::mutex> lock(m_SnapshotMutex);
    return m_Snapshot;
}

void InteractiveGroundFogSystem::PublishSnapshotLocked(uint64 generation)
{
    const uint32 width = m_Solver.GetWidth();
    const uint32 height = m_Solver.GetHeight();
    const InteractiveGroundFogConfig& cfg = m_Solver.GetConfig();

    auto snapshot = std::make_shared<GroundFogGridSnapshot>();
    snapshot->Generation = generation;
    snapshot->Width = width;
    snapshot->Height = height;
    snapshot->WorldMin = cfg.worldMin;
    snapshot->WorldMax = cfg.worldMax;
    snapshot->SimulationTime = m_Solver.GetSimulationTime();
    snapshot->Cells.resize(static_cast<size_t>(width) * static_cast<size_t>(height));

    for (uint32 z = 0u; z < height; ++z)
    {
        for (uint32 x = 0u; x < width; ++x)
        {
            const size_t idx = static_cast<size_t>(z) * static_cast<size_t>(width) + static_cast<size_t>(x);
            snapshot->Cells[idx] = Mathematics::Vector4(
                m_Solver.GetVelocityX(x, z),
                m_Solver.GetVelocityZ(x, z),
                m_Solver.GetDensity(x, z),
                m_Solver.GetHeightOffset(x, z));
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_SnapshotMutex);
        m_Snapshot = std::move(snapshot);
    }
    m_SnapshotGeneration.store(generation, std::memory_order_release);
}

} // namespace GameEngine::HeightFog
