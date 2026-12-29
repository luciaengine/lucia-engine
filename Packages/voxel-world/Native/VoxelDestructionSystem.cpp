#include "VoxelDestructionSystem.h"

#include "ECS/ECSTemplates.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Interpolation.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace GameEngine::VoxelWorld
{
namespace
{

bool ComputeSplitBounds(const CarveResult& carve,
                        const VoxelDestructionCarveRequest& request,
                        Mathematics::Vector3Int& outMin,
                        Mathematics::Vector3Int& outMax) noexcept
{
    if (request.HasIslandScanBoundsOverride)
    {
        outMin = request.IslandScanMin;
        outMax = request.IslandScanMax;
        return outMin.X <= outMax.X && outMin.Y <= outMax.Y && outMin.Z <= outMax.Z;
    }

    if (carve.AffectedBounds.IsEmpty())
        return false;

    std::int32_t minX = 0;
    std::int32_t minY = 0;
    std::int32_t minZ = 0;
    std::int32_t maxX = 0;
    std::int32_t maxY = 0;
    std::int32_t maxZ = 0;

    if (!Math::TryFloorToInteger(carve.AffectedBounds.min.x, minX) ||
        !Math::TryFloorToInteger(carve.AffectedBounds.min.y, minY) ||
        !Math::TryFloorToInteger(carve.AffectedBounds.min.z, minZ) ||
        !Math::TryFloorToInteger(carve.AffectedBounds.max.x, maxX) ||
        !Math::TryFloorToInteger(carve.AffectedBounds.max.y, maxY) ||
        !Math::TryFloorToInteger(carve.AffectedBounds.max.z, maxZ))
    {
        return false;
    }

    const std::int32_t padding = std::max(0, request.IslandScanPadding);
    outMin = Mathematics::Vector3Int{minX - padding, minY - padding, minZ - padding};
    outMax = Mathematics::Vector3Int{maxX - 1 + padding, maxY - 1 + padding, maxZ - 1 + padding};
    return outMin.X <= outMax.X && outMin.Y <= outMax.Y && outMin.Z <= outMax.Z;
}

void AppendUniqueChunks(const std::vector<VoxelChunkCoord>& source,
                        FlatSet<VoxelChunkCoord>& seen,
                        std::vector<VoxelChunkCoord>& destination)
{
    for (const VoxelChunkCoord& coord : source)
    {
        if (seen.Insert(coord))
            destination.push_back(coord);
    }
}

} // namespace

VoxelDestructionSystem::VoxelDestructionSystem(const VoxelDestructionConfig& config)
    : m_Config(config)
{
}

void VoxelDestructionSystem::BindWorld(std::uint64_t worldId, const Mathematics::Vector3& worldOrigin)
{
    m_BoundWorldId = worldId;
    m_WorldOrigin = worldOrigin;
}

void VoxelDestructionSystem::Configure(const VoxelDestructionConfig& config)
{
    m_Config = config;
}

void VoxelDestructionSystem::SetDebrisCallback(VoxelDebrisCallback callback)
{
    m_DebrisCallback = std::move(callback);
}

VoxImportResult VoxelDestructionSystem::ImportVoxFile(const std::filesystem::path& path,
                                                      const VoxChunkImportOptions& options,
                                                      bool markDirty)
{
    VoxImportResult imported = ImportVoxFromFile(path);
    if (!imported.Success)
        return imported;

    const VoxChunkBuildResult chunks = BuildChunksFromVoxModel(imported.Model, options);
    m_Volume.LoadFromVoxBuildResult(chunks, markDirty);
    return imported;
}

void VoxelDestructionSystem::QueueCarve(const VoxelDestructionCarveRequest& request)
{
    m_PendingCarves.push_back(request);
}

void VoxelDestructionSystem::QueueCarveSphere(const Mathematics::Vector3& worldCenter,
                                              float radius,
                                              bool splitFloatingIslands)
{
    VoxelDestructionCarveRequest request{};
    request.Primitive = VoxelPrimitive::MakeSphere(worldCenter - m_WorldOrigin, radius);
    request.SplitFloatingIslands = splitFloatingIslands;
    m_PendingCarves.push_back(request);
}

void VoxelDestructionSystem::QueueCarveBox(const Mathematics::Vector3& worldCenter,
                                           const Mathematics::Vector3& halfExtents,
                                           bool splitFloatingIslands)
{
    VoxelDestructionCarveRequest request{};
    request.Primitive = VoxelPrimitive::MakeBox(worldCenter - m_WorldOrigin, halfExtents);
    request.SplitFloatingIslands = splitFloatingIslands;
    m_PendingCarves.push_back(request);
}

void VoxelDestructionSystem::QueueCarveCapsule(const Mathematics::Vector3& worldStart,
                                               const Mathematics::Vector3& worldEnd,
                                               float radius,
                                               bool splitFloatingIslands)
{
    VoxelDestructionCarveRequest request{};
    request.Primitive = VoxelPrimitive::MakeCapsule(
        worldStart - m_WorldOrigin,
        worldEnd - m_WorldOrigin,
        radius);
    request.SplitFloatingIslands = splitFloatingIslands;
    m_PendingCarves.push_back(request);
}

void VoxelDestructionSystem::ClearPendingCarves()
{
    m_PendingCarves.clear();
}

bool VoxelDestructionSystem::HasScheduledWork(ECS::World& world)
{
    if (m_BoundWorldId != 0u && m_BoundWorldId != world.GetWorldId())
        return false;
    if (!m_PendingCarves.empty() || m_Volume.PendingRemeshCount() != 0u)
        return true;
    return world.Query<ECS::Read<Components::VoxelDestructionComponent>>().Count() != 0u;
}

void VoxelDestructionSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (m_BoundWorldId == 0u)
        m_BoundWorldId = world.GetWorldId();
    else if (m_BoundWorldId != world.GetWorldId())
        return;

    world.Query<ECS::Read<Components::VoxelDestructionComponent>>().Each(
        [&](ECS::EntityHandle /*entity*/, const Components::VoxelDestructionComponent& component)
        {
            m_Config.Budget.MaxChunksPerTick = component.MaxRemeshChunksPerTick;
            m_Config.Budget.MaxTimePerTick = std::chrono::microseconds{component.MaxRemeshTimeMicros};
            m_Config.GroundY = component.GroundY;
            m_Config.MaxSplitVisitedVoxels = component.MaxSplitVisitedVoxels;
            m_Config.SplitFloatingIslandsOnCarve = component.SplitFloatingIslandsOnCarve;
            m_Config.DetachFloatingIslands = component.DetachFloatingIslands;
            m_Config.TreatRegionBoundaryAsAnchored = component.TreatRegionBoundaryAsAnchored;
        });

    (void)Tick(deltaTime);
}

