// SPDX-License-Identifier: MIT

#include "TerrainECS/TerrainDynamicSystems.h"

#include "Components/Transform.h"
#include "ECS/World.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::TerrainECS
{
namespace
{

bool IsFiniteWorldPosition(const Mathematics::WorldPosition& pos) noexcept
{
    return std::isfinite(pos.X) && std::isfinite(pos.Y) && std::isfinite(pos.Z);
}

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
    cfg.StampStrength = std::clamp(cfg.StampStrength, 0.0f, 1.0f);
    if (!std::isfinite(cfg.StampLeanAmount))
        cfg.StampLeanAmount = 0.9f;
    cfg.StampLeanAmount = std::clamp(cfg.StampLeanAmount, 0.0f, 1.0f);
    if (!std::isfinite(cfg.StampPaleAmount))
        cfg.StampPaleAmount = 0.35f;
    cfg.StampPaleAmount = std::clamp(cfg.StampPaleAmount, 0.0f, 1.0f);
    if (!std::isfinite(cfg.MinMoveDistance) || cfg.MinMoveDistance < 0.0f)
        cfg.MinMoveDistance = 0.05f;
    if (!std::isfinite(cfg.MaxMoveDistance) || cfg.MaxMoveDistance <= cfg.MinMoveDistance)
        cfg.MaxMoveDistance = std::max(cfg.MinMoveDistance + 1.0f, 10.0f);
    cfg.StaleEntityFrames = std::max(1u, cfg.StaleEntityFrames);
    return cfg;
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

void GroundDeformationSystem::SetFocus(const Mathematics::Vector2& focusWorldXZ)
{
    m_Buffer.UpdateFocus(focusWorldXZ);
    RefreshDirtySnapshot();
}

void GroundDeformationSystem::Reset()
{
    m_TrackedEntities.clear();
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
            if (!IsFiniteWorldPosition(transform.Position))
                return;

            auto [it, inserted] = m_TrackedEntities.emplace(entity, TrackedEntity{
                .LastPosition = transform.Position,
                .LastSeenFrame = m_FrameIndex,
            });
            if (inserted)
                return;

            const Mathematics::WorldPosition prevPos = it->second.LastPosition;
            it->second.LastPosition = transform.Position;
            it->second.LastSeenFrame = m_FrameIndex;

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

void VegetationTrailSystem::SetFocus(const Mathematics::Vector2& focusWorldXZ)
{
    m_Trails.UpdateFocus(focusWorldXZ);
    RefreshDirtySnapshot();
}

void VegetationTrailSystem::Reset()
{
    m_TrackedEntities.clear();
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
            if (!IsFiniteWorldPosition(transform.Position))
                return;

            auto [it, inserted] = m_TrackedEntities.emplace(entity, TrackedEntity{
                .LastPosition = transform.Position,
                .LastSeenFrame = m_FrameIndex,
            });
            if (inserted)
                return;

            const Mathematics::WorldPosition prevPos = it->second.LastPosition;
            it->second.LastPosition = transform.Position;
            it->second.LastSeenFrame = m_FrameIndex;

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
