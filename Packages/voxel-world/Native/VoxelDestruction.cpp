#include "VoxelDestruction.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::VoxelWorld
{
namespace
{

std::int32_t FloorDiv(std::int32_t value, std::int32_t divisor) noexcept
{
    std::int32_t quotient = value / divisor;
    const std::int32_t remainder = value % divisor;
    if (remainder != 0 && ((remainder < 0) != (divisor < 0)))
        --quotient;
    return quotient;
}

bool IsVoxelInsidePrimitive(const VoxelPrimitive& primitive, const Mathematics::Vector3& cellCenter) noexcept
{
    switch (primitive.Type)
    {
    case PrimitiveType::Sphere:
    {
        const float radius = std::max(0.0f, primitive.Radius);
        const Mathematics::Vector3 delta = cellCenter - primitive.CenterOrStart;
        return delta.LengthSquared() <= radius * radius;
    }
    case PrimitiveType::Box:
    {
        const Mathematics::Vector3 delta = cellCenter - primitive.CenterOrStart;
        const float halfX = std::max(0.0f, primitive.HalfExtentsOrEnd.x);
        const float halfY = std::max(0.0f, primitive.HalfExtentsOrEnd.y);
        const float halfZ = std::max(0.0f, primitive.HalfExtentsOrEnd.z);
        return std::abs(delta.x) <= halfX &&
               std::abs(delta.y) <= halfY &&
               std::abs(delta.z) <= halfZ;
    }
    case PrimitiveType::Capsule:
    {
        const float radius = std::max(0.0f, primitive.Radius);
        const Mathematics::Vector3 pointOffset = cellCenter - primitive.CenterOrStart;
        const Mathematics::Vector3 segment = primitive.HalfExtentsOrEnd - primitive.CenterOrStart;
        const float segmentLengthSq = Mathematics::Vector3::Dot(segment, segment);
        const float projection = segmentLengthSq > 1e-8f
            ? std::clamp(Mathematics::Vector3::Dot(pointOffset, segment) / segmentLengthSq, 0.0f, 1.0f)
            : 0.0f;
        const Mathematics::Vector3 closestDelta = pointOffset - segment * projection;
        return closestDelta.LengthSquared() <= radius * radius;
    }
    }
    return false;
}

void ComputePrimitiveVoxelBounds(const VoxelPrimitive& primitive,
                                 Mathematics::Vector3Int& outMin,
                                 Mathematics::Vector3Int& outMax) noexcept
{
    Mathematics::Vector3 worldMin{};
    Mathematics::Vector3 worldMax{};

    switch (primitive.Type)
    {
    case PrimitiveType::Sphere:
    {
        const float radius = std::max(0.0f, primitive.Radius);
        const Mathematics::Vector3 extent(radius, radius, radius);
        worldMin = primitive.CenterOrStart - extent;
        worldMax = primitive.CenterOrStart + extent;
        break;
    }
    case PrimitiveType::Box:
    {
        const Mathematics::Vector3 extent(
            std::max(0.0f, primitive.HalfExtentsOrEnd.x),
            std::max(0.0f, primitive.HalfExtentsOrEnd.y),
            std::max(0.0f, primitive.HalfExtentsOrEnd.z));
        worldMin = primitive.CenterOrStart - extent;
        worldMax = primitive.CenterOrStart + extent;
        break;
    }
    case PrimitiveType::Capsule:
    {
        const float radius = std::max(0.0f, primitive.Radius);
        const Mathematics::Vector3 extent(radius, radius, radius);
        worldMin = Mathematics::Vector3(
            std::min(primitive.CenterOrStart.x, primitive.HalfExtentsOrEnd.x),
            std::min(primitive.CenterOrStart.y, primitive.HalfExtentsOrEnd.y),
            std::min(primitive.CenterOrStart.z, primitive.HalfExtentsOrEnd.z)) - extent;
        worldMax = Mathematics::Vector3(
            std::max(primitive.CenterOrStart.x, primitive.HalfExtentsOrEnd.x),
            std::max(primitive.CenterOrStart.y, primitive.HalfExtentsOrEnd.y),
            std::max(primitive.CenterOrStart.z, primitive.HalfExtentsOrEnd.z)) + extent;
        break;
    }
    }

    outMin = Mathematics::Vector3Int(
        static_cast<std::int32_t>(std::floor(worldMin.x)),
        static_cast<std::int32_t>(std::floor(worldMin.y)),
        static_cast<std::int32_t>(std::floor(worldMin.z)));
    outMax = Mathematics::Vector3Int(
        static_cast<std::int32_t>(std::ceil(worldMax.x)),
        static_cast<std::int32_t>(std::ceil(worldMax.y)),
        static_cast<std::int32_t>(std::ceil(worldMax.z)));
}

void AppendUniqueCoord(std::vector<VoxelChunkCoord>& coords, VoxelChunkCoord coord)
{
    if (std::find(coords.begin(), coords.end(), coord) == coords.end())
        coords.push_back(coord);
}

} // namespace

void VoxelDestructionVolume::Clear()
{
    m_Chunks.clear();
    m_ChunkMeshes.clear();
    m_DirtyQueue.clear();
    m_DirtySet.clear();
}

void VoxelDestructionVolume::InsertChunk(VoxelChunk chunk, bool markDirty)
{
    const VoxelChunkCoord coord = chunk.GetCoord();
    m_Chunks.insert_or_assign(coord, std::move(chunk));
    if (markDirty)
        MarkChunkDirty(coord);
}

void VoxelDestructionVolume::LoadFromVoxBuildResult(const VoxChunkBuildResult& imported, bool markDirty)
{
    for (const auto& [coord, chunk] : imported.Chunks)
        InsertChunk(chunk, markDirty);

    if (!m_LightVolume)
        return;

    for (const auto& [coord, chunk] : imported.Chunks)
    {
        const int baseX = coord.X * kChunkSize - m_LightOrigin.X;
        const int baseY = coord.Y * kChunkSize - m_LightOrigin.Y;
        const int baseZ = coord.Z * kChunkSize - m_LightOrigin.Z;
        for (int localZ = 0; localZ < kChunkSize; ++localZ)
        {
            for (int localY = 0; localY < kChunkSize; ++localY)
            {
                for (int localX = 0; localX < kChunkSize; ++localX)
                {
                    const int lightX = baseX + localX;
                    const int lightY = baseY + localY;
                    const int lightZ = baseZ + localZ;
                    if (!m_LightVolume->IsInBounds(lightX, lightY, lightZ))
                        continue;
                    const VoxelMaterialId material = chunk.Get(localX, localY, localZ);
                    if (material == kMaterialEmissive)
                        m_LightVolume->SetOpaque(lightX, lightY, lightZ, false);
                    else
                        m_LightVolume->SetOpaque(lightX, lightY, lightZ, material != kMaterialAir);
                }
            }
        }
    }

    std::vector<Mathematics::Vector3Int> localEmissivePositions;
    localEmissivePositions.reserve(imported.EmissivePositions.size());
    for (const Mathematics::Vector3Int& worldPos : imported.EmissivePositions)
    {
        localEmissivePositions.emplace_back(
            worldPos.X - m_LightOrigin.X,
            worldPos.Y - m_LightOrigin.Y,
            worldPos.Z - m_LightOrigin.Z);
    }
    if (!localEmissivePositions.empty())
        m_LightVolume->InjectEmissiveCluster(localEmissivePositions, m_EmissiveColor);
}

VoxelChunk* VoxelDestructionVolume::GetChunkMutable(VoxelChunkCoord coord)
{
    const auto chunkIt = m_Chunks.find(coord);
    return chunkIt != m_Chunks.end() ? &chunkIt->second : nullptr;
}

const VoxelChunk* VoxelDestructionVolume::GetChunk(VoxelChunkCoord coord) const
{
    const auto chunkIt = m_Chunks.find(coord);
    return chunkIt != m_Chunks.end() ? &chunkIt->second : nullptr;
}

void VoxelDestructionVolume::WorldToChunkAndLocal(const Mathematics::Vector3Int& worldPos,
                                                  VoxelChunkCoord& outChunkCoord,
                                                  Mathematics::Vector3Int& outLocalCoord) noexcept
{
    outChunkCoord = {
        FloorDiv(worldPos.X, kChunkSize),
        FloorDiv(worldPos.Y, kChunkSize),
        FloorDiv(worldPos.Z, kChunkSize)
    };
    outLocalCoord = {
        worldPos.X - outChunkCoord.X * kChunkSize,
        worldPos.Y - outChunkCoord.Y * kChunkSize,
        worldPos.Z - outChunkCoord.Z * kChunkSize
    };
}

VoxelMaterialId VoxelDestructionVolume::GetVoxel(const Mathematics::Vector3Int& worldPos) const noexcept
{
    VoxelChunkCoord chunkCoord{};
    Mathematics::Vector3Int localCoord{};
    WorldToChunkAndLocal(worldPos, chunkCoord, localCoord);

    const auto chunkIt = m_Chunks.find(chunkCoord);
    if (chunkIt == m_Chunks.end())
        return kMaterialAir;
    return chunkIt->second.Get(localCoord.X, localCoord.Y, localCoord.Z);
}

bool VoxelDestructionVolume::SetVoxel(const Mathematics::Vector3Int& worldPos,
                                      VoxelMaterialId material,
                                      bool createChunkIfMissing,
                                      std::vector<VoxelChunkCoord>* outDirtyChunks)
{
    VoxelChunkCoord chunkCoord{};
    Mathematics::Vector3Int localCoord{};
    WorldToChunkAndLocal(worldPos, chunkCoord, localCoord);

    auto chunkIt = m_Chunks.find(chunkCoord);
    if (chunkIt == m_Chunks.end())
    {
        if (!createChunkIfMissing || material == kMaterialAir)
            return false;
        chunkIt = m_Chunks.emplace(chunkCoord, VoxelChunk(chunkCoord)).first;
    }

    const VoxelMaterialId previous = chunkIt->second.Get(localCoord.X, localCoord.Y, localCoord.Z);
    if (previous == material)
        return false;

    chunkIt->second.Set(localCoord.X, localCoord.Y, localCoord.Z, material);
    MarkChunkAndNeighborsDirty(chunkCoord, localCoord, outDirtyChunks);
    SyncVoxelToLightVolume(worldPos, previous, material);
    return true;
}

void VoxelDestructionVolume::AttachLightVolume(VoxelLightVolume* lightVolume,
                                               const Mathematics::Vector3Int& lightOrigin,
                                               LightColor emissiveColor)
{
    m_LightVolume = lightVolume;
    m_LightOrigin = lightOrigin;
    m_EmissiveColor = emissiveColor;
}

void VoxelDestructionVolume::SyncLightVolumeFromChunks()
{
    if (!m_LightVolume)
        return;

    m_LightVolume->Clear(false);
    std::vector<Mathematics::Vector3Int> emissivePositions;

    for (const auto& [coord, chunk] : m_Chunks)
    {
        const int baseX = coord.X * kChunkSize - m_LightOrigin.X;
        const int baseY = coord.Y * kChunkSize - m_LightOrigin.Y;
        const int baseZ = coord.Z * kChunkSize - m_LightOrigin.Z;

        for (int localZ = 0; localZ < kChunkSize; ++localZ)
        {
            for (int localY = 0; localY < kChunkSize; ++localY)
            {
                for (int localX = 0; localX < kChunkSize; ++localX)
                {
                    const int lightX = baseX + localX;
                    const int lightY = baseY + localY;
                    const int lightZ = baseZ + localZ;
                    if (!m_LightVolume->IsInBounds(lightX, lightY, lightZ))
                        continue;

                    const VoxelMaterialId material = chunk.Get(localX, localY, localZ);
                    if (material == kMaterialEmissive)
                    {
                        emissivePositions.emplace_back(lightX, lightY, lightZ);
                    }
                    else if (material != kMaterialAir)
                    {
                        m_LightVolume->SetOpaque(lightX, lightY, lightZ, true);
                    }
                }
            }
        }
    }

    if (!emissivePositions.empty())
        m_LightVolume->InjectEmissiveCluster(emissivePositions, m_EmissiveColor);
    m_LightVolume->RecomputeAll();
}

CarveResult VoxelDestructionVolume::CarvePrimitive(const VoxelPrimitive& primitive)
{
    CarveResult result;
    if (m_Chunks.empty())
        return result;

    Mathematics::Vector3Int minVoxel{};
    Mathematics::Vector3Int maxVoxel{};
    ComputePrimitiveVoxelBounds(primitive, minVoxel, maxVoxel);

    const VoxelChunkCoord minChunk{
        FloorDiv(minVoxel.X, kChunkSize),
        FloorDiv(minVoxel.Y, kChunkSize),
        FloorDiv(minVoxel.Z, kChunkSize)
    };
    const VoxelChunkCoord maxChunk{
        FloorDiv(maxVoxel.X, kChunkSize),
        FloorDiv(maxVoxel.Y, kChunkSize),
        FloorDiv(maxVoxel.Z, kChunkSize)
    };

    for (auto& [coord, chunk] : m_Chunks)
    {
        if (coord.X < minChunk.X || coord.X > maxChunk.X ||
            coord.Y < minChunk.Y || coord.Y > maxChunk.Y ||
            coord.Z < minChunk.Z || coord.Z > maxChunk.Z)
        {
            continue;
        }

        const int chunkOriginX = coord.X * kChunkSize;
        const int chunkOriginY = coord.Y * kChunkSize;
        const int chunkOriginZ = coord.Z * kChunkSize;

        const int startX = std::max(0, minVoxel.X - chunkOriginX);
        const int endX = std::min(kChunkSize - 1, maxVoxel.X - chunkOriginX);
        const int startY = std::max(0, minVoxel.Y - chunkOriginY);
        const int endY = std::min(kChunkSize - 1, maxVoxel.Y - chunkOriginY);
        const int startZ = std::max(0, minVoxel.Z - chunkOriginZ);
        const int endZ = std::min(kChunkSize - 1, maxVoxel.Z - chunkOriginZ);

        for (int localZ = startZ; localZ <= endZ; ++localZ)
        {
            const int worldZ = chunkOriginZ + localZ;
            for (int localY = startY; localY <= endY; ++localY)
            {
                const int worldY = chunkOriginY + localY;
                for (int localX = startX; localX <= endX; ++localX)
                {
                    const int worldX = chunkOriginX + localX;
                    const VoxelMaterialId previous = chunk.Get(localX, localY, localZ);
                    if (previous == kMaterialAir)
                        continue;

                    const Mathematics::Vector3 cellCenter(
                        static_cast<float>(worldX) + 0.5f,
                        static_cast<float>(worldY) + 0.5f,
                        static_cast<float>(worldZ) + 0.5f);
                    if (!IsVoxelInsidePrimitive(primitive, cellCenter))
                        continue;

                    const Mathematics::Vector3Int worldPos(worldX, worldY, worldZ);
                    chunk.Set(localX, localY, localZ, kMaterialAir);

                    result.CarvedVoxels.push_back(CarvedVoxelRecord{worldPos, previous});
                    result.AffectedBounds.Expand(Mathematics::Vector3(
                        static_cast<float>(worldX),
                        static_cast<float>(worldY),
                        static_cast<float>(worldZ)));
                    result.AffectedBounds.Expand(Mathematics::Vector3(
                        static_cast<float>(worldX + 1),
                        static_cast<float>(worldY + 1),
                        static_cast<float>(worldZ + 1)));
                    if (previous == kMaterialEmissive)
                        ++result.EmissiveRemovedCount;

                    MarkChunkAndNeighborsDirty(coord, Mathematics::Vector3Int(localX, localY, localZ), &result.DirtyChunks);
                    SyncVoxelToLightVolume(worldPos, previous, kMaterialAir);
                }
            }
        }
    }

    return result;
}

CarveResult VoxelDestructionVolume::CarveSphere(const Mathematics::Vector3& center, float radius)
{
    return CarvePrimitive(VoxelPrimitive::MakeSphere(center, radius));
}

CarveResult VoxelDestructionVolume::CarveBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents)
{
    return CarvePrimitive(VoxelPrimitive::MakeBox(center, halfExtents));
}

