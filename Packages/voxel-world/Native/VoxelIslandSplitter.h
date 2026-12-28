#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector3Int.h"
#include "VoxelChunk.h"
#include "VoxelDestruction.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace GameEngine::VoxelWorld
{

struct IslandVoxel
{
    Mathematics::Vector3Int WorldPosition{};
    VoxelMaterialId Material = kMaterialAir;
};

struct VoxelIslandDescriptor
{
    std::vector<IslandVoxel> Voxels;
    Mathematics::Vector3 CenterOfMass{};
    float TotalMass = 0.0f;
    Mathematics::AABB WorldBounds = Mathematics::AABB::Empty();
    Mathematics::AABB LocalBounds = Mathematics::AABB::Empty();

    std::size_t VoxelCount() const noexcept { return Voxels.size(); }
};

struct IslandSplitOptions
{
    Mathematics::Vector3Int RegionMin{};
    Mathematics::Vector3Int RegionMax{};
    std::int32_t GroundY = 0;
    bool TreatRegionBoundaryAsAnchored = false;
    bool DetachFromVolume = true;
    std::size_t MaxVisitedVoxels = 65536;
    std::function<float(VoxelMaterialId)> DensityForMaterial;
    std::function<bool(const Mathematics::Vector3Int&, VoxelMaterialId)> IsAnchored;
};

struct IslandSplitResult
{
    std::vector<VoxelIslandDescriptor> FloatingIslands;
    std::size_t AnchoredComponentCount = 0;
    std::size_t VisitedVoxelCount = 0;
    bool HitVisitCap = false;
    std::vector<VoxelChunkCoord> DirtyChunks;
};

/// Performs 3D 6-connected flood-fill within a bounded integer region to find and optionally
/// detach floating voxel islands as rigid-body debris descriptors.
IslandSplitResult SplitFloatingIslands(VoxelDestructionVolume& volume,
                                       const IslandSplitOptions& options);

} // namespace GameEngine::VoxelWorld
