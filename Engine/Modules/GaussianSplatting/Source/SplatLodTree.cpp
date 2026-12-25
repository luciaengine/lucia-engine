#include "GaussianSplatting/SplatLodTree.h"

#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <vector>

namespace GameEngine::GaussianSplatting
{
namespace
{

constexpr float32 kShC0 = 0.28209479177387814f;

struct BuildNode
{
    SplatGaussian Splat{};
    Mathematics::Vector3 Center{0.0f, 0.0f, 0.0f};
    float32 Radius = 0.0f;
    float32 GeometricError = 0.0f;
    std::vector<uint32> Children; // indices into build pool
};

uint64 PackGridKey(int32 cx, int32 cy, int32 cz)
{
    const uint64 ux = static_cast<uint64>(static_cast<uint32>(cx)) & 0x1FFFFFULL;
    const uint64 uy = static_cast<uint64>(static_cast<uint32>(cy)) & 0x1FFFFFULL;
    const uint64 uz = static_cast<uint64>(static_cast<uint32>(cz)) & 0x3FFFFFULL;
    return (ux << 43u) | (uy << 22u) | uz;
}

Mathematics::Vector3 SplatLinearDc(const SplatGaussian& g)
{
    return Mathematics::Vector3{
        std::max(0.0f, 0.5f + g.ShDc.x * kShC0),
        std::max(0.0f, 0.5f + g.ShDc.y * kShC0),
        std::max(0.0f, 0.5f + g.ShDc.z * kShC0)};
}

float32 MaxAxisScale(const Mathematics::Vector3& s)
{
    return std::max({std::fabs(s.x), std::fabs(s.y), std::fabs(s.z), 1.0e-4f});
}

glm::mat3 CovarianceFromSplat(const SplatGaussian& g)
{
    const glm::mat3 rot = glm::mat3_cast(g.Rotation.Normalized().GetGLM());
    const glm::mat3 scale(
        g.Scale.x, 0.0f, 0.0f,
        0.0f, g.Scale.y, 0.0f,
        0.0f, 0.0f, g.Scale.z);
    const glm::mat3 m = rot * scale;
    return m * glm::transpose(m);
}

void JacobiEigenSymmetric3x3(const glm::mat3& input,
                             std::array<float32, 3>& outEigenvalues,
                             glm::mat3& outEigenvectors)
{
    glm::mat3 a = input;
    glm::mat3 v(1.0f);

    for (int iter = 0; iter < 18; ++iter)
    {
        int p = 0;
        int q = 1;
        float32 maxOff = std::fabs(a[1][0]);
        if (std::fabs(a[2][0]) > maxOff)
        {
            p = 0;
            q = 2;
            maxOff = std::fabs(a[2][0]);
        }
        if (std::fabs(a[2][1]) > maxOff)
        {
            p = 1;
            q = 2;
            maxOff = std::fabs(a[2][1]);
        }
        if (maxOff <= 1.0e-8f)
        {
            break;
        }

        const float32 app = a[p][p];
        const float32 aqq = a[q][q];
        const float32 apq = a[q][p];
        const float32 tau = (aqq - app) / (2.0f * apq);
        const float32 t = (tau >= 0.0f)
            ? (1.0f / (tau + std::sqrt(1.0f + tau * tau)))
            : (-1.0f / (-tau + std::sqrt(1.0f + tau * tau)));
        const float32 c = 1.0f / std::sqrt(1.0f + t * t);
        const float32 s = t * c;

        a[p][p] = app - t * apq;
        a[q][q] = aqq + t * apq;
        a[q][p] = 0.0f;
        a[p][q] = 0.0f;

        for (int r = 0; r < 3; ++r)
        {
            if (r == p || r == q)
                continue;
            const float32 arp = a[p][r];
            const float32 arq = a[q][r];
            a[p][r] = c * arp - s * arq;
            a[r][p] = a[p][r];
            a[q][r] = s * arp + c * arq;
            a[r][q] = a[q][r];
        }

        for (int r = 0; r < 3; ++r)
        {
            const float32 vrp = v[p][r];
            const float32 vrq = v[q][r];
            v[p][r] = c * vrp - s * vrq;
            v[q][r] = s * vrp + c * vrq;
        }
    }

    if (glm::determinant(v) < 0.0f)
    {
        v[2] = -v[2];
    }

    outEigenvalues = {a[0][0], a[1][1], a[2][2]};
    outEigenvectors = v;
}

BuildNode MergeBuildNodes(const std::vector<BuildNode>& pool,
                          const std::vector<uint32>& childIndices,
                          uint32 shDegree)
{
    BuildNode merged;
    merged.Children = childIndices;

    float32 weightSum = 0.0f;
    Mathematics::Vector3 posSum{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 shDcSum{0.0f, 0.0f, 0.0f};
    std::array<float32, 45> shRestSum{};
    float32 transmittance = 1.0f;

    for (uint32 idx : childIndices)
    {
        const BuildNode& child = pool[idx];
        const float32 w = std::max(child.Splat.Opacity, 0.01f);
        weightSum += w;
        posSum = posSum + child.Splat.Position * w;
        shDcSum = shDcSum + child.Splat.ShDc * w;
        if (shDegree > 0u)
        {
            for (size_t k = 0; k < 45u; ++k)
                shRestSum[k] += child.Splat.ShRest[k] * w;
        }
        transmittance *= (1.0f - std::clamp(child.Splat.Opacity, 0.0f, 0.99f));
    }

    const float32 invW = 1.0f / std::max(weightSum, 1.0e-6f);
    merged.Splat.Position = posSum * invW;
    merged.Splat.ShDc = shDcSum * invW;
    if (shDegree > 0u)
    {
        for (size_t k = 0; k < 45u; ++k)
            merged.Splat.ShRest[k] = shRestSum[k] * invW;
    }
    merged.Splat.Opacity = Math::Clamp01(1.0f - transmittance);

    // Covariance moment matching across merged children.
    glm::mat3 covSum(0.0f);
    float32 maxChildErr = 0.0f;
    float32 maxBoundRadius = 0.0f;

    for (uint32 idx : childIndices)
    {
        const BuildNode& child = pool[idx];
        const float32 w = std::max(child.Splat.Opacity, 0.01f) * invW;
        const Mathematics::Vector3 delta = child.Splat.Position - merged.Splat.Position;
        const glm::vec3 dv(delta.x, delta.y, delta.z);
        const glm::mat3 outer = glm::outerProduct(dv, dv);
        covSum += w * (CovarianceFromSplat(child.Splat) + outer);

        const float32 distToChild = (child.Center - merged.Splat.Position).Length();
        maxBoundRadius = std::max(maxBoundRadius, distToChild + child.Radius);
        maxChildErr = std::max(maxChildErr, child.GeometricError + distToChild * 0.5f);
    }

    std::array<float32, 3> eigVals{};
    glm::mat3 eigVecs(1.0f);
    JacobiEigenSymmetric3x3(covSum, eigVals, eigVecs);

    merged.Splat.Scale = Mathematics::Vector3{
        std::sqrt(std::max(eigVals[0], 1.0e-8f)),
        std::sqrt(std::max(eigVals[1], 1.0e-8f)),
        std::sqrt(std::max(eigVals[2], 1.0e-8f))};
    const glm::quat q = glm::normalize(glm::quat_cast(eigVecs));
    merged.Splat.Rotation = Mathematics::Quaternion(q);

    merged.Center = merged.Splat.Position;
    merged.Radius = std::max(maxBoundRadius, MaxAxisScale(merged.Splat.Scale) * 2.0f);
    merged.GeometricError = std::max(maxChildErr, merged.Radius * 0.5f);
    return merged;
}

bool IsRedundantSingleChild(const BuildNode& parent,
                            const BuildNode& child,
                            const SplatLodTreeConfig& config)
{
    const float32 posDelta = (parent.Splat.Position - child.Splat.Position).Length();
    if (posDelta > config.RedundancyPositionEpsilon)
        return false;
    const float32 colorDelta = (SplatLinearDc(parent.Splat) - SplatLinearDc(child.Splat)).Length();
    if (colorDelta > config.RedundancyColorEpsilon)
        return false;
    const float32 ps = MaxAxisScale(parent.Splat.Scale);
    const float32 cs = MaxAxisScale(child.Splat.Scale);
    const float32 ratio = std::max(ps / cs, cs / ps);
    return ratio <= config.RedundancyScaleRatio;
}

float32 ComputePairCost(const BuildNode& a,
                        const BuildNode& b,
                        const SplatLodTreeConfig& config)
{
    const float32 distSq = (a.Center - b.Center).LengthSquared();
    const float32 rSum = std::max(a.Radius + b.Radius, 1.0e-3f);
    const float32 normDistSq = distSq / (rSum * rSum);
    const float32 colorDistSq = (SplatLinearDc(a.Splat) - SplatLinearDc(b.Splat)).LengthSquared();
    const float32 opacityDiff = std::fabs(a.Splat.Opacity - b.Splat.Opacity);
    return normDistSq + config.ColorWeight * colorDistSq + config.OpacityWeight * opacityDiff;
}

uint32 PruneRedundantRecursive(std::vector<BuildNode>& pool,
                               uint32 nodeIdx,
                               const SplatLodTreeConfig& config,
                               uint32& prunedCount)
{
    BuildNode& node = pool[nodeIdx];
    for (uint32& childIdx : node.Children)
    {
        childIdx = PruneRedundantRecursive(pool, childIdx, config, prunedCount);
    }

    if (config.PruneRedundantLevels && node.Children.size() == 1u)
    {
        const uint32 soleChild = node.Children[0];
        if (IsRedundantSingleChild(node, pool[soleChild], config))
        {
            ++prunedCount;
            return soleChild;
        }
    }

    // If all children are nearly identical to the parent (degenerate duplicate level),
    // collapse intermediate single-detail children into grandchildren when available.
    if (config.PruneRedundantLevels && node.Children.size() > 1u)
    {
        bool allChildrenHaveSingle = true;
        for (uint32 childIdx : node.Children)
        {
            if (pool[childIdx].Children.size() != 1u)
            {
                allChildrenHaveSingle = false;
                break;
            }
        }
        if (allChildrenHaveSingle)
        {
            for (uint32& childIdx : node.Children)
            {
                childIdx = pool[childIdx].Children[0];
                ++prunedCount;
            }
        }
    }

    return nodeIdx;
}

float32 EstimateInitialCellSize(const std::vector<BuildNode>& pool,
                                const std::vector<uint32>& active,
                                float32 minCellSize)
{
    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    for (uint32 idx : active)
        bounds.Expand(pool[idx].Center);
    if (bounds.IsEmpty())
        return std::max(minCellSize, 0.05f);

    const Mathematics::Vector3 extent = bounds.max - bounds.min;
    const float32 diag = extent.Length();
    const float32 countRoot = std::cbrt(static_cast<float32>(std::max<size_t>(active.size(), 1u)));
    const float32 estimated = (diag / std::max(countRoot, 1.0f)) * 1.25f;
    return std::max(minCellSize, estimated);
}

std::vector<uint32> BuildQualityPairMergeStep(std::vector<BuildNode>& pool,
                                              const std::vector<uint32>& active,
                                              float32& cellSize,
                                              uint32 shDegree,
                                              const SplatLodTreeConfig& config)
{
    if (active.size() <= 1u)
        return active;

    struct CandidateEdge
    {
        uint32 LocalA = 0u;
        uint32 LocalB = 0u;
        float32 Cost = 0.0f;
    };

    const float32 invCell = 1.0f / std::max(cellSize, 1.0e-4f);
    FlatMap<uint64, std::vector<uint32>> grid;
    grid.Reserve(active.size());

    std::vector<std::array<int32, 3>> coords(active.size());
    for (uint32 i = 0u; i < static_cast<uint32>(active.size()); ++i)
    {
        const Mathematics::Vector3& c = pool[active[i]].Center;
        const int32 cx = static_cast<int32>(std::floor(c.x * invCell));
        const int32 cy = static_cast<int32>(std::floor(c.y * invCell));
        const int32 cz = static_cast<int32>(std::floor(c.z * invCell));
        coords[i] = {cx, cy, cz};
        grid.GetOrInsert(PackGridKey(cx, cy, cz)).push_back(i);
    }

    std::vector<CandidateEdge> edges;
    edges.reserve(active.size() * 4u);

    for (uint32 i = 0u; i < static_cast<uint32>(active.size()); ++i)
    {
        const auto [cx, cy, cz] = coords[i];
        float32 bestCost = std::numeric_limits<float32>::max();
        uint32 bestNeighbor = kInvalidSplatLodNode;
        uint32 secondBest = kInvalidSplatLodNode;
        float32 secondCost = std::numeric_limits<float32>::max();

        for (int32 dz = -1; dz <= 1; ++dz)
        {
            for (int32 dy = -1; dy <= 1; ++dy)
            {
                for (int32 dx = -1; dx <= 1; ++dx)
                {
                    const auto* bucket = grid.Find(PackGridKey(cx + dx, cy + dy, cz + dz));
                    if (!bucket)
                        continue;
                    for (uint32 j : *bucket)
                    {
                        if (j <= i)
                            continue;
                        const float32 cost = ComputePairCost(pool[active[i]], pool[active[j]], config);
                        if (cost < bestCost)
                        {
                            secondCost = bestCost;
                            secondBest = bestNeighbor;
                            bestCost = cost;
                            bestNeighbor = j;
                        }
                        else if (cost < secondCost)
                        {
                            secondCost = cost;
                            secondBest = j;
                        }
                    }
                }
            }
        }

        if (bestNeighbor != kInvalidSplatLodNode)
            edges.push_back(CandidateEdge{i, bestNeighbor, bestCost});
        if (secondBest != kInvalidSplatLodNode)
            edges.push_back(CandidateEdge{i, secondBest, secondCost});
    }

    // Fallback when spatial cells are too sparse to produce neighbor pairs.
    if (edges.empty())
    {
        cellSize *= 2.0f;
        // Sort by X/Y/Z Morton-like order to guarantee progress and spatial coherence.
        std::vector<uint32> order(active.size());
        for (uint32 i = 0u; i < static_cast<uint32>(active.size()); ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [&](uint32 a, uint32 b)
                  {
                      const Mathematics::Vector3& pa = pool[active[a]].Center;
                      const Mathematics::Vector3& pb = pool[active[b]].Center;
                      if (pa.x != pb.x) return pa.x < pb.x;
                      if (pa.y != pb.y) return pa.y < pb.y;
                      return pa.z < pb.z;
                  });
        for (size_t i = 0; i + 1u < order.size(); i += 2u)
        {
            const uint32 a = order[i];
            const uint32 b = order[i + 1u];
            edges.push_back(CandidateEdge{a, b, ComputePairCost(pool[active[a]], pool[active[b]], config)});
        }
    }

    std::sort(edges.begin(), edges.end(), [](const CandidateEdge& lhs, const CandidateEdge& rhs)
              {
                  if (lhs.Cost != rhs.Cost)
                      return lhs.Cost < rhs.Cost;
                  if (lhs.LocalA != rhs.LocalA)
                      return lhs.LocalA < rhs.LocalA;
                  return lhs.LocalB < rhs.LocalB;
              });

    std::vector<uint8> matched(active.size(), 0u);
    std::vector<uint32> nextActive;
    nextActive.reserve((active.size() + 1u) / 2u);

    for (const CandidateEdge& edge : edges)
    {
        if (matched[edge.LocalA] || matched[edge.LocalB])
            continue;
        matched[edge.LocalA] = 1u;
        matched[edge.LocalB] = 1u;

        const std::vector<uint32> children{active[edge.LocalA], active[edge.LocalB]};
        const uint32 parentIdx = static_cast<uint32>(pool.size());
        pool.push_back(MergeBuildNodes(pool, children, shDegree));
        nextActive.push_back(parentIdx);
    }

    // Carry unmatched singletons directly up (single-child pruning removes redundant hops).
    std::vector<uint32> unmatched;
    for (uint32 i = 0u; i < static_cast<uint32>(active.size()); ++i)
    {
        if (!matched[i])
            unmatched.push_back(active[i]);
    }

    // Pair remaining unmatched items deterministically so the tree converges briskly.
    for (size_t i = 0; i < unmatched.size();)
    {
        if (i + 1u < unmatched.size())
        {
            const std::vector<uint32> children{unmatched[i], unmatched[i + 1u]};
            const uint32 parentIdx = static_cast<uint32>(pool.size());
            pool.push_back(MergeBuildNodes(pool, children, shDegree));
            nextActive.push_back(parentIdx);
            i += 2u;
        }
        else
        {
            nextActive.push_back(unmatched[i]);
            ++i;
        }
    }

    cellSize *= 1.35f;
    return nextActive;
}

std::vector<uint32> BuildGridCellStep(std::vector<BuildNode>& pool,
                                      const std::vector<uint32>& active,
                                      float32& cellSize,
                                      uint32 shDegree)
{
    if (active.size() <= 1u)
        return active;

    for (int attempt = 0; attempt < 24; ++attempt)
    {
        const float32 invCell = 1.0f / std::max(cellSize, 1.0e-4f);
        FlatMap<uint64, std::vector<uint32>> buckets;
        buckets.Reserve(active.size());

        for (uint32 nodeIdx : active)
        {
            const Mathematics::Vector3& c = pool[nodeIdx].Center;
            const int32 cx = static_cast<int32>(std::floor(c.x * invCell));
            const int32 cy = static_cast<int32>(std::floor(c.y * invCell));
            const int32 cz = static_cast<int32>(std::floor(c.z * invCell));
            buckets.GetOrInsert(PackGridKey(cx, cy, cz)).push_back(nodeIdx);
        }

        if (buckets.Size() < active.size())
        {
            std::vector<uint32> nextActive;
            nextActive.reserve(buckets.Size());
            for (const auto& [key, members] : buckets)
            {
                (void)key;
                if (members.size() == 1u)
                {
                    nextActive.push_back(members[0]);
                }
                else
                {
                    const uint32 parentIdx = static_cast<uint32>(pool.size());
                    pool.push_back(MergeBuildNodes(pool, members, shDegree));
                    nextActive.push_back(parentIdx);
                }
            }
            cellSize *= 2.0f;
            return nextActive;
        }

        cellSize *= 2.0f;
    }

    // Hard convergence fallback: merge all active nodes into one root.
    const uint32 parentIdx = static_cast<uint32>(pool.size());
    pool.push_back(MergeBuildNodes(pool, active, shDegree));
    return {parentIdx};
}

} // namespace

bool SplatLodTree::ValidateContiguousLayout(std::string* outError) const
{
    if (Empty())
    {
        if (outError)
            *outError = "LOD tree is empty";
        return false;
    }
    if (RootIndex >= Nodes.size())
    {
        if (outError)
            *outError = "RootIndex out of range";
        return false;
    }

    std::vector<uint8> visited(Nodes.size(), 0u);
    std::queue<uint32> q;
    q.push(RootIndex);
    visited[RootIndex] = 1u;

    uint32 leafCounter = 0u;
    while (!q.empty())
    {
        const uint32 idx = q.front();
        q.pop();
        const SplatLodNode& node = Nodes[idx];

        if (node.SplatIndex >= Cloud.Size())
        {
            if (outError)
                *outError = "Node SplatIndex out of range";
            return false;
        }

        if (node.ChildCount == 0u)
        {
            ++leafCounter;
            continue;
        }

        if (node.FirstChildIndex >= Nodes.size() ||
            static_cast<size_t>(node.FirstChildIndex) + static_cast<size_t>(node.ChildCount) > Nodes.size())
        {
            if (outError)
                *outError = "Child range exceeds Nodes size";
            return false;
        }

        if (node.FirstChildIndex <= idx)
        {
            if (outError)
                *outError = "Children must appear after parent in coarse-to-fine layout";
            return false;
        }

        for (uint32 k = 0u; k < node.ChildCount; ++k)
        {
            const uint32 childIdx = node.FirstChildIndex + k;
            if (visited[childIdx])
            {
                if (outError)
                    *outError = "Overlapping or cyclic child reference detected";
                return false;
            }
            const SplatLodNode& child = Nodes[childIdx];
            if (child.ParentIndex != idx)
            {
                if (outError)
                    *outError = "Child ParentIndex mismatch";
                return false;
            }
            if (child.Level != node.Level + 1u)
            {
                if (outError)
                    *outError = "Child Level is not parent Level + 1";
                return false;
            }
            visited[childIdx] = 1u;
            q.push(childIdx);
        }
    }

    for (uint8 v : visited)
    {
        if (!v)
        {
            if (outError)
                *outError = "Unreachable orphan node in tree";
            return false;
        }
    }

    if (leafCounter != LeafCount)
    {
        if (outError)
            *outError = "LeafCount metadata does not match traversed leaf count";
        return false;
    }

    return true;
}

SplatLodTree BuildSplatLodTree(const SplatCloud& source, const SplatLodTreeConfig& config)
{
    SplatLodTree tree;
    tree.Cloud.ShDegree = source.ShDegree;
    if (source.Empty())
    {
        return tree;
    }

    std::vector<BuildNode> pool;
    pool.reserve(source.Size() * 2u);

    std::vector<uint32> active;
    active.reserve(source.Size());

    for (size_t i = 0; i < source.Splats.size(); ++i)
    {
        BuildNode leaf;
        leaf.Splat = source.Splats[i];
        leaf.Center = leaf.Splat.Position;
        leaf.Radius = MaxAxisScale(leaf.Splat.Scale) * 2.0f;
        leaf.GeometricError = leaf.Radius * 0.5f;
        const uint32 idx = static_cast<uint32>(pool.size());
        pool.push_back(std::move(leaf));
        active.push_back(idx);
    }

    float32 cellSize = (config.Mode == SplatLodBuildMode::FastGridCell)
        ? std::max(config.InitialCellSizeMeters, 1.0e-3f)
        : EstimateInitialCellSize(pool, active, config.InitialCellSizeMeters);

    uint32 depthGuard = 0u;
    while (active.size() > 1u && depthGuard < std::max(config.MaxTreeDepth, 1u) * 2u)
    {
        if (config.Mode == SplatLodBuildMode::QualityPairMerge)
            active = BuildQualityPairMergeStep(pool, active, cellSize, source.ShDegree, config);
        else
            active = BuildGridCellStep(pool, active, cellSize, source.ShDegree);
        ++depthGuard;
    }

    uint32 rootBuildIdx = active[0];
    if (active.size() > 1u)
    {
        rootBuildIdx = static_cast<uint32>(pool.size());
        pool.push_back(MergeBuildNodes(pool, active, source.ShDegree));
    }

    uint32 prunedCount = 0u;
    rootBuildIdx = PruneRedundantRecursive(pool, rootBuildIdx, config, prunedCount);
    tree.PrunedLevelCount = prunedCount;

    // Flatten coarse-to-fine (BFS) so every internal node's children occupy contiguous indices.
    struct QueueItem
    {
        uint32 BuildIdx = 0u;
        uint32 FlatIdx = 0u;
    };

    tree.Nodes.reserve(pool.size());
    tree.Cloud.Splats.reserve(pool.size());

    auto appendFlatNode = [&](uint32 buildIdx, uint32 level, uint32 parentFlatIdx) -> uint32
    {
        const BuildNode& bn = pool[buildIdx];
        const uint32 flatIdx = static_cast<uint32>(tree.Nodes.size());
        const uint32 splatIdx = static_cast<uint32>(tree.Cloud.Splats.size());
        tree.Cloud.Splats.push_back(bn.Splat);

        SplatLodNode node;
        node.Center = bn.Center;
        node.Radius = bn.Radius;
        node.GeometricError = bn.GeometricError;
        node.FirstChildIndex = kInvalidSplatLodNode;
        node.ChildCount = static_cast<uint32>(bn.Children.size());
        node.Level = level;
        node.SplatIndex = splatIdx;
        node.ParentIndex = parentFlatIdx;
        tree.Nodes.push_back(node);
        return flatIdx;
    };

    tree.RootIndex = appendFlatNode(rootBuildIdx, 0u, kInvalidSplatLodNode);
    std::queue<QueueItem> bfs;
    bfs.push(QueueItem{rootBuildIdx, tree.RootIndex});

    while (!bfs.empty())
    {
        const QueueItem item = bfs.front();
        bfs.pop();

        const BuildNode& bn = pool[item.BuildIdx];
        const uint32 parentLevel = tree.Nodes[item.FlatIdx].Level;
        tree.MaxDepth = std::max(tree.MaxDepth, parentLevel);

        if (bn.Children.empty())
        {
            ++tree.LeafCount;
            continue;
        }

        const uint32 firstChildFlat = static_cast<uint32>(tree.Nodes.size());
        tree.Nodes[item.FlatIdx].FirstChildIndex = firstChildFlat;

        for (uint32 childBuildIdx : bn.Children)
        {
            const uint32 childFlat = appendFlatNode(childBuildIdx, parentLevel + 1u, item.FlatIdx);
            bfs.push(QueueItem{childBuildIdx, childFlat});
        }
    }

    tree.Cloud.RecomputeBounds();
    return tree;
}

float32 ComputeSplatLodNodePriority(const SplatLodNode& node,
                                    const SplatLodFrontierParams& params)
{
    const float32 clampedFov = std::clamp(params.FovYRadians, 0.05f, 3.0f);
    const float32 halfHeight = 0.5f * static_cast<float32>(std::max(params.ViewportHeight, 1u));
    const float32 pixelsPerRadian = halfHeight / std::tan(0.5f * clampedFov);

    const Mathematics::Vector3 toNode = node.Center - params.CameraPosition;
    const float32 centerDist = toNode.Length();
    const float32 dist = std::max(centerDist - node.Radius, 1.0e-3f);
    const float32 worldError = std::max(node.GeometricError, node.Radius * 0.5f);
    const float32 angularSize = 2.0f * std::atan(worldError / dist);
    const float32 projectedPx = angularSize * pixelsPerRadian;

    float32 foveationWeight = 1.0f;
    if (params.FoveationStrength > 0.0f && centerDist > 1.0e-4f)
    {
        const Mathematics::Vector3 fwd = params.CameraForward.NormalizeOr({0.0f, 0.0f, 1.0f});
        const Mathematics::Vector3 dir = toNode * (1.0f / centerDist);
        const float32 cosAngle = std::clamp(Mathematics::Vector3::Dot(dir, fwd), -1.0f, 1.0f);
        const float32 angle = std::acos(cosAngle);
        const float32 inner = std::max(params.FoveationInnerAngleRadians, 0.0f);
        const float32 outer = std::max(params.FoveationOuterAngleRadians, inner + 1.0e-3f);
        const float32 falloff = Math::SmoothStep(inner, outer, angle);
        const float32 floorWeight = Math::Clamp01(params.PeripheralPriorityFloor);
        const float32 targetWeight = Math::Lerp(1.0f, floorWeight, falloff);
        foveationWeight = Math::Lerp(1.0f, targetWeight, Math::Clamp01(params.FoveationStrength));
    }

    return projectedPx * foveationWeight;
}

SplatLodFrontierResult SelectSplatLodFrontier(const SplatLodTree& tree,
                                              const SplatLodFrontierParams& params)
{
    SplatLodFrontierResult result;
    if (tree.Empty() || params.HardSplatBudget == 0u)
    {
        return result;
    }

    const SplatLodTree* treePtr = &tree;
    const std::span<const SplatLodTree* const> trees(&treePtr, 1u);
    std::array<std::span<const uint8>, 1u> masks{params.ResidentMask};
    const std::span<const std::span<const uint8>> maskSpan =
        params.ResidentMask.empty() ? std::span<const std::span<const uint8>>{} : std::span<const std::span<const uint8>>(masks);

    const SplatLodSharedFrontierResult shared = SelectSharedSplatLodFrontier(trees, params, maskSpan);
    result.ExpandedNodeCount = shared.ExpandedNodeCount;
    result.BlockedByResidencyCount = shared.BlockedByResidencyCount;
    result.StoppedByBudgetCount = shared.StoppedByBudgetCount;
    result.StoppedByDetailFloorCount = shared.StoppedByDetailFloorCount;

    result.SelectedNodeIndices.reserve(shared.SelectedNodes.size());
    result.SelectedSplatIndices.reserve(shared.SelectedNodes.size());
    for (const SplatLodSharedFrontierEntry& entry : shared.SelectedNodes)
    {
        result.SelectedNodeIndices.push_back(entry.NodeIndex);
        result.SelectedSplatIndices.push_back(entry.SplatIndex);
    }

    result.RequestedChildNodeIndices.reserve(shared.RequestedChildNodes.size());
    for (const auto& [treeIdx, nodeIdx] : shared.RequestedChildNodes)
    {
        (void)treeIdx;
        result.RequestedChildNodeIndices.push_back(nodeIdx);
    }

    return result;
}

SplatLodSharedFrontierResult SelectSharedSplatLodFrontier(
    std::span<const SplatLodTree* const> trees,
    const SplatLodFrontierParams& params,
    std::span<const std::span<const uint8>> residentMasks)
{
    SplatLodSharedFrontierResult result;
    if (trees.empty() || params.HardSplatBudget == 0u)
    {
        return result;
    }

    struct HeapEntry
    {
        float32 Priority = 0.0f;
        uint32 TreeIndex = 0u;
        uint32 NodeIndex = 0u;

        bool operator<(const HeapEntry& other) const
        {
            if (Priority != other.Priority)
                return Priority < other.Priority;
            if (TreeIndex != other.TreeIndex)
                return TreeIndex > other.TreeIndex;
            return NodeIndex > other.NodeIndex;
        }
    };

    std::priority_queue<HeapEntry> frontier;
    uint32 activeCount = 0u;

    for (uint32 t = 0u; t < static_cast<uint32>(trees.size()); ++t)
    {
        if (activeCount >= params.HardSplatBudget)
            break;
        const SplatLodTree* tree = trees[t];
        if (!tree || tree->Empty())
            continue;
        const SplatLodNode& root = tree->Nodes[tree->RootIndex];
        frontier.push(HeapEntry{ComputeSplatLodNodePriority(root, params), t, tree->RootIndex});
        ++activeCount;
    }

    std::vector<SplatLodSharedFrontierEntry> finalized;
    finalized.reserve(activeCount);

    while (!frontier.empty())
    {
        const HeapEntry current = frontier.top();
        frontier.pop();

        const SplatLodTree& tree = *trees[current.TreeIndex];
        const SplatLodNode& node = tree.Nodes[current.NodeIndex];

        if (node.IsLeaf())
        {
            finalized.push_back(SplatLodSharedFrontierEntry{current.TreeIndex, current.NodeIndex, node.SplatIndex});
            continue;
        }

        if (current.Priority < params.MinProjectedPixels)
        {
            ++result.StoppedByDetailFloorCount;
            finalized.push_back(SplatLodSharedFrontierEntry{current.TreeIndex, current.NodeIndex, node.SplatIndex});
            continue;
        }

        const uint32 netGrowth = (node.ChildCount > 0u) ? (node.ChildCount - 1u) : 0u;
        if (activeCount + netGrowth > params.HardSplatBudget)
        {
            ++result.StoppedByBudgetCount;
            finalized.push_back(SplatLodSharedFrontierEntry{current.TreeIndex, current.NodeIndex, node.SplatIndex});
            continue;
        }

        // Keep parent whenever any child is not marked resident.
        bool allChildrenResident = true;
        if (current.TreeIndex < residentMasks.size() && !residentMasks[current.TreeIndex].empty())
        {
            const std::span<const uint8> mask = residentMasks[current.TreeIndex];
            for (uint32 k = 0u; k < node.ChildCount; ++k)
            {
                const uint32 childIdx = node.FirstChildIndex + k;
                if (childIdx >= mask.size() || mask[childIdx] == 0u)
                {
                    allChildrenResident = false;
                    result.RequestedChildNodes.emplace_back(current.TreeIndex, childIdx);
                }
            }
        }

        if (!allChildrenResident)
        {
            ++result.BlockedByResidencyCount;
            finalized.push_back(SplatLodSharedFrontierEntry{current.TreeIndex, current.NodeIndex, node.SplatIndex});
            continue;
        }

        // Expand parent into its contiguous children.
        activeCount += netGrowth;
        ++result.ExpandedNodeCount;
        for (uint32 k = 0u; k < node.ChildCount; ++k)
        {
            const uint32 childIdx = node.FirstChildIndex + k;
            const SplatLodNode& child = tree.Nodes[childIdx];
            frontier.push(HeapEntry{ComputeSplatLodNodePriority(child, params), current.TreeIndex, childIdx});
        }
    }

    result.SelectedNodes = std::move(finalized);
    return result;
}

} // namespace GameEngine::GaussianSplatting