CarveResult VoxelDestructionVolume::CarveCapsule(const Mathematics::Vector3& start, const Mathematics::Vector3& end, float radius)
{
    return CarvePrimitive(VoxelPrimitive::MakeCapsule(start, end, radius));
}

void VoxelDestructionVolume::MarkChunkDirty(VoxelChunkCoord coord)
{
    if (m_Chunks.find(coord) == m_Chunks.end())
        return;
    if (m_DirtySet.insert(coord).second)
        m_DirtyQueue.push_back(coord);
}

void VoxelDestructionVolume::ClearDirtyQueue()
{
    m_DirtyQueue.clear();
    m_DirtySet.clear();
}

RemeshTickResult VoxelDestructionVolume::TickRemesh(const RemeshBudget& budget)
{
    RemeshTickResult result;
    const auto startTime = std::chrono::steady_clock::now();

    std::size_t consumedCount = 0;
    while (consumedCount < m_DirtyQueue.size())
    {
        if (result.RemeshedChunks.size() >= budget.MaxChunksPerTick)
            break;

        if (budget.MaxTimePerTick.count() > 0 && !result.RemeshedChunks.empty())
        {
            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - startTime);
            if (elapsed >= budget.MaxTimePerTick)
                break;
        }

        const VoxelChunkCoord coord = m_DirtyQueue[consumedCount++];
        m_DirtySet.erase(coord);

        const auto chunkIt = m_Chunks.find(coord);
        if (chunkIt == m_Chunks.end())
            continue;

        VoxelChunkNeighbors neighbors;
        neighbors.NegX = GetChunk({coord.X - 1, coord.Y, coord.Z});
        neighbors.PosX = GetChunk({coord.X + 1, coord.Y, coord.Z});
        neighbors.NegY = GetChunk({coord.X, coord.Y - 1, coord.Z});
        neighbors.PosY = GetChunk({coord.X, coord.Y + 1, coord.Z});
        neighbors.NegZ = GetChunk({coord.X, coord.Y, coord.Z - 1});
        neighbors.PosZ = GetChunk({coord.X, coord.Y, coord.Z + 1});

        m_ChunkMeshes.insert_or_assign(coord, MeshChunkGreedy(chunkIt->second, &neighbors));
        result.RemeshedChunks.push_back(coord);
    }

    if (consumedCount > 0u)
    {
        m_DirtyQueue.erase(m_DirtyQueue.begin(),
                           m_DirtyQueue.begin() + static_cast<std::ptrdiff_t>(consumedCount));
    }

    result.PendingRemaining = m_DirtyQueue.size();
    result.Elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - startTime);
    return result;
}

