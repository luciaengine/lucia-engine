// SPDX-License-Identifier: MIT

#include "TerrainECS/TerrainDynamicSystems.h"

#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::TerrainECS
{
namespace
{

GroundDeformationSystemConfig SanitizeDeformationConfig(const GroundDeformationSystemConfig& raw) noexcept
{
    GroundDeformationSystemConfig cfg = raw;
    if (!std::isfinite(cfg.StampRadius) || cfg.StampRadius <= 0.0f)
        cfg.StampRadius = 0.35f;
    if (!std::isfinite(cfg.StampDepth) || cfg.StampDepth <= 0.0f)
        cfg.StampDepth = 0.12f;
    if (!std::isfinite(cfg.MinMoveDistance) || cfg.MinMoveDistance < 0.0f)
        cfg.MinMoveDistance = 0.05f;
    if (!std::isfinite(cfg.MaxMoveDistance) || cfg.MaxMoveDistance <= cfg.MinMoveDistance)
        cfg.MaxMoveDistance = std::max(cfg.MinMoveDistance + 1.0f, 10.0f);
    cfg.StaleEntityFrames = std::max(1u, cfg.StaleEntityFrames);
    return cfg;
}

VegetationTrailSystemConfig SanitizeTrailConfig(const VegetationTrailSystemConfig& raw) noexcept
{
    VegetationTrailSystemConfig cfg = raw;
    if (!std::isfinite(cfg.StampRadius) || cfg.StampRadius <= 0.0f)
        cfg.StampRadius = 0.5f;
    if (!std::isfinite(cfg.StampStrength))
        cfg.StampStrength = 0.85f;
    cfg.StampStrength = Math::Clamp01(cfg.StampStrength);
    if (!std::isfinite(cfg.StampLeanAmount))
        cfg.StampLeanAmount = 0.9f;
    cfg.StampLeanAmount = Math::Clamp01(cfg.StampLeanAmount);
    if (!std::isfinite(cfg.StampPaleAmount))
        cfg.StampPaleAmount = 0.35f;
    cfg.StampPaleAmount = Math::Clamp01(cfg.StampPaleAmount);
    if (!std::isfinite(cfg.MinMoveDistance) || cfg.MinMoveDistance < 0.0f)
        cfg.MinMoveDistance = 0.05f;
    if (!std::isfinite(cfg.MaxMoveDistance) || cfg.MaxMoveDistance <= cfg.MinMoveDistance)
        cfg.MaxMoveDistance = std::max(cfg.MinMoveDistance + 1.0f, 10.0f);
    cfg.StaleEntityFrames = std::max(1u, cfg.StaleEntityFrames);
    return cfg;
}

// Only the engine schedule needs a terrain receiver. Direct updates and an explicitly
// focused buffer also support standalone simulations without a terrain component.
template <typename TrackedEntity>
bool ScheduleTerrainTracking(ECS::World& world, bool hasExplicitFocus,
                             FlatMap<ECS::EntityHandle, TrackedEntity>& tracked, uint32& lastStampCount)
{
    if (hasExplicitFocus || world.Query<ECS::Read<Components::Terrain>>().Count() != 0u)
        return true;

    // Movement while the last receiver is inactive must not leave a trail when it returns.
    tracked.Clear();
    lastStampCount = 0u;
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// GroundDeformationSystem
// ---------------------------------------------------------------------------

GroundDeformationSystem::GroundDeformationSystem(const GroundDeformationSystemConfig& config)
    : m_Config(SanitizeDeformationConfig(config))
    , m_Buffer(m_Config.BufferConfig)
{
}

bool GroundDeformationSystem::HasScheduledWork(ECS::World& world)
{
    return ScheduleTerrainTracking(world, m_HasExplicitFocus, m_TrackedEntities, m_LastStampCount);
}

void GroundDeformationSystem::SetFocus(const Mathematics::Vector2& focusWorldXZ)
{
    m_HasExplicitFocus = true;
    m_Buffer.UpdateFocus(focusWorldXZ);
    RefreshDirtySnapshot();
}

void GroundDeformationSystem::Reset()
{
    m_TrackedEntities.Clear();
    m_FrameIndex = 0u;
    m_LastStampCount = 0u;
    m_Buffer.ClearAll();
    m_Buffer.ClearDirtyRect();
    m_LastDirtySnapshot = {};
}

void GroundDeformationSystem::Update(ECS::World& world, float32 deltaTime)
{
    ++m_FrameIndex;
    m_LastStampCount = 0u;

    if (!m_Buffer.IsInitialized())
        m_Buffer.UpdateFocus(Mathematics::Vector2(0.0f, 0.0f));

    world.Query<ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::WorldTransform& transform)
        {
            if (!transform.Position.IsFinite())
                return;

            TrackedEntity& tracked = m_TrackedEntities.GetOrInsert(entity);
            if (tracked.LastSeenFrame == 0u)
            {
                tracked.LastPosition = transform.Position;
                tracked.LastSeenFrame = m_FrameIndex;
                return;
            }

            const Mathematics::WorldPosition prevPos = tracked.LastPosition;
            tracked.LastPosition = transform.Position;
            tracked.LastSeenFrame = m_FrameIndex;

            const Mathematics::Vector3 delta = transform.Position - prevPos;
            const Mathematics::Vector2 deltaXZ(delta.x, delta.z);
            const float32 distXZ = deltaXZ.Length();
            if (!std::isfinite(distXZ) || distXZ < m_Config.MinMoveDistance || distXZ > m_Config.MaxMoveDistance)
                return;

            SphereDragStamp stamp{};
            stamp.StartWorldXZ = Mathematics::Vector2(static_cast<float32>(prevPos.X), static_cast<float32>(prevPos.Z));
            stamp.EndWorldXZ = Mathematics::Vector2(static_cast<float32>(transform.Position.X), static_cast<float32>(transform.Position.Z));
            stamp.Radius = m_Config.StampRadius;
            stamp.PenetrationDepth = std::min(m_Config.StampDepth, m_Config.StampRadius);
            const GroundDeformationStampResult result = m_Buffer.StampSphereDrag(stamp);
            if (result.Applied)
                ++m_LastStampCount;
        });

    m_TrackedEntities.EraseIf([&](ECS::EntityHandle, const TrackedEntity& tracked)
    {
        return m_FrameIndex > tracked.LastSeenFrame &&
               (m_FrameIndex - tracked.LastSeenFrame) >= static_cast<uint64>(m_Config.StaleEntityFrames);
    });

    if (m_Config.EnableRecovery && std::isfinite(deltaTime) && deltaTime > 0.0f)
        m_Buffer.StepRecovery(deltaTime);

    RefreshDirtySnapshot();
}

GroundDeformationDirtySnapshot GroundDeformationSystem::ConsumeDirtySnapshot()
{
    RefreshDirtySnapshot();
    GroundDeformationDirtySnapshot snapshot = m_LastDirtySnapshot;
    m_Buffer.ClearDirtyRect();
    m_LastDirtySnapshot.DirtyRect = {};
    m_LastDirtySnapshot.UploadRectCount = 0u;
    m_LastDirtySnapshot.UploadRects = {};
    return snapshot;
}

void GroundDeformationSystem::RefreshDirtySnapshot()
{
    const GroundDeformationDirtyRect dirty = m_Buffer.GetPendingDirtyRect();
    m_LastDirtySnapshot.DirtyRect = dirty;
    m_LastDirtySnapshot.OriginTexelX = m_Buffer.GetOriginTexelX();
    m_LastDirtySnapshot.OriginTexelZ = m_Buffer.GetOriginTexelZ();
    m_LastDirtySnapshot.UploadRects = {};
    m_LastDirtySnapshot.UploadRectCount = m_Buffer.GetPendingUploadRects(m_LastDirtySnapshot.UploadRects);
    if (!dirty.IsEmpty())
        m_LastDirtySnapshot.Generation = ++m_DirtyGeneration;
}

// ---------------------------------------------------------------------------
// VegetationTrailSystem
// ---------------------------------------------------------------------------

VegetationTrailSystem::VegetationTrailSystem(const VegetationTrailSystemConfig& config)
    : m_Config(SanitizeTrailConfig(config))
    , m_Trails(m_Config.TrailsConfig)
{
}

bool VegetationTrailSystem::HasScheduledWork(ECS::World& world)
{
    return ScheduleTerrainTracking(world, m_HasExplicitFocus, m_TrackedEntities, m_LastStampCount);
}

void VegetationTrailSystem::SetFocus(const Mathematics::Vector2& focusWorldXZ)
{
    m_HasExplicitFocus = true;
    m_Trails.UpdateFocus(focusWorldXZ);
    RefreshDirtySnapshot();
}

void VegetationTrailSystem::Reset()
{
    m_TrackedEntities.Clear();
    m_FrameIndex = 0u;
    m_LastStampCount = 0u;
    m_Trails.ClearAll();
    m_Trails.ClearDirtyRect();
    m_LastDirtySnapshot = {};
}

void VegetationTrailSystem::Update(ECS::World& world, float32 deltaTime)
{
    ++m_FrameIndex;
    m_LastStampCount = 0u;

    if (!m_Trails.IsInitialized())
        m_Trails.UpdateFocus(Mathematics::Vector2(0.0f, 0.0f));

    world.Query<ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::WorldTransform& transform)
        {
            if (!transform.Position.IsFinite())
                return;

            TrackedEntity& tracked = m_TrackedEntities.GetOrInsert(entity);
            if (tracked.LastSeenFrame == 0u)
            {
                tracked.LastPosition = transform.Position;
                tracked.LastSeenFrame = m_FrameIndex;
                return;
            }

            const Mathematics::WorldPosition prevPos = tracked.LastPosition;
            tracked.LastPosition = transform.Position;
            tracked.LastSeenFrame = m_FrameIndex;

            const Mathematics::Vector3 delta = transform.Position - prevPos;
            const Mathematics::Vector2 deltaXZ(delta.x, delta.z);
            const float32 distXZ = deltaXZ.Length();
            if (!std::isfinite(distXZ) || distXZ < m_Config.MinMoveDistance || distXZ > m_Config.MaxMoveDistance)
                return;

            VegetationBodyPartingStamp stamp{};
            stamp.StartWorldXZ = Mathematics::Vector2(static_cast<float32>(prevPos.X), static_cast<float32>(prevPos.Z));
            stamp.EndWorldXZ = Mathematics::Vector2(static_cast<float32>(transform.Position.X), static_cast<float32>(transform.Position.Z));
            stamp.Radius = m_Config.StampRadius;
            stamp.Strength = m_Config.StampStrength;
            stamp.LeanAmount = m_Config.StampLeanAmount;
            stamp.PaleAmount = m_Config.StampPaleAmount;
            const VegetationTrailStampResult result = m_Trails.StampBodyParting(stamp);
            if (result.Applied)
                ++m_LastStampCount;
        });

    m_TrackedEntities.EraseIf([&](ECS::EntityHandle, const TrackedEntity& tracked)
    {
        return m_FrameIndex > tracked.LastSeenFrame &&
               (m_FrameIndex - tracked.LastSeenFrame) >= static_cast<uint64>(m_Config.StaleEntityFrames);
    });

    if (m_Config.EnableRecovery && std::isfinite(deltaTime) && deltaTime > 0.0f)
        m_Trails.StepRecovery(deltaTime);

    RefreshDirtySnapshot();
}