VoxelDestructionTickResult VoxelDestructionSystem::Tick(float deltaTime)
{
    VoxelDestructionTickResult result{};
    if (!std::isfinite(deltaTime) || deltaTime < 0.0f)
        return result;

    std::vector<VoxelDestructionCarveRequest> carvesToRun;
    carvesToRun.swap(m_PendingCarves);

    FlatSet<VoxelChunkCoord> seenDirtyChunks;
    for (const VoxelDestructionCarveRequest& request : carvesToRun)
    {
        const CarveResult carve = m_Volume.CarvePrimitive(request.Primitive);
        ++result.CarvesProcessed;
        result.TotalCarvedVoxels += carve.CarvedCount();
        result.EmissiveRemovedCount += carve.EmissiveRemovedCount;
        AppendUniqueChunks(carve.DirtyChunks, seenDirtyChunks, result.DirtyChunks);

        const bool shouldSplit = request.SplitFloatingIslands || m_Config.SplitFloatingIslandsOnCarve;
        if (!shouldSplit)
            continue;

        Mathematics::Vector3Int regionMin{};
        Mathematics::Vector3Int regionMax{};
        if (!ComputeSplitBounds(carve, request, regionMin, regionMax))
            continue;

        IslandSplitOptions splitOptions{};
        splitOptions.RegionMin = regionMin;
        splitOptions.RegionMax = regionMax;
        splitOptions.GroundY = m_Config.GroundY;
        splitOptions.TreatRegionBoundaryAsAnchored = m_Config.TreatRegionBoundaryAsAnchored;
        splitOptions.DetachFromVolume = m_Config.DetachFloatingIslands;
        splitOptions.MaxVisitedVoxels = m_Config.MaxSplitVisitedVoxels;
        splitOptions.DensityForMaterial = m_Config.DensityForMaterial;
        splitOptions.IsAnchored = m_Config.IsAnchored;

        const IslandSplitResult split = SplitFloatingIslands(m_Volume, splitOptions);
        result.SplitHitVisitCap = result.SplitHitVisitCap || split.HitVisitCap;
        AppendUniqueChunks(split.DirtyChunks, seenDirtyChunks, result.DirtyChunks);

        for (const VoxelIslandDescriptor& island : split.FloatingIslands)
        {
            ++result.FloatingIslandsEmitted;
            if (m_DebrisCallback)
                m_DebrisCallback(island);
        }
    }

    result.Remesh = m_Volume.TickRemesh(m_Config.Budget);
    return result;
}

void VoxelDestructionSystem::Clear()
{
    m_PendingCarves.clear();
    m_Volume.Clear();
}

} // namespace GameEngine::VoxelWorld