const VoxelMesh* VoxelDestructionVolume::GetChunkMesh(VoxelChunkCoord coord) const
{
    const auto meshIt = m_ChunkMeshes.find(coord);
    return meshIt != m_ChunkMeshes.end() ? &meshIt->second : nullptr;
}

void VoxelDestructionVolume::MarkChunkAndNeighborsDirty(VoxelChunkCoord coord,
                                                        const Mathematics::Vector3Int& localCoord,
                                                        std::vector<VoxelChunkCoord>* outDirtyChunks)
{
    MarkChunkDirty(coord);
    if (outDirtyChunks)
        AppendUniqueCoord(*outDirtyChunks, coord);

    const auto touchNeighbor = [this, outDirtyChunks](VoxelChunkCoord neighborCoord) {
        if (m_Chunks.find(neighborCoord) == m_Chunks.end())
            return;
        MarkChunkDirty(neighborCoord);
        if (outDirtyChunks)
            AppendUniqueCoord(*outDirtyChunks, neighborCoord);
    };

    if (localCoord.X == 0)
        touchNeighbor({coord.X - 1, coord.Y, coord.Z});
    else if (localCoord.X == kChunkSize - 1)
        touchNeighbor({coord.X + 1, coord.Y, coord.Z});

    if (localCoord.Y == 0)
        touchNeighbor({coord.X, coord.Y - 1, coord.Z});
    else if (localCoord.Y == kChunkSize - 1)
        touchNeighbor({coord.X, coord.Y + 1, coord.Z});

    if (localCoord.Z == 0)
        touchNeighbor({coord.X, coord.Y, coord.Z - 1});
    else if (localCoord.Z == kChunkSize - 1)
        touchNeighbor({coord.X, coord.Y, coord.Z + 1});
}

void VoxelDestructionVolume::SyncVoxelToLightVolume(const Mathematics::Vector3Int& worldPos,
                                                    VoxelMaterialId previousMaterial,
                                                    VoxelMaterialId nextMaterial)
{
    if (!m_LightVolume)
        return;

    const int lightX = worldPos.X - m_LightOrigin.X;
    const int lightY = worldPos.Y - m_LightOrigin.Y;
    const int lightZ = worldPos.Z - m_LightOrigin.Z;
    if (!m_LightVolume->IsInBounds(lightX, lightY, lightZ))
        return;

    if (nextMaterial == kMaterialEmissive)
    {
        m_LightVolume->InjectEmissiveVoxel(lightX, lightY, lightZ, m_EmissiveColor);
    }
    else if (previousMaterial == kMaterialEmissive)
    {
        m_LightVolume->RemoveEmissiveVoxel(lightX, lightY, lightZ, nextMaterial != kMaterialAir);
    }
    else
    {
        m_LightVolume->SetOpaque(lightX, lightY, lightZ, nextMaterial != kMaterialAir);
    }
}

} // namespace GameEngine::VoxelWorld