VegetationTrailDirtySnapshot VegetationTrailSystem::ConsumeDirtySnapshot()
{
    RefreshDirtySnapshot();
    VegetationTrailDirtySnapshot snapshot = m_LastDirtySnapshot;
    m_Trails.ClearDirtyRect();
    m_LastDirtySnapshot.DirtyRect = {};
    m_LastDirtySnapshot.UploadRectCount = 0u;
    m_LastDirtySnapshot.UploadRects = {};
    return snapshot;
}

void VegetationTrailSystem::RefreshDirtySnapshot()
{
    const VegetationTrailDirtyRect dirty = m_Trails.GetPendingDirtyRect();
    m_LastDirtySnapshot.DirtyRect = dirty;
    m_LastDirtySnapshot.OriginTexelX = m_Trails.GetOriginTexelX();
    m_LastDirtySnapshot.OriginTexelZ = m_Trails.GetOriginTexelZ();
    m_LastDirtySnapshot.UploadRects = {};
    m_LastDirtySnapshot.UploadRectCount = m_Trails.GetPendingUploadRects(m_LastDirtySnapshot.UploadRects);
    if (!dirty.IsEmpty())
        m_LastDirtySnapshot.Generation = ++m_DirtyGeneration;
}

// ---------------------------------------------------------------------------
// GpuTerrainReadbackPump
// ---------------------------------------------------------------------------

