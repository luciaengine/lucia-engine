#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector3Int.h"
#include "Types/Types.h"
#include "VoxImporter.h"
#include "VoxelChunk.h"
#include "VoxelLighting.h"
#include "VoxelRemesh.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace GameEngine::VoxelWorld
{

struct CarvedVoxelRecord
{
    Mathematics::Vector3Int WorldPosition{};
    VoxelMaterialId PreviousMaterial = kMaterialAir;
};

struct CarveResult
{
    std::vector<CarvedVoxelRecord> CarvedVoxels;
    std::vector<VoxelChunkCoord> DirtyChunks;
    Mathematics::AABB AffectedBounds = Mathematics::AABB::Empty();
    std::size_t EmissiveRemovedCount = 0;

    std::size_t CarvedCount() const noexcept { return CarvedVoxels.size(); }
};

struct RemeshBudget
{
    std::size_t MaxChunksPerTick = 4;
    std::chrono::microseconds MaxTimePerTick{0};
};

struct RemeshTickResult
{
    std::vector<VoxelChunkCoord> RemeshedChunks;
    std::size_t PendingRemaining = 0;
    std::chrono::microseconds Elapsed{0};
};

/// Mutable multi-chunk voxel volume with primitive carving, hitch-budgeted greedy remeshing,
/// and optional emissive/opacity synchronization into a VoxelLightVolume.
class VoxelDestructionVolume
{
public:
    VoxelDestructionVolume() = default;

    void Clear();

    void InsertChunk(VoxelChunk chunk, bool markDirty = true);
    void LoadFromVoxBuildResult(const VoxChunkBuildResult& imported, bool markDirty = true);

    VoxelChunk* GetChunkMutable(VoxelChunkCoord coord);
    const VoxelChunk* GetChunk(VoxelChunkCoord coord) const;
    std::size_t ChunkCount() const noexcept { return m_Chunks.size(); }

    VoxelMaterialId GetVoxel(const Mathematics::Vector3Int& worldPos) const noexcept;
    bool SetVoxel(const Mathematics::Vector3Int& worldPos,
                  VoxelMaterialId material,
                  bool createChunkIfMissing = false,
                  std::vector<VoxelChunkCoord>* outDirtyChunks = nullptr);

    void AttachLightVolume(VoxelLightVolume* lightVolume,
                           const Mathematics::Vector3Int& lightOrigin = {},
                           LightColor emissiveColor = kDefaultEmissiveLight);
    void SyncLightVolumeFromChunks();

    CarveResult CarvePrimitive(const VoxelPrimitive& primitive);
    CarveResult CarveSphere(const Mathematics::Vector3& center, float radius);
    CarveResult CarveBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents);
    CarveResult CarveCapsule(const Mathematics::Vector3& start, const Mathematics::Vector3& end, float radius);

    void MarkChunkDirty(VoxelChunkCoord coord);
    void ClearDirtyQueue();
    std::size_t PendingRemeshCount() const noexcept { return m_DirtyQueue.size(); }
    RemeshTickResult TickRemesh(const RemeshBudget& budget = {});
    const VoxelMesh* GetChunkMesh(VoxelChunkCoord coord) const;

    static void WorldToChunkAndLocal(const Mathematics::Vector3Int& worldPos,
                                     VoxelChunkCoord& outChunkCoord,
                                     Mathematics::Vector3Int& outLocalCoord) noexcept;

private:
    void MarkChunkAndNeighborsDirty(VoxelChunkCoord coord,
                                    const Mathematics::Vector3Int& localCoord,
                                    std::vector<VoxelChunkCoord>* outDirtyChunks);
    void SyncVoxelToLightVolume(const Mathematics::Vector3Int& worldPos,
                                VoxelMaterialId previousMaterial,
                                VoxelMaterialId nextMaterial);

    FastHashMap<VoxelChunkCoord, VoxelChunk, VoxelChunkCoordHash> m_Chunks;
    FastHashMap<VoxelChunkCoord, VoxelMesh, VoxelChunkCoordHash> m_ChunkMeshes;
    std::vector<VoxelChunkCoord> m_DirtyQueue;
    FastHashSet<VoxelChunkCoord, VoxelChunkCoordHash> m_DirtySet;

    VoxelLightVolume* m_LightVolume = nullptr;
    Mathematics::Vector3Int m_LightOrigin{};
    LightColor m_EmissiveColor = kDefaultEmissiveLight;
};

} // namespace GameEngine::VoxelWorld
