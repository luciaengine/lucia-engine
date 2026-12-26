#include "SparseVoxelTree.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace GameEngine::VoxelWorld
{
namespace
{

constexpr std::uint32_t kInvalidNode = std::numeric_limits<std::uint32_t>::max();

constexpr int ChildBitIndex(int x, int y, int z) noexcept
{
    return x | (y << 2) | (z << 4);
}

std::uint32_t NextPowerOfFour(std::uint32_t value) noexcept
{
    std::uint32_t extent = kSvtBranchFactor;
    while (extent < value && extent < (1u << 12))
        extent *= kSvtBranchFactor;
    return extent;
}

bool IntersectAabb(const Mathematics::Vector3& origin,
                   const Mathematics::Vector3& dir,
                   float boxMinX, float boxMinY, float boxMinZ,
                   float boxMaxX, float boxMaxY, float boxMaxZ,
                   float maxDistance,
                   float& outTEnter,
                   float& outTExit,
                   int& outEntryAxis,
                   float& outEntrySign) noexcept
{
    const float bMin[3] = {boxMinX, boxMinY, boxMinZ};
    const float bMax[3] = {boxMaxX, boxMaxY, boxMaxZ};

    float tMin = 0.0f;
    float tMax = maxDistance;
    int entryAxis = -1;
    float entrySign = 0.0f;

    for (int axis = 0; axis < 3; ++axis)
    {
        if (std::abs(dir[axis]) < 1e-8f)
        {
            if (origin[axis] < bMin[axis] || origin[axis] > bMax[axis])
                return false;
            continue;
        }

        const float invDir = 1.0f / dir[axis];
        float t1 = (bMin[axis] - origin[axis]) * invDir;
        float t2 = (bMax[axis] - origin[axis]) * invDir;
        float sign = -1.0f;
        if (t1 > t2)
        {
            std::swap(t1, t2);
            sign = 1.0f;
        }

        if (t1 > tMin)
        {
            tMin = t1;
            entryAxis = axis;
            entrySign = sign;
        }
        tMax = std::min(tMax, t2);
        if (tMin > tMax)
            return false;
    }

    outTEnter = tMin;
    outTExit = tMax;
    outEntryAxis = entryAxis;
    outEntrySign = entrySign;
    return tMax >= 0.0f;
}

Mathematics::Vector3 MakeFaceNormal(int axis, float sign) noexcept
{
    Mathematics::Vector3 normal(0.0f, 0.0f, 0.0f);
    if (axis >= 0 && axis < 3)
        normal[axis] = sign;
    return normal;
}

bool TryNormalizeDirection(const Mathematics::Vector3& input, Mathematics::Vector3& outUnit) noexcept
{
    if (!std::isfinite(input.x) || !std::isfinite(input.y) || !std::isfinite(input.z))
        return false;
    const float lenSq = input.LengthSquared();
    if (lenSq < 1e-12f)
        return false;
    outUnit = input * (1.0f / std::sqrt(lenSq));
    return true;
}

} // namespace

void SparseVoxelTree::Clear()
{
    m_Nodes.clear();
    m_LeafMaterials.clear();
    m_RootIndex = kInvalidNode;
    m_Depth = 0;
    m_GridExtent = 0;
    m_SolidVoxelCount = 0;
}

void SparseVoxelTree::BuildFromChunk(const VoxelChunk& chunk)
{
    BuildFromDense(kChunkSize, kChunkSize, kChunkSize, chunk.Data());
}

void SparseVoxelTree::BuildFromDense(std::uint32_t sizeX,
                                     std::uint32_t sizeY,
                                     std::uint32_t sizeZ,
                                     std::span<const VoxelMaterialId> voxels)
{
    Clear();
    const std::size_t expected = static_cast<std::size_t>(sizeX) * sizeY * sizeZ;
    if (expected == 0 || voxels.size() < expected)
        return;

    const std::uint32_t maxDim = std::max({sizeX, sizeY, sizeZ});
    m_GridExtent = NextPowerOfFour(maxDim);

    m_Depth = 0;
    for (std::uint32_t ext = m_GridExtent; ext > 1; ext /= kSvtBranchFactor)
        ++m_Depth;

    SvtNode rootNode;
    if (BuildRecursive(sizeX, sizeY, sizeZ, voxels, 0, 0, 0, m_GridExtent, rootNode))
    {
        m_RootIndex = static_cast<std::uint32_t>(m_Nodes.size());
        m_Nodes.push_back(rootNode);
    }
    else
    {
        m_Nodes.clear();
        m_LeafMaterials.clear();
        m_RootIndex = kInvalidNode;
    }
}

bool SparseVoxelTree::BuildRecursive(std::uint32_t sizeX,
                                     std::uint32_t sizeY,
                                     std::uint32_t sizeZ,
                                     std::span<const VoxelMaterialId> voxels,
                                     std::uint32_t originX,
                                     std::uint32_t originY,
                                     std::uint32_t originZ,
                                     std::uint32_t nodeExtent,
                                     SvtNode& outNode)
{
    if (originX >= sizeX || originY >= sizeY || originZ >= sizeZ)
        return false;

    if (nodeExtent == kSvtBranchFactor)
    {
        std::uint64_t mask = 0;
        LeafMaterialBlock materials{};
        VoxelMaterialId uniformMat = kMaterialAir;
        bool uniform = true;

        for (int z = 0; z < kSvtBranchFactor; ++z)
        {
            const std::uint32_t vz = originZ + static_cast<std::uint32_t>(z);
            if (vz >= sizeZ)
                continue;
            for (int y = 0; y < kSvtBranchFactor; ++y)
            {
                const std::uint32_t vy = originY + static_cast<std::uint32_t>(y);
                if (vy >= sizeY)
                    continue;
                for (int x = 0; x < kSvtBranchFactor; ++x)
                {
                    const std::uint32_t vx = originX + static_cast<std::uint32_t>(x);
                    if (vx >= sizeX)
                        continue;

                    const std::size_t idx = static_cast<std::size_t>(vx) +
                                            static_cast<std::size_t>(vy) * sizeX +
                                            static_cast<std::size_t>(vz) * sizeX * sizeY;
                    const VoxelMaterialId mat = voxels[idx];
                    if (mat == kMaterialAir)
                        continue;

                    const int bit = ChildBitIndex(x, y, z);
                    mask |= (1ULL << bit);
                    materials[static_cast<std::size_t>(bit)] = mat;
                    ++m_SolidVoxelCount;
                    if (uniformMat == kMaterialAir)
                        uniformMat = mat;
                    else if (uniformMat != mat)
                        uniform = false;
                }
            }
        }

        if (mask == 0)
            return false;

        const std::uint32_t leafIndex = static_cast<std::uint32_t>(m_LeafMaterials.size());
        m_LeafMaterials.push_back(materials);

        outNode.ChildMask = mask;
        outNode.FirstChildIndex = leafIndex;
        outNode.IsLeaf = 1;
        outNode.UniformMaterial = uniform ? uniformMat : kMaterialAir;
        return true;
    }

    const std::uint32_t childExtent = nodeExtent / kSvtBranchFactor;
    std::vector<SvtNode> packedChildren;
    std::uint64_t mask = 0;

    for (int z = 0; z < kSvtBranchFactor; ++z)
    {
        for (int y = 0; y < kSvtBranchFactor; ++y)
        {
            for (int x = 0; x < kSvtBranchFactor; ++x)
            {
                const std::uint32_t cx = originX + static_cast<std::uint32_t>(x) * childExtent;
                const std::uint32_t cy = originY + static_cast<std::uint32_t>(y) * childExtent;
                const std::uint32_t cz = originZ + static_cast<std::uint32_t>(z) * childExtent;
                SvtNode childNode;
                if (BuildRecursive(sizeX, sizeY, sizeZ, voxels, cx, cy, cz, childExtent, childNode))
                {
                    const int bit = ChildBitIndex(x, y, z);
                    mask |= (1ULL << bit);
                    packedChildren.push_back(childNode);
                }
            }
        }
    }

    if (mask == 0)
        return false;

    const std::uint32_t firstChild = static_cast<std::uint32_t>(m_Nodes.size());
    m_Nodes.insert(m_Nodes.end(), packedChildren.begin(), packedChildren.end());

    outNode.ChildMask = mask;
    outNode.FirstChildIndex = firstChild;
    outNode.IsLeaf = 0;
    outNode.UniformMaterial = kMaterialAir;
    return true;
}

std::size_t SparseVoxelTree::MemoryBytes() const noexcept
{
    return m_Nodes.size() * sizeof(SvtNode) + m_LeafMaterials.size() * sizeof(LeafMaterialBlock);
}

bool SparseVoxelTree::IsOccupied(int x, int y, int z) const noexcept
{
    return GetMaterial(x, y, z) != kMaterialAir;
}

VoxelMaterialId SparseVoxelTree::GetMaterial(int x, int y, int z) const noexcept
{
    if (IsEmpty() || x < 0 || y < 0 || z < 0)
        return kMaterialAir;
    if (static_cast<std::uint32_t>(x) >= m_GridExtent ||
        static_cast<std::uint32_t>(y) >= m_GridExtent ||
        static_cast<std::uint32_t>(z) >= m_GridExtent)
    {
        return kMaterialAir;
    }

    std::uint32_t nodeIdx = m_RootIndex;
    std::uint32_t extent = m_GridExtent;
    std::uint32_t ux = static_cast<std::uint32_t>(x);
    std::uint32_t uy = static_cast<std::uint32_t>(y);
    std::uint32_t uz = static_cast<std::uint32_t>(z);

    while (true)
    {
        const SvtNode& node = m_Nodes[nodeIdx];
        const std::uint32_t childExtent = extent / kSvtBranchFactor;
        const int cx = static_cast<int>(ux / childExtent);
        const int cy = static_cast<int>(uy / childExtent);
        const int cz = static_cast<int>(uz / childExtent);
        const int bit = ChildBitIndex(cx, cy, cz);

        if ((node.ChildMask & (1ULL << bit)) == 0)
            return kMaterialAir;

        if (node.IsLeaf)
            return m_LeafMaterials[node.FirstChildIndex][static_cast<std::size_t>(bit)];

        const std::uint64_t lowerMask = (bit == 0) ? 0ULL : ((1ULL << bit) - 1ULL);
        const std::uint32_t rank = static_cast<std::uint32_t>(std::popcount(node.ChildMask & lowerMask));
        nodeIdx = node.FirstChildIndex + rank;
        ux %= childExtent;
        uy %= childExtent;
        uz %= childExtent;
        extent = childExtent;
    }
}

bool SparseVoxelTree::RaycastNode(std::uint32_t nodeIndex,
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
                                  SvtRayHit& outHit) const
{
    const SvtNode& node = m_Nodes[nodeIndex];
    const int childExtent = nodeExtent / kSvtBranchFactor;
    const float childSize = static_cast<float>(childExtent);
    const int nodeOrigin[3] = {nodeOriginX, nodeOriginY, nodeOriginZ};

    const Mathematics::Vector3 entryPoint = origin + direction * tEnter;
    int cell[3] = {0, 0, 0};
    int step[3] = {0, 0, 0};
    float tDelta[3] = {0.0f, 0.0f, 0.0f};
    float tMax[3] = {0.0f, 0.0f, 0.0f};

    constexpr float kInf = std::numeric_limits<float>::infinity();

    for (int axis = 0; axis < 3; ++axis)
    {
        if (axis == entryAxis)
        {
            cell[axis] = (entrySign > 0.0f) ? (kSvtBranchFactor - 1) : 0;
        }
        else
        {
            const float rel = (entryPoint[axis] - static_cast<float>(nodeOrigin[axis])) / childSize;
            cell[axis] = std::clamp(static_cast<int>(std::floor(rel)), 0, kSvtBranchFactor - 1);
        }

        if (direction[axis] > 1e-8f)
        {
            step[axis] = 1;
            tDelta[axis] = childSize / direction[axis];
            const float nextBound = static_cast<float>(nodeOrigin[axis] + (cell[axis] + 1) * childExtent);
            tMax[axis] = (nextBound - origin[axis]) / direction[axis];
        }
        else if (direction[axis] < -1e-8f)
        {
            step[axis] = -1;
            tDelta[axis] = -childSize / direction[axis];
            const float nextBound = static_cast<float>(nodeOrigin[axis] + cell[axis] * childExtent);
            tMax[axis] = (nextBound - origin[axis]) / direction[axis];
        }
        else
        {
            step[axis] = 0;
            tDelta[axis] = kInf;
            tMax[axis] = kInf;
        }
    }

    float tCurrent = tEnter;
    int curAxis = entryAxis;
    float curSign = entrySign;

    for (int iter = 0; iter < 16; ++iter)
    {
        if (cell[0] < 0 || cell[0] >= kSvtBranchFactor ||
            cell[1] < 0 || cell[1] >= kSvtBranchFactor ||
            cell[2] < 0 || cell[2] >= kSvtBranchFactor)
        {
            break;
        }

        ++outHit.Steps;
        const float tNext = std::min({tMax[0], tMax[1], tMax[2], tExit});
        const int bit = ChildBitIndex(cell[0], cell[1], cell[2]);

        if ((node.ChildMask & (1ULL << bit)) != 0)
        {
            if (node.IsLeaf)
            {
                outHit.Hit = true;
                outHit.Distance = tCurrent;
                outHit.Position = origin + direction * tCurrent;
                outHit.Normal = MakeFaceNormal(curAxis, curSign);
                outHit.VoxelX = nodeOriginX + cell[0];
                outHit.VoxelY = nodeOriginY + cell[1];
                outHit.VoxelZ = nodeOriginZ + cell[2];
                outHit.Material = m_LeafMaterials[node.FirstChildIndex][static_cast<std::size_t>(bit)];
                return true;
            }

            const std::uint64_t lowerMask = (bit == 0) ? 0ULL : ((1ULL << bit) - 1ULL);
            const std::uint32_t rank = static_cast<std::uint32_t>(std::popcount(node.ChildMask & lowerMask));
            const std::uint32_t childNodeIdx = node.FirstChildIndex + rank;
            if (RaycastNode(childNodeIdx,
                            nodeOriginX + cell[0] * childExtent,
                            nodeOriginY + cell[1] * childExtent,
                            nodeOriginZ + cell[2] * childExtent,
                            childExtent,
                            origin,
                            direction,
                            tCurrent,
                            tNext,
                            curAxis,
                            curSign,
                            outHit))
            {
                return true;
            }
        }

        if (tNext >= tExit)
            break;

        int stepAxis = 0;
        if (tMax[1] < tMax[stepAxis])
            stepAxis = 1;
        if (tMax[2] < tMax[stepAxis])
            stepAxis = 2;

        tCurrent = tMax[stepAxis];
        cell[stepAxis] += step[stepAxis];
        tMax[stepAxis] += tDelta[stepAxis];
        curAxis = stepAxis;
        curSign = (step[stepAxis] > 0) ? -1.0f : 1.0f;
    }

    return false;
}

SvtRayHit SparseVoxelTree::Raycast(const Mathematics::Vector3& origin,
                                   const Mathematics::Vector3& direction,
                                   float maxDistance) const
{
    SvtRayHit hit;
    if (IsEmpty() || maxDistance <= 0.0f)
        return hit;

    Mathematics::Vector3 unitDir;
    if (!TryNormalizeDirection(direction, unitDir))
        return hit;

    const float extent = static_cast<float>(m_GridExtent);
    float tEnter = 0.0f;
    float tExit = 0.0f;
    int entryAxis = -1;
    float entrySign = 0.0f;

    if (!IntersectAabb(origin, unitDir, 0.0f, 0.0f, 0.0f, extent, extent, extent,
                       maxDistance, tEnter, tExit, entryAxis, entrySign))
    {
        return hit;
    }

    RaycastNode(m_RootIndex, 0, 0, 0, static_cast<int>(m_GridExtent),
                origin, unitDir, tEnter, tExit, entryAxis, entrySign, hit);
    return hit;
}

SvtRayHit RaycastBruteForceDda(const VoxelChunk& chunk,
                               const Mathematics::Vector3& origin,
                               const Mathematics::Vector3& direction,
                               float maxDistance)
{
    SvtRayHit hit;
    if (maxDistance <= 0.0f)
        return hit;

    Mathematics::Vector3 unitDir;
    if (!TryNormalizeDirection(direction, unitDir))
        return hit;

    const float extent = static_cast<float>(kChunkSize);
    float tEnter = 0.0f;
    float tExit = 0.0f;
    int entryAxis = -1;
    float entrySign = 0.0f;

    if (!IntersectAabb(origin, unitDir, 0.0f, 0.0f, 0.0f, extent, extent, extent,
                       maxDistance, tEnter, tExit, entryAxis, entrySign))
    {
        return hit;
    }

    const Mathematics::Vector3 entryPoint = origin + unitDir * tEnter;
    int cell[3] = {0, 0, 0};
    int step[3] = {0, 0, 0};
    float tDelta[3] = {0.0f, 0.0f, 0.0f};
    float tMax[3] = {0.0f, 0.0f, 0.0f};
    constexpr float kInf = std::numeric_limits<float>::infinity();

    for (int axis = 0; axis < 3; ++axis)
    {
        if (axis == entryAxis)
            cell[axis] = (entrySign > 0.0f) ? (kChunkSize - 1) : 0;
        else
            cell[axis] = std::clamp(static_cast<int>(std::floor(entryPoint[axis])), 0, kChunkSize - 1);

        if (unitDir[axis] > 1e-8f)
        {
            step[axis] = 1;
            tDelta[axis] = 1.0f / unitDir[axis];
            tMax[axis] = (static_cast<float>(cell[axis] + 1) - origin[axis]) / unitDir[axis];
        }
        else if (unitDir[axis] < -1e-8f)
        {
            step[axis] = -1;
            tDelta[axis] = -1.0f / unitDir[axis];
            tMax[axis] = (static_cast<float>(cell[axis]) - origin[axis]) / unitDir[axis];
        }
        else
        {
            step[axis] = 0;
            tDelta[axis] = kInf;
            tMax[axis] = kInf;
        }
    }

    float tCurrent = tEnter;
    int curAxis = entryAxis;
    float curSign = entrySign;

    const int maxSteps = kChunkSize * 4;
    for (int iter = 0; iter < maxSteps; ++iter)
    {
        if (!VoxelChunk::IsInBounds(cell[0], cell[1], cell[2]))
            break;

        ++hit.Steps;
        const VoxelMaterialId mat = chunk.Get(cell[0], cell[1], cell[2]);
        if (mat != kMaterialAir)
        {
            hit.Hit = true;
            hit.Distance = tCurrent;
            hit.Position = origin + unitDir * tCurrent;
            hit.Normal = MakeFaceNormal(curAxis, curSign);
            hit.VoxelX = cell[0];
            hit.VoxelY = cell[1];
            hit.VoxelZ = cell[2];
            hit.Material = mat;
            return hit;
        }

        int stepAxis = 0;
        if (tMax[1] < tMax[stepAxis])
            stepAxis = 1;
        if (tMax[2] < tMax[stepAxis])
            stepAxis = 2;

        if (tMax[stepAxis] > tExit)
            break;

        tCurrent = tMax[stepAxis];
        cell[stepAxis] += step[stepAxis];
        tMax[stepAxis] += tDelta[stepAxis];
        curAxis = stepAxis;
        curSign = (step[stepAxis] > 0) ? -1.0f : 1.0f;
    }

    return hit;
}

SvtRayBatchStats CastDiagnosticRayBatch(const SparseVoxelTree& tree,
                                        const VoxelChunk* referenceChunk,
                                        int gridResolution)
{
    SvtRayBatchStats stats;
    const int res = std::clamp(gridResolution, 1, 32);
    const float extent = static_cast<float>(tree.GetGridExtent() > 0 ? tree.GetGridExtent() : kChunkSize);
    std::uint64_t totalSteps = 0;

    for (int z = 0; z < res; ++z)
    {
        for (int x = 0; x < res; ++x)
        {
            const float px = (static_cast<float>(x) + 0.5f) * (extent / static_cast<float>(res));
            const float pz = (static_cast<float>(z) + 0.5f) * (extent / static_cast<float>(res));
            const Mathematics::Vector3 origin(px, extent + 6.0f, pz);
            const Mathematics::Vector3 dir(0.05f, -1.0f, -0.03f);

            const SvtRayHit svtHit = tree.Raycast(origin, dir, 128.0f);
            ++stats.TotalRays;
            totalSteps += svtHit.Steps;
            if (svtHit.Hit)
                ++stats.Hits;

            if (referenceChunk)
            {
                const SvtRayHit refHit = RaycastBruteForceDda(*referenceChunk, origin, dir, 128.0f);
                const bool match = (svtHit.Hit == refHit.Hit) &&
                                   (!svtHit.Hit ||
                                    (svtHit.VoxelX == refHit.VoxelX &&
                                     svtHit.VoxelY == refHit.VoxelY &&
                                     svtHit.VoxelZ == refHit.VoxelZ &&
                                     std::abs(svtHit.Distance - refHit.Distance) < 1e-3f));
                if (match)
                    ++stats.ExactMatches;
            }
        }
    }

    if (stats.TotalRays > 0)
    {
        stats.HitRatePercent = 100.0f * static_cast<float>(stats.Hits) / static_cast<float>(stats.TotalRays);
        stats.AverageSteps = static_cast<float>(totalSteps) / static_cast<float>(stats.TotalRays);
    }

    return stats;
}

} // namespace GameEngine::VoxelWorld