GpuTerrainReadbackPump::GpuTerrainReadbackPump(GpuTerrainReadbackQueue& queue)
    : m_Queue(queue)
    , m_LastNotifiedGeneration(queue.GetPublishedGeneration())
{
}

uint64 GpuTerrainReadbackPump::Schedule(const TerrainReadbackSnapshotDesc& desc,
                                        std::span<const TerrainTileIndexEntry> tiles)
{
    const uint64 requestId = m_Queue.ScheduleReadback(desc, tiles);
    if (requestId != GpuTerrainReadbackQueue::kInvalidRequestId)
        m_InFlightRequestIds.push_back(requestId);
    return requestId;
}

void GpuTerrainReadbackPump::TrackRequest(uint64 requestId)
{
    if (requestId == GpuTerrainReadbackQueue::kInvalidRequestId)
        return;
    if (std::find(m_InFlightRequestIds.begin(), m_InFlightRequestIds.end(), requestId) == m_InFlightRequestIds.end())
        m_InFlightRequestIds.push_back(requestId);
}

void GpuTerrainReadbackPump::SetSnapshotCallback(SnapshotCallback callback)
{
    m_Callback = std::move(callback);
}

uint32 GpuTerrainReadbackPump::Pump(const CompletionProvider& provider)
{
    uint32 completedCount = 0u;

    if (provider)
    {
        std::vector<float32> heights;
        for (auto it = m_InFlightRequestIds.begin(); it != m_InFlightRequestIds.end();)
        {
            heights.clear();
            if (provider(*it, heights))
            {
                if (m_Queue.CompleteReadback(*it, std::move(heights)))
                    ++completedCount;
                it = m_InFlightRequestIds.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    const uint64 publishedGen = m_Queue.GetPublishedGeneration();
    if (publishedGen > m_LastNotifiedGeneration)
    {
        m_LastNotifiedGeneration = publishedGen;
        if (m_Callback)
        {
            const std::shared_ptr<const TerrainReadbackSnapshot> snapshot = m_Queue.AcquireSnapshot();
            if (snapshot)
                m_Callback(snapshot);
        }
    }

    return completedCount;
}

void GpuTerrainReadbackPump::Clear()
{
    m_InFlightRequestIds.clear();
    m_LastNotifiedGeneration = m_Queue.GetPublishedGeneration();
}

} // namespace GameEngine::TerrainECS
