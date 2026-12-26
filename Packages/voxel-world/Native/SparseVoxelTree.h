#pragma once

#include "Mathematics/Vector3.h"
#include "VoxelChunk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::VoxelWorld
{

constexpr int kSvtBranchFactor = 4;
constexpr int kSvtChildCount = kSvtBranchFactor * kSvtBranchFactor * kSvtBranchFactor;

struct SvtNode
{
    std::uint64_t ChildMask = 0;
    std::uint32_t FirstChildIndex = 0;
    std::uint16_t IsLeaf = 0;
    VoxelMaterialId UniformMaterial = kMaterialAir;
};

struct SvtRayHit
{
    bool Hit = false;
    float Distance = 0.0f;
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{};
    int VoxelX = 0;
    int VoxelY = 0;
    int VoxelZ = 0;
    VoxelMaterialId Material = kMaterialAir;
    std::uint32_t Steps = 0;
};

struct SvtRayBatchStats
{
    std::size_t TotalRays = 0;
    std::size_t Hits = 0;
    std::size_t ExactMatches = 0;
    float HitRatePercent = 0.0f;
    float AverageSteps = 0.0f;
};

// Clean-room compact 4x4x4 sparse voxel tree (64-bit occupancy mask per node)
// with hierarchical stack/recursive DDA raymarching.
class SparseVoxelTree
{
public:
    SparseVoxelTree() = default;

    void Clear();
    void BuildFromChunk(const VoxelChunk& chunk);
    void BuildFromDense(std::uint32_t sizeX,
                        std::uint32_t sizeY,
                        std::uint32_t sizeZ,
                        std::span<const VoxelMaterialId> voxels);

    bool IsEmpty() const noexcept { return m_Nodes.empty(); }
    std::uint32_t GetDepth() const noexcept { return m_Depth; }
    std::uint32_t GetGridExtent() const noexcept { return m_GridExtent; }
    std::size_t CountNodes() const noexcept { return m_Nodes.size(); }
    std::size_t CountLeafNodes() const noexcept { return m_LeafMaterials.size(); }
    std::size_t CountSolidVoxels() const noexcept { return m_SolidVoxelCount; }
    std::size_t MemoryBytes() const noexcept;

    bool IsOccupied(int x, int y, int z) const noexcept;
    VoxelMaterialId GetMaterial(int x, int y, int z) const noexcept;

    SvtRayHit Raycast(const Mathematics::Vector3& origin,
                      const Mathematics::Vector3& direction,
                      float maxDistance = 1024.0f) const;

private:
    using LeafMaterialBlock = std::array<VoxelMaterialId, kSvtChildCount>;

    bool BuildRecursive(std::uint32_t sizeX,
                        std::uint32_t sizeY,
                        std::uint32_t sizeZ,
                        std::span<const VoxelMaterialId> voxels,
                        std::uint32_t originX,
                        std::uint32_t originY,
                        std::uint32_t originZ,
                        std::uint32_t nodeExtent,
                        SvtNode& outNode);

    bool RaycastNode(std::uint32_t nodeIndex,
                     int nodeOriginX,
                     int nodeOriginY,
                     int nodeOriginZ,
                     int nodeExtent,
                     const Mathematics::Vector3& origin,
                     const Mathematics::Vector3& direction,
                     float tEnter,
                     float tExit,
                     int entryAxis,
                     float entrySign,
                     SvtRayHit& outHit) const;

    std::vector<SvtNode> m_Nodes;
    std::vector<LeafMaterialBlock> m_LeafMaterials;
    std::uint32_t m_RootIndex = 0;
    std::uint32_t m_Depth = 0;
    std::uint32_t m_GridExtent = 0;
    std::size_t m_SolidVoxelCount = 0;
};

// Brute-force uniform grid DDA reference raymarcher used for exact verification against SVT.
SvtRayHit RaycastBruteForceDda(const VoxelChunk& chunk,
                               const Mathematics::Vector3& origin,
                               const Mathematics::Vector3& direction,
                               float maxDistance = 1024.0f);

// Casts a diagnostic grid of rays against the SVT (and optionally compares against brute-force DDA).
SvtRayBatchStats CastDiagnosticRayBatch(const SparseVoxelTree& tree,
                                        const VoxelChunk* referenceChunk = nullptr,
                                        int gridResolution = 8);

} // namespace GameEngine::VoxelWorld
