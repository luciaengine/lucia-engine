#include "Assets/ClusterLOD/MeshClusterLODGenerator.h"

#include "Assets/AssetDecodeCancellation.h"
#include "Mathematics/Geometry.h"
#include "MeshClusterLODThinning.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

#if defined(GE_HAVE_MESHOPTIMIZER)
#include <meshoptimizer.h>
#endif

namespace GameEngine
{
namespace
{

constexpr uint64 kMaximumGeometryBytes = 256ull * 1024ull * 1024ull;
constexpr uint64 kMaximumMetadataBytes = 16ull * 1024ull * 1024ull;
constexpr uint64 kMaximumScratchBytes = 1024ull * 1024ull * 1024ull;
constexpr uint32 kMaximumGroups = 65536;
// Leave headroom for meshoptimizer's products of float coordinates and attributes.
constexpr float kMaximumComponent = 100000000.0f;
// A meshlet with large bounds splits when it grows past this factor of the expected size.
constexpr float kMeshletSplitFactor = 2.0f;
// A meshlet may stop at this fraction of MeshletTriangles to stay spatially compact.
constexpr uint32 kMeshletMinimumTriangleDivisor = 3;
// Each level aims at this fraction of the triangles of the group.
constexpr float kSimplifyRatio = 0.5f;
// A group whose simplification keeps more than this fraction of its triangles is terminal.
constexpr float kStuckRatio = 0.85f;
// The sloppy fallback ignores topology, so its error counts double.
constexpr float kSloppyErrorFactor = 2.0f;
// A DAG of a valid mesh halves its triangles per level; this many levels covers any source.
constexpr uint32 kMaximumDepth = 64;
// Normal, then texture coordinates.
constexpr uint32 kAttributeCount = 5;
constexpr float kAttributeWeights[kAttributeCount] = {2.0f, 2.0f, 2.0f, 0.5f, 0.5f};

bool ValidComponents(std::span<const float> values)
{
    return std::all_of(values.begin(), values.end(), [](float value)
    { return std::isfinite(value) && std::abs(value) <= kMaximumComponent; });
}

bool ValidateInput(const Mesh& mesh, const MeshClusterLODConfig& config, String& error)
{
    if (config.MeshletVertices < 3 || config.MeshletVertices > 256 ||
        config.MeshletTriangles < 4 || config.MeshletTriangles > 512 ||
        config.MeshletTriangles % 4 != 0 || config.MeshletsPerGroup < 2 ||
        config.MeshletsPerGroup > 128 || config.MaximumGroups == 0 ||
        config.MaximumGroups > kMaximumGroups || config.MaximumGeometryBytes == 0 ||
        config.MaximumGeometryBytes > kMaximumGeometryBytes ||
        config.MaximumMetadataBytes == 0 || config.MaximumMetadataBytes > kMaximumMetadataBytes ||
        config.MaximumScratchBytes == 0 || config.MaximumScratchBytes > kMaximumScratchBytes ||
        !std::isfinite(config.ResidentRatio) || config.ResidentRatio <= 0.0f || config.ResidentRatio >= 1.0f ||
        !std::isfinite(config.ResidentRelativeError) || config.ResidentRelativeError < 0.0f ||
        config.ResidentRelativeError > 1.0f)
    {
        error = "Invalid cluster LOD limits";
        return false;
    }
    const bool hasAnySkinStream = mesh.Skinned || !mesh.Joints0.empty() || !mesh.Weights0.empty();
    const bool hasAnySkin1Stream = !mesh.Joints1.empty() || !mesh.Weights1.empty();
    const bool validSkin = !hasAnySkinStream || mesh.IsSkinned();
    const bool validSkin1 = !hasAnySkin1Stream || mesh.HasSkinning1();
    if (mesh.PrimitiveTopology != MeshPrimitiveTopology::Triangles || mesh.Vertices.empty() ||
        mesh.Indices.empty() || mesh.Indices.size() % 3 != 0 || mesh.HasAuthoredLODs() ||
        !validSkin || !validSkin1 ||
        (!config.KeepOptionalVertexStreams &&
         (!mesh.Color0.empty() || !mesh.TexCoords1.empty() || !mesh.ExtraTexCoords.empty())))
    {
        error = "Cluster LOD requires static, skinned (4 or 8 influences), or morphed triangles without authored LODs or optional vertex streams";
        return false;
    }
    if (mesh.IsSkinned())
    {
        const bool checkSkin1 = mesh.HasSkinning1();
        for (size_t v = 0; v < mesh.Vertices.size(); ++v)
        {
            float weightSum = 0.0f;
            for (size_t c = 0; c < 4; ++c)
            {
                const float w = mesh.Weights0[v * 4 + c];
                if (!std::isfinite(w) || w < 0.0f)
                {
                    error = "Cluster source has invalid skin weights";
                    return false;
                }
                weightSum += w;
                if (checkSkin1)
                {
                    const float w1 = mesh.Weights1[v * 4 + c];
                    if (!std::isfinite(w1) || w1 < 0.0f)
                    {
                        error = "Cluster source has invalid secondary skin weights";
                        return false;
                    }
                    weightSum += w1;
                }
            }
            if (weightSum <= 0.0f)
            {
                error = "Cluster source has a vertex with zero total skin weight";
                return false;
            }
        }
    }
    if (mesh.HasMorphTargets())
    {
        if (mesh.MorphTargets.size() > 64u ||
            (!mesh.MorphTargetDefaultWeights.empty() &&
             (mesh.MorphTargetDefaultWeights.size() != mesh.MorphTargets.size() ||
              !ValidComponents(mesh.MorphTargetDefaultWeights))))
        {
            error = "Cluster source has invalid morph target table";
            return false;
        }
        for (const MorphTarget& target : mesh.MorphTargets)
        {
            const size_t deltaCount = target.VertexIndices.size();
            if (deltaCount == 0u || target.Name.size() > 256u ||
                target.PositionDeltas.size() != deltaCount * 3u ||
                !ValidComponents(target.PositionDeltas) ||
                (!target.NormalDeltas.empty() &&
                 (target.NormalDeltas.size() != deltaCount * 3u || !ValidComponents(target.NormalDeltas))) ||
                (!target.TangentDeltas.empty() &&
                 (target.TangentDeltas.size() != deltaCount * 3u || !ValidComponents(target.TangentDeltas))))
            {
                error = "Cluster source has malformed morph target deltas";
                return false;
            }
            for (size_t i = 0; i < deltaCount; ++i)
            {
                if (target.VertexIndices[i] >= mesh.Vertices.size() ||
                    (i > 0 && target.VertexIndices[i] <= target.VertexIndices[i - 1]))
                {
                    error = "Cluster source has unsorted or out-of-range morph target vertex indices";
                    return false;
                }
            }
        }
    }
    if (config.KeepOptionalVertexStreams)
    {
        const auto validStream = [&mesh](const Vector<float>& values, size_t width)
        {
            return values.empty() ||
                (values.size() == mesh.Vertices.size() * width && ValidComponents(values));
        };
        if (!validStream(mesh.Color0, 4) || !validStream(mesh.TexCoords1, 2) ||
            mesh.ExtraTexCoords.size() > 6 ||
            !std::ranges::all_of(mesh.ExtraTexCoords, [&validStream](const auto& stream)
                { return validStream(stream, 2); }))
        {
            error = "Cluster source has invalid optional vertex streams";
            return false;
        }
    }
    if (mesh.Vertices.size() > config.MaximumGeometryBytes / sizeof(Vertex) ||
        mesh.Indices.size() > (config.MaximumGeometryBytes - mesh.Vertices.size() * sizeof(Vertex)) /
                                  sizeof(uint32))
    {
        error = "Cluster source exceeds the geometry limit";
        return false;
    }
    if (mesh.Name.size() > 1024 || mesh.ExtraPlacements.size() > 1024 ||
        !ValidComponents(mesh.SourceNodeTransform) || !ValidComponents(mesh.SourceNodeLocalTransform))
    {
        error = "Cluster source has invalid placement metadata";
        return false;
    }
    for (const MeshPlacement& placement : mesh.ExtraPlacements)
    {
        if (!ValidComponents(placement.SourceNodeTransform) || !ValidComponents(placement.SourceNodeLocalTransform))
        {
            error = "Cluster source has invalid placement metadata";
            return false;
        }
    }
    for (const Vertex& vertex : mesh.Vertices)
    {
        if (!ValidComponents(vertex.Position) || !ValidComponents(vertex.Normal) ||
            !ValidComponents(vertex.TexCoords) || !ValidComponents(vertex.Tangent))
        {
            error = "Cluster source has invalid vertex components";
            return false;
        }
    }
    for (size_t offset = 0; offset < mesh.Indices.size(); offset += 3)
    {
        const uint32 a = mesh.Indices[offset];
        const uint32 b = mesh.Indices[offset + 1];
        const uint32 c = mesh.Indices[offset + 2];
        if (a >= mesh.Vertices.size() || b >= mesh.Vertices.size() || c >= mesh.Vertices.size())
        {
            error = "Cluster source has an out-of-range index";
            return false;
        }
        const auto& first = mesh.Vertices[a].Position;
        const auto& second = mesh.Vertices[b].Position;
        const auto& third = mesh.Vertices[c].Position;
        const Mathematics::Vector3 edgeA{second[0] - first[0], second[1] - first[1], second[2] - first[2]};
        const Mathematics::Vector3 edgeB{third[0] - first[0], third[1] - first[1], third[2] - first[2]};
        if (Mathematics::Vector3::Cross(edgeA, edgeB).LengthSquared() <= 0.0f)
        {
            error = "Cluster source has a degenerate triangle";
            return false;
        }
    }
    return true;
}

#if defined(GE_HAVE_MESHOPTIMIZER)

uint64 EdgeKey(uint32 a, uint32 b)
{
    return (static_cast<uint64>(std::min(a, b)) << 32) | std::max(a, b);
}

struct SourceEdge
{
    uint64 Key;
    uint32 LowCorner;
    uint32 HighCorner;
};

uint32 FindCornerRoot(Vector<uint32>& parents, uint32 corner)
{
    while (parents[corner] != corner)
    {
        parents[corner] = parents[parents[corner]];
        corner = parents[corner];
    }
    return corner;
}

void JoinCorners(Vector<uint32>& parents, uint32 a, uint32 b)
{
    const uint32 rootA = FindCornerRoot(parents, a);
    const uint32 rootB = FindCornerRoot(parents, b);
    parents[std::max(rootA, rootB)] = std::min(rootA, rootB);
}

// The corner of the triangle of `low` and `high` that is neither of them.
uint32 ThirdCorner(uint32 low, uint32 high)
{
    return low - low % 3 + 3 - low % 3 - high % 3;
}

void LockEdge(Vector<uint8>& locks, uint64 key)
{
    locks[static_cast<uint32>(key >> 32)] |= meshopt_SimplifyVertex_Lock;
    locks[static_cast<uint32>(key)] |= meshopt_SimplifyVertex_Lock;
}

// Maps each vertex to the first vertex at its position and marks the positions the simplifier
// must keep: open source edges, UV seams (protected), and every non-manifold edge or vertex.
bool DifferentOptionalAttributes(const Mesh& mesh, uint32 a, uint32 b)
{
    const auto differs = [a, b](const Vector<float>& stream, size_t width)
    {
        return !stream.empty() && !std::equal(stream.data() + a * width, stream.data() + (a + 1) * width,
                                             stream.data() + b * width);
    };
    return differs(mesh.Color0, 4) || differs(mesh.TexCoords1, 2) ||
        std::ranges::any_of(mesh.ExtraTexCoords, [&differs](const auto& stream) { return differs(stream, 2); });
}

void LockSourcePositions(const Mesh& mesh, Vector<uint32>& positions, Vector<uint8>& locks)
{
    positions.resize(mesh.Vertices.size());
    {
        // -0 and +0 are one position.
        Vector<Mathematics::Vector3> normalized;
        normalized.reserve(mesh.Vertices.size());
        for (const Vertex& vertex : mesh.Vertices)
            normalized.push_back({vertex.Position[0] == 0.0f ? 0.0f : vertex.Position[0],
                                  vertex.Position[1] == 0.0f ? 0.0f : vertex.Position[1],
                                  vertex.Position[2] == 0.0f ? 0.0f : vertex.Position[2]});
        meshopt_generatePositionRemap(positions.data(), &normalized.front().x, normalized.size(),
                                     sizeof(Mathematics::Vector3));
    }
    locks.assign(mesh.Vertices.size(), 0);
    Vector<uint32> firstVertex(mesh.Vertices.size(), kMeshClusterLODUnusedVertex);
    // A UV seam and a tangent handedness seam keep their discontinuity. Other wedges (hard
    // normals) may collapse across.
    for (uint32 index = 0; index < mesh.Vertices.size(); ++index)
    {
        const uint32 position = positions[index];
        const uint32 previous = firstVertex[position];
        const Vertex& vertex = mesh.Vertices[index];
        if (previous != kMeshClusterLODUnusedVertex &&
            (!std::equal(std::begin(vertex.TexCoords), std::end(vertex.TexCoords),
                         std::begin(mesh.Vertices[previous].TexCoords)) ||
             vertex.Tangent[3] != mesh.Vertices[previous].Tangent[3] ||
             DifferentOptionalAttributes(mesh, index, previous)))
            locks[position] |= meshopt_SimplifyVertex_Protect;
        firstVertex[position] = index;
    }
    Vector<SourceEdge> edges;
    edges.reserve(mesh.Indices.size());
    Vector<uint32> parents(mesh.Indices.size());
    for (uint32 corner = 0; corner < parents.size(); ++corner)
        parents[corner] = corner;
    for (size_t offset = 0; offset < mesh.Indices.size(); offset += 3)
    {
        for (uint32 edge = 0; edge < 3; ++edge)
        {
            const uint32 a = static_cast<uint32>(offset) + edge;
            const uint32 b = static_cast<uint32>(offset) + (edge + 1) % 3;
            const uint32 positionA = positions[mesh.Indices[a]];
            const uint32 positionB = positions[mesh.Indices[b]];
            edges.push_back({EdgeKey(positionA, positionB),
                             positionA < positionB ? a : b, positionA < positionB ? b : a});
        }
    }
    std::sort(edges.begin(), edges.end(), [](const SourceEdge& a, const SourceEdge& b) { return a.Key < b.Key; });
    for (size_t begin = 0; begin < edges.size();)
    {
        size_t end = begin + 1;
        while (end < edges.size() && edges[end].Key == edges[begin].Key)
            ++end;
        if (end - begin != 2)
        {
            // An open edge, or an edge of more than two triangles.
            LockEdge(locks, edges[begin].Key);
            begin = end;
            continue;
        }
        const SourceEdge& first = edges[begin];
        const SourceEdge& second = edges[begin + 1];
        const uint32 firstThird = positions[mesh.Indices[ThirdCorner(first.LowCorner, first.HighCorner)]];
        const uint32 secondThird = positions[mesh.Indices[ThirdCorner(second.LowCorner, second.HighCorner)]];
        const bool firstForward = first.HighCorner % 3 == (first.LowCorner % 3 + 1) % 3;
        const bool secondForward = second.HighCorner % 3 == (second.LowCorner % 3 + 1) % 3;
        if (firstThird == secondThird || firstForward == secondForward)
        {
            // A duplicate face or inconsistent winding.
            LockEdge(locks, first.Key);
            locks[firstThird] |= meshopt_SimplifyVertex_Lock;
            locks[secondThird] |= meshopt_SimplifyVertex_Lock;
        }
        else
        {
            JoinCorners(parents, first.LowCorner, second.LowCorner);
            JoinCorners(parents, first.HighCorner, second.HighCorner);
        }
        begin = end;
    }
    // A position whose corners form more than one fan is a non-manifold vertex.
    std::fill(firstVertex.begin(), firstVertex.end(), kMeshClusterLODUnusedVertex);
    for (uint32 corner = 0; corner < mesh.Indices.size(); ++corner)
    {
        const uint32 position = positions[mesh.Indices[corner]];
        const uint32 root = FindCornerRoot(parents, corner);
        if (firstVertex[position] != kMeshClusterLODUnusedVertex && firstVertex[position] != root)
            locks[position] |= meshopt_SimplifyVertex_Lock;
        firstVertex[position] = root;
    }
}

// True when every triangle has a positive area.
bool AllTrianglesHaveArea(std::span<const Vertex> vertices, std::span<const uint32> indices)
{
    for (size_t offset = 0; offset < indices.size(); offset += 3)
    {
        const auto& first = vertices[indices[offset]].Position;
        const auto& second = vertices[indices[offset + 1]].Position;
        const auto& third = vertices[indices[offset + 2]].Position;
        const Mathematics::Vector3 edgeA{second[0] - first[0], second[1] - first[1], second[2] - first[2]};
        const Mathematics::Vector3 edgeB{third[0] - first[0], third[1] - first[1], third[2] - first[2]};
        if (Mathematics::Vector3::Cross(edgeA, edgeB).LengthSquared() <= 0.0f)
            return false;
    }
    return true;
}

// Removes triangles with two corners at one position: wedges that a collapse joined. Such a
// triangle has no area and no open edge, so the surface stays closed.
void RemovePositionDegenerates(Vector<uint32>& indices, std::span<const uint32> positions)
{
    size_t kept = 0;
    for (size_t offset = 0; offset < indices.size(); offset += 3)
    {
        const uint32 first = positions[indices[offset]];
        const uint32 second = positions[indices[offset + 1]];
        const uint32 third = positions[indices[offset + 2]];
        if (first == second || second == third || third == first)
            continue;
        std::copy_n(indices.begin() + offset, 3, indices.begin() + kept);
        kept += 3;
    }
    indices.resize(kept);
}

// The edges of the triangles that are not shared by exactly two triangles, as position-pair keys
// with their use count. A simplified group with the same border edges joins its neighbors
// without a crack, and keeps every non-manifold edge.
Vector<std::pair<uint64, uint32>> BorderEdges(std::span<const uint32> indices, std::span<const uint32> positions)
{
    Vector<uint64> edges;
    edges.reserve(indices.size());
    for (size_t offset = 0; offset < indices.size(); offset += 3)
        for (size_t corner = 0; corner < 3; ++corner)
            edges.push_back(EdgeKey(positions[indices[offset + corner]], positions[indices[offset + (corner + 1) % 3]]));
    std::sort(edges.begin(), edges.end());
    Vector<std::pair<uint64, uint32>> border;
    for (size_t begin = 0; begin < edges.size();)
    {
        size_t end = begin + 1;
        while (end < edges.size() && edges[end] == edges[begin])
            ++end;
        if (end - begin != 2)
            border.push_back({edges[begin], static_cast<uint32>(end - begin)});
        begin = end;
    }
    return border;
}

struct ClusterBounds
{
    Mathematics::Vector3 Center;
    float Radius = 0.0f;
    float Error = 0.0f;
};

struct Cluster
{
    size_t IndexOffset = 0;
    size_t IndexCount = 0;
    uint32 Producer = kMeshClusterLODSourceGroup;
    ClusterBounds Bounds;
};

// One run of the DAG build over one source mesh. Every level indexes the working vertex pool.
class DagBuilder
{
  public:
    DagBuilder(const Mesh& mesh, const MeshClusterLODConfig& config) : m_Mesh(mesh), m_Config(config) {}

    bool Build(MeshClusterLODDag& dag, String& error);

  private:
    const float* Positions() const { return m_Vertices.front().Position; }

    bool AdmitScratch(String& error) const;
    void Clusterize(std::span<const uint32> indices, uint32 producer, const ClusterBounds* bounds);
    Vector<uint32> Partition();
    void LockGroupBorders(std::span<const uint32> offsets);
    bool SimplifySubset(std::span<const uint32> subset, float ratio, Vector<uint32>& output, float& error) const;
    bool Simplify(std::span<const uint32> merged, Vector<uint32>& output, float& error);
    bool SimplifySloppy(std::span<const uint32> merged, size_t target, Vector<uint32>& output, float& error) const;
    bool IsValidReduction(std::span<const uint32> merged, std::span<const uint32> simplified) const;
    bool CommitThinnedVertices(const ClusterLODInternal::ThinnedPieceResult& thinned, Vector<uint32>& outIndices);
    bool EmitGroup(std::span<const Cluster> clusters, std::span<const uint32> clusterIndices,
                   const ClusterBounds& bounds, uint32 depth, bool terminal, String& error);

    const Mesh& m_Mesh;
    const MeshClusterLODConfig& m_Config;
    Vector<Vertex> m_Vertices;
    Vector<uint32> m_OriginalVertex;
    Vector<uint32> m_Positions;
    Vector<uint8> m_SourceLocks;
    // Non-zero only for canonical positions shared by >1 group in the current partition.
    Vector<uint8> m_GroupBorderLocks;
    // Per position for the current level, then per vertex for meshoptimizer.
    Vector<uint8> m_PositionLocks;
    Vector<uint8> m_VertexLocks;
    Vector<uint32> m_ScratchPositionToLocal;
    Vector<float> m_Attributes;
    Vector<float> m_AttributeWeights;
    Vector<Cluster> m_Clusters;
    Vector<uint32> m_ClusterIndices;
    MeshClusterLODDag m_Dag;
    uint64 m_UnitIndices = 0;
    uint64 m_MeshletCount = 0;
};

bool DagBuilder::AdmitScratch(String& error) const
{
    const uint64 vertices = m_Mesh.Vertices.size();
    const uint64 indices = m_Mesh.Indices.size();
    const uint64 meshlets = meshopt_buildMeshletsBound(indices, m_Config.MeshletVertices,
        std::max<size_t>(1, m_Config.MeshletTriangles / kMeshletMinimumTriangleDivisor));
    // Per vertex: position id, three lock arrays, attributes and the normalized positions. Per
    // index: two levels of cluster indices, merged, simplified, edges and corner parents, then the
    // meshlet arrays of the first clusterization and the units, which hold every level.
    const uint64 bytes = vertices * (2 * sizeof(uint32) + 3 * sizeof(uint8) + m_AttributeWeights.size() * sizeof(float) +
                                     sizeof(Mathematics::Vector3)) +
        indices * (6 * sizeof(uint32) + sizeof(SourceEdge) + sizeof(uint8)) +
        meshlets * (sizeof(meshopt_Meshlet) + sizeof(Cluster)) + 2 * indices * sizeof(uint32);
    if (bytes > m_Config.MaximumScratchBytes)
    {
        error = "Cluster DAG scratch exceeds the limit";
        return false;
    }
    return true;
}

// Splits `indices` into meshlets and appends one cluster per meshlet. Source clusters get their
// own bounds; produced clusters take the bounds of the producer's simplified group.
void DagBuilder::Clusterize(std::span<const uint32> indices, uint32 producer, const ClusterBounds* bounds)
{
    const size_t minimumTriangles = std::max<size_t>(1, m_Config.MeshletTriangles / kMeshletMinimumTriangleDivisor);
    Vector<meshopt_Meshlet> meshlets(meshopt_buildMeshletsBound(indices.size(), m_Config.MeshletVertices, minimumTriangles));
    Vector<uint32> vertices(indices.size());
    Vector<uint8> triangles(indices.size());
    const size_t count = meshopt_buildMeshletsFlex(meshlets.data(), vertices.data(), triangles.data(), indices.data(),
                                                  indices.size(), Positions(), m_Vertices.size(), sizeof(Vertex),
                                                  m_Config.MeshletVertices, minimumTriangles, m_Config.MeshletTriangles,
                                                  0.0f, kMeshletSplitFactor);
    for (size_t index = 0; index < count; ++index)
    {
        const meshopt_Meshlet& meshlet = meshlets[index];
        Cluster cluster;
        cluster.IndexOffset = m_ClusterIndices.size();
        cluster.IndexCount = meshlet.triangle_count * 3;
        cluster.Producer = producer;
        for (size_t corner = 0; corner < cluster.IndexCount; ++corner)
            m_ClusterIndices.push_back(vertices[meshlet.vertex_offset + triangles[meshlet.triangle_offset + corner]]);
        if (bounds)
            cluster.Bounds = *bounds;
        else
        {
            const meshopt_Bounds sphere = meshopt_computeClusterBounds(
                m_ClusterIndices.data() + cluster.IndexOffset, cluster.IndexCount, Positions(), m_Vertices.size(),
                sizeof(Vertex));
            cluster.Bounds = {{sphere.center[0], sphere.center[1], sphere.center[2]}, sphere.radius, 0.0f};
        }
        m_Clusters.push_back(cluster);
    }
}

// Sorts m_Clusters into spatial groups, each one contiguous, and returns the group offsets with
// the end last.
Vector<uint32> DagBuilder::Partition()
{
    const size_t count = m_Clusters.size();
    if (count <= m_Config.MeshletsPerGroup)
        return {0, static_cast<uint32>(count)};
    // The partition joins clusters by shared positions, so a UV seam does not become a group border.
    Vector<uint32> referenced;
    Vector<uint32> counts;
    referenced.reserve(m_ClusterIndices.size());
    counts.reserve(count);
    for (const Cluster& cluster : m_Clusters)
    {
        for (size_t corner = 0; corner < cluster.IndexCount; ++corner)
            referenced.push_back(m_Positions[m_ClusterIndices[cluster.IndexOffset + corner]]);
        counts.push_back(static_cast<uint32>(cluster.IndexCount));
    }
    Vector<uint32> partition(count);
    const size_t groups = meshopt_partitionClusters(partition.data(), referenced.data(), referenced.size(), counts.data(),
                                                    count, Positions(), m_Vertices.size(), sizeof(Vertex),
                                                    m_Config.MeshletsPerGroup);
    Vector<uint32> offsets(groups + 1, 0);
    for (const uint32 group : partition)
        ++offsets[group + 1];
    for (size_t group = 1; group <= groups; ++group)
        offsets[group] += offsets[group - 1];
    Vector<uint32> write(offsets.begin(), offsets.end() - 1);
    Vector<Cluster> sorted(count);
    for (size_t cluster = 0; cluster < count; ++cluster)
        sorted[write[partition[cluster]]++] = m_Clusters[cluster];
    m_Clusters = std::move(sorted);
    return offsets;
}

// Locks every position that more than one group of this level uses, then expands the position
// locks to the vertex locks meshoptimizer reads.
void DagBuilder::LockGroupBorders(std::span<const uint32> offsets)
{
    m_PositionLocks = m_SourceLocks;
    m_GroupBorderLocks.assign(m_SourceLocks.size(), 0);
    Vector<uint32> owner(m_SourceLocks.size(), kMeshClusterLODUnusedVertex);
    for (uint32 group = 0; group + 1 < offsets.size(); ++group)
    {
        for (uint32 cluster = offsets[group]; cluster < offsets[group + 1]; ++cluster)
        {
            const Cluster& source = m_Clusters[cluster];
            for (size_t corner = 0; corner < source.IndexCount; ++corner)
            {
                const uint32 position = m_Positions[m_ClusterIndices[source.IndexOffset + corner]];
                if (owner[position] != kMeshClusterLODUnusedVertex && owner[position] != group)
                {
                    m_PositionLocks[position] |= meshopt_SimplifyVertex_Lock;
                    m_GroupBorderLocks[position] = 1;
                }
                owner[position] = group;
            }
        }
    }
    m_VertexLocks.resize(m_Vertices.size());
    for (size_t vertex = 0; vertex < m_VertexLocks.size(); ++vertex)
        m_VertexLocks[vertex] = m_PositionLocks[m_Positions[vertex]];
}

// True when no triangle mixes tangent handedness: a normal map would shade it wrong.
bool KeepsTangentHandedness(std::span<const Vertex> vertices, std::span<const uint32> indices)
{
    for (size_t offset = 0; offset < indices.size(); offset += 3)
    {
        const float handedness = vertices[indices[offset]].Tangent[3];
        if (vertices[indices[offset + 1]].Tangent[3] != handedness ||
            vertices[indices[offset + 2]].Tangent[3] != handedness)
            return false;
    }
    return true;
}

// The result has positive-area triangles that keep their tangent handedness, and the border
// edges of the group: no seam and no group border opens, and every non-manifold edge stays.
bool DagBuilder::IsValidReduction(std::span<const uint32> merged, std::span<const uint32> simplified) const
{
    return !simplified.empty() && simplified.size() < merged.size() && AllTrianglesHaveArea(m_Vertices, simplified) &&
        (!KeepsTangentHandedness(m_Vertices, merged) || KeepsTangentHandedness(m_Vertices, simplified)) &&
        BorderEdges(simplified, m_Positions) == BorderEdges(merged, m_Positions);
}

// Clusters vertices without topology limits. Accepts the result only when it keeps the group's
// border edges, so the locked group borders stay watertight.
bool DagBuilder::SimplifySloppy(std::span<const uint32> merged, size_t target, Vector<uint32>& output,
                                float& error) const
{
    Vector<uint32> local(m_Vertices.size(), kMeshClusterLODUnusedVertex);
    Vector<uint32> vertices;
    Vector<Mathematics::Vector3> positions;
    Vector<uint8> fixed;
    Vector<uint32> indices;
    indices.reserve(merged.size());
    for (const uint32 index : merged)
    {
        if (local[index] == kMeshClusterLODUnusedVertex)
        {
            local[index] = static_cast<uint32>(vertices.size());
            vertices.push_back(index);
            const auto& position = m_Vertices[index].Position;
            positions.push_back({position[0], position[1], position[2]});
            fixed.push_back((m_VertexLocks[index] & meshopt_SimplifyVertex_Lock) != 0 ? 1 : 0);
        }
        indices.push_back(local[index]);
    }
    const float scale = meshopt_simplifyScale(&positions.front().x, positions.size(), sizeof(Mathematics::Vector3));
    if (!(scale > 0.0f))
        return false;
    Vector<uint32> sloppy(indices.size());
    float relativeError = 0.0f;
    const size_t count = meshopt_simplifySloppy(sloppy.data(), indices.data(), indices.size(), &positions.front().x,
                                                positions.size(), sizeof(Mathematics::Vector3), fixed.data(), target,
                                                std::numeric_limits<float>::max(), &relativeError);
    sloppy.resize(count);
    for (uint32& index : sloppy)
        index = vertices[index];
    RemovePositionDegenerates(sloppy, m_Positions);
    error = relativeError * kSloppyErrorFactor * scale;
    if (!std::isfinite(error) || !IsValidReduction(merged, sloppy))
        return false;
    output = std::move(sloppy);
    return true;
}

bool DagBuilder::SimplifySubset(std::span<const uint32> subset, float ratio, Vector<uint32>& output,
                                float& error) const
{
    const size_t target = std::max<size_t>(3, (static_cast<size_t>((subset.size() / 3) * ratio)) * 3);
    // The error is in mesh units, so every group of the mesh shares one scale.
    constexpr uint32 kOptions = meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive |
                                meshopt_SimplifyErrorClamped;
    output.resize(subset.size());
    error = 0.0f;
    output.resize(meshopt_simplifyWithAttributes(
        output.data(), subset.data(), subset.size(), Positions(), m_Vertices.size(), sizeof(Vertex),
        m_Attributes.data(), m_AttributeWeights.size() * sizeof(float), m_AttributeWeights.data(),
        m_AttributeWeights.size(), m_VertexLocks.data(),
        target, std::numeric_limits<float>::max(), kOptions, &error));
    RemovePositionDegenerates(output, m_Positions);
    // Attribute-aware simplification can retain three distinct but collinear vertices. Deleting
    // only that triangle could break the locked shared border, so such a result is not used.
    if (!std::isfinite(error) || error < 0.0f || !IsValidReduction(subset, output))
        output.clear();
    if (m_Config.AllowPositionOnlyFallback && (output.empty() || output.size() > target))
    {
        Vector<uint32> sloppy;
        float sloppyError = 0.0f;
        if (SimplifySloppy(subset, target, sloppy, sloppyError) && (output.empty() || sloppy.size() < output.size()))
        {
            output = std::move(sloppy);
            error = sloppyError;
        }
    }
    return !output.empty();
}

bool DagBuilder::CommitThinnedVertices(const ClusterLODInternal::ThinnedPieceResult& thinned,
                                       Vector<uint32>& outIndices)
{
    if (thinned.NewVertices.empty() || thinned.Triangles.empty())
        return false;
    const uint64 newVertexCount = static_cast<uint64>(m_Vertices.size()) + thinned.NewVertices.size();
    if (newVertexCount > m_Config.MaximumGeometryBytes / sizeof(Vertex))
        return false;

    const uint32 baseVertex = static_cast<uint32>(m_Vertices.size());
    const uint32 basePos = static_cast<uint32>(m_SourceLocks.size());
    const size_t attrStride = m_AttributeWeights.size();
    m_Vertices.reserve(static_cast<size_t>(newVertexCount));
    m_OriginalVertex.reserve(static_cast<size_t>(newVertexCount));
    m_Positions.reserve(static_cast<size_t>(newVertexCount));
    m_VertexLocks.reserve(static_cast<size_t>(newVertexCount));
    m_Attributes.reserve(static_cast<size_t>(newVertexCount) * attrStride);
    m_SourceLocks.resize(basePos + thinned.PositionGroupCount, 0);
    m_PositionLocks.resize(basePos + thinned.PositionGroupCount, 0);
    m_GroupBorderLocks.resize(basePos + thinned.PositionGroupCount, 0);
    m_ScratchPositionToLocal.resize(basePos + thinned.PositionGroupCount, kMeshClusterLODUnusedVertex);

    for (const auto& added : thinned.NewVertices)
    {
        Vertex v = m_Vertices[added.SourceVertex];
        v.Position[0] = added.Position.x;
        v.Position[1] = added.Position.y;
        v.Position[2] = added.Position.z;
        const uint32 newPosId = basePos + added.PositionGroup;
        const uint8 sourceLock = m_SourceLocks[m_Positions[added.SourceVertex]] & meshopt_SimplifyVertex_Protect;
        m_SourceLocks[newPosId] |= sourceLock;
        m_PositionLocks[newPosId] |= sourceLock;
        m_Vertices.push_back(v);
        m_OriginalVertex.push_back(m_OriginalVertex[added.SourceVertex]);
        m_Positions.push_back(newPosId);
        m_VertexLocks.push_back(sourceLock);
        const float* srcAttr = m_Attributes.data() + static_cast<size_t>(added.SourceVertex) * attrStride;
        m_Attributes.insert(m_Attributes.end(), srcAttr, srcAttr + attrStride);
    }

    outIndices.clear();
    outIndices.reserve(thinned.Triangles.size());
    for (const uint32 localIdx : thinned.Triangles)
        outIndices.push_back(baseVertex + localIdx);
    return AllTrianglesHaveArea(m_Vertices, outIndices);
}

// Simplifies one group to about half. False when the group does not reduce enough: then it is
// terminal and keeps its clusters.
bool DagBuilder::Simplify(std::span<const uint32> merged, Vector<uint32>& output, float& error)
{
    if (m_Config.PreserveThinPieceArea && !m_Mesh.IsSkinned() && !m_Mesh.HasMorphTargets())
    {
        if (m_ScratchPositionToLocal.size() < m_SourceLocks.size())
            m_ScratchPositionToLocal.resize(m_SourceLocks.size(), kMeshClusterLODUnusedVertex);
        ClusterLODInternal::ThinPieceSet thinSet = ClusterLODInternal::FindThinPieces(
            merged, m_Positions, m_GroupBorderLocks, m_ScratchPositionToLocal);
        if (!thinSet.Pieces.empty())
            ClusterLODInternal::SetAsideWideThinPieces(merged, m_Vertices, m_Positions, thinSet);
        if (!thinSet.Pieces.empty())
        {
            size_t pieceTriangles = 0;
            for (const auto& piece : thinSet.Pieces)
                pieceTriangles += piece.size();
            const size_t pieceTarget = std::max<size_t>(
                1, static_cast<size_t>(static_cast<double>(pieceTriangles) * kSimplifyRatio));
            const ClusterLODInternal::ThinnedPieceResult thinned = ClusterLODInternal::ThinClusterPieces(
                merged, m_Vertices, m_Positions, thinSet, pieceTarget, m_Config.ThinPieceAreaScale);

            // Validate triangle areas before appending new vertices to the working pool.
            bool thinnedValid = !thinned.Triangles.empty() && !thinned.NewVertices.empty() &&
                static_cast<uint64>(m_Vertices.size()) + thinned.NewVertices.size() <=
                    m_Config.MaximumGeometryBytes / sizeof(Vertex);
            for (size_t offset = 0; thinnedValid && offset < thinned.Triangles.size(); offset += 3)
            {
                const auto& a = thinned.NewVertices[thinned.Triangles[offset]].Position;
                const auto& b = thinned.NewVertices[thinned.Triangles[offset + 1]].Position;
                const auto& c = thinned.NewVertices[thinned.Triangles[offset + 2]].Position;
                if (Mathematics::Vector3::Cross(b - a, c - a).LengthSquared() <= 0.0f)
                    thinnedValid = false;
            }

            if (thinnedValid)
            {
                Vector<uint32> restIndices;
                restIndices.reserve(thinSet.RestTriangles.size() * 3);
                for (const uint32 tri : thinSet.RestTriangles)
                {
                    restIndices.push_back(merged[static_cast<size_t>(tri) * 3 + 0]);
                    restIndices.push_back(merged[static_cast<size_t>(tri) * 3 + 1]);
                    restIndices.push_back(merged[static_cast<size_t>(tri) * 3 + 2]);
                }

                Vector<uint32> restSimplified;
                float restError = 0.0f;
                if (!restIndices.empty())
                {
                    // When thinning drives reduction, keep `rest` (e.g. thick branches among twigs)
                    // within the thinning error budget so it does not hold foliage detail back.
                    const float budget = std::max(thinned.Error, 1.0e-6f);
                    for (const float ratio : {kSimplifyRatio, 0.75f, 0.9f})
                    {
                        Vector<uint32> candidate;
                        float candidateError = 0.0f;
                        if (SimplifySubset(restIndices, ratio, candidate, candidateError) &&
                            candidateError <= budget)
                        {
                            restSimplified = std::move(candidate);
                            restError = candidateError;
                            break;
                        }
                    }
                    if (restSimplified.empty())
                        restSimplified = std::move(restIndices);
                }

                const size_t combinedSize = thinned.Triangles.size() + restSimplified.size();
                if (combinedSize > 0 && combinedSize <= static_cast<size_t>(merged.size() * kStuckRatio))
                {
                    Vector<uint32> thinnedIndices;
                    if (CommitThinnedVertices(thinned, thinnedIndices))
                    {
                        output = std::move(thinnedIndices);
                        output.insert(output.end(), restSimplified.begin(), restSimplified.end());
                        error = std::max(thinned.Error, restError);
                        return true;
                    }
                }
            }
            return false;
        }
    }

    if (!SimplifySubset(merged, kSimplifyRatio, output, error))
        return false;
    return output.size() <= static_cast<size_t>(merged.size() * kStuckRatio);
}

// Appends one group and its units: the clusters of one producer join one unit.
bool DagBuilder::EmitGroup(std::span<const Cluster> clusters, std::span<const uint32> clusterIndices,
                           const ClusterBounds& bounds, uint32 depth, bool terminal, String& error)
{
    if (m_Dag.Groups.size() >= m_Config.MaximumGroups)
    {
        error = "Cluster DAG exceeds the group limit";
        return false;
    }
    const auto group = static_cast<uint32>(m_Dag.Groups.size());
    m_Dag.Groups.push_back({bounds.Center, bounds.Radius, bounds.Error, depth, terminal});
    Vector<const Cluster*> ordered;
    ordered.reserve(clusters.size());
    for (const Cluster& cluster : clusters)
        ordered.push_back(&cluster);
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const Cluster* a, const Cluster* b) { return a->Producer < b->Producer; });
    for (const Cluster* cluster : ordered)
    {
        if (m_Dag.Units.empty() || m_Dag.Units.back().Group != group || m_Dag.Units.back().Producer != cluster->Producer)
            m_Dag.Units.push_back({group, cluster->Producer, {}, {}});
        auto& unit = m_Dag.Units.back();
        unit.MeshletTriangleCounts.push_back(static_cast<uint16>(cluster->IndexCount / 3));
        ++m_MeshletCount;
        auto& indices = unit.Indices;
        indices.insert(indices.end(), clusterIndices.begin() + cluster->IndexOffset,
                       clusterIndices.begin() + cluster->IndexOffset + cluster->IndexCount);
        m_UnitIndices += cluster->IndexCount;
    }
    const uint64 bytes = m_Vertices.size() * sizeof(Vertex) + m_UnitIndices * sizeof(uint32);
    const uint64 metadata = m_Dag.Groups.size() * sizeof(MeshClusterLODDagGroup) +
        m_Dag.Units.size() * sizeof(MeshClusterLODDagUnit) + m_MeshletCount * sizeof(uint16);
    if (bytes > m_Config.MaximumGeometryBytes || metadata > m_Config.MaximumMetadataBytes)
    {
        error = "Cluster DAG exceeds the geometry or metadata limit";
        return false;
    }
    return true;
}

bool DagBuilder::Build(MeshClusterLODDag& dag, String& error)
{
    m_AttributeWeights.assign(std::begin(kAttributeWeights), std::end(kAttributeWeights));
    std::vector<std::pair<const Vector<float>*, size_t>> extra;
    auto addStream = [this, &extra](const Vector<float>& data, size_t width)
    {
        if (!data.empty())
        {
            extra.emplace_back(&data, width);
            m_AttributeWeights.insert(m_AttributeWeights.end(), width, 0.5f);
        }
    };
    addStream(m_Mesh.Color0, 4);
    addStream(m_Mesh.TexCoords1, 2);
    for (const auto& stream : m_Mesh.ExtraTexCoords)
        addStream(stream, 2);
    if (!AdmitScratch(error))
        return false;
    m_Vertices = m_Mesh.Vertices;
    m_OriginalVertex.resize(m_Vertices.size());
    for (uint32 i = 0; i < static_cast<uint32>(m_Vertices.size()); ++i)
        m_OriginalVertex[i] = i;
    LockSourcePositions(m_Mesh, m_Positions, m_SourceLocks);
    m_VertexLocks.resize(m_Vertices.size());
    m_Attributes.reserve(m_Vertices.size() * m_AttributeWeights.size());
    for (size_t index = 0; index < m_Vertices.size(); ++index)
    {
        const Vertex& vertex = m_Vertices[index];
        m_Attributes.insert(m_Attributes.end(), std::begin(vertex.Normal), std::end(vertex.Normal));
        m_Attributes.insert(m_Attributes.end(), std::begin(vertex.TexCoords), std::end(vertex.TexCoords));
        for (const auto& [stream, width] : extra)
            m_Attributes.insert(m_Attributes.end(), stream->data() + index * width,
                                stream->data() + (index + 1) * width);
    }
    Clusterize(m_Mesh.Indices, kMeshClusterLODSourceGroup, nullptr);
    Vector<uint32> merged;
    Vector<uint32> simplified;
    uint32 depth = 0;
    while (m_Clusters.size() > 1)
    {
        if (depth >= kMaximumDepth || IsAssetDecodeCancelled())
        {
            error = depth >= kMaximumDepth ? "Cluster DAG exceeds the level limit" : "Cluster generation cancelled";
            return false;
        }
        const Vector<uint32> offsets = Partition();
        LockGroupBorders(offsets);
        // This level's clusters; the simplified groups fill m_Clusters with the next level.
        const Vector<Cluster> levelClusters = std::exchange(m_Clusters, {});
        const Vector<uint32> levelIndices = std::exchange(m_ClusterIndices, {});
        for (uint32 group = 0; group + 1 < offsets.size(); ++group)
        {
            const std::span<const Cluster> members(levelClusters.data() + offsets[group], offsets[group + 1] - offsets[group]);
            merged.clear();
            Vector<float> centers;
            Vector<float> radii;
            float childError = 0.0f;
            for (const Cluster& cluster : members)
            {
                merged.insert(merged.end(), levelIndices.begin() + cluster.IndexOffset,
                              levelIndices.begin() + cluster.IndexOffset + cluster.IndexCount);
                centers.insert(centers.end(), {cluster.Bounds.Center.x, cluster.Bounds.Center.y, cluster.Bounds.Center.z});
                radii.push_back(cluster.Bounds.Radius);
                childError = std::max(childError, cluster.Bounds.Error);
            }
            const meshopt_Bounds sphere = meshopt_computeSphereBounds(centers.data(), members.size(), 3 * sizeof(float),
                                                                      radii.data(), sizeof(float));
            ClusterBounds bounds{{sphere.center[0], sphere.center[1], sphere.center[2]}, sphere.radius, childError};
            float simplifyError = 0.0f;
            const bool reduced = Simplify(merged, simplified, simplifyError);
            if (reduced)
                bounds.Error = std::max(childError, simplifyError);
            if (!EmitGroup(members, levelIndices, bounds, depth, !reduced, error))
                return false;
            if (reduced)
                Clusterize(simplified, static_cast<uint32>(m_Dag.Groups.size() - 1), &bounds);
        }
        ++depth;
    }
    if (m_Clusters.size() == 1)
    {
        if (!EmitGroup(m_Clusters, m_ClusterIndices, m_Clusters.front().Bounds, depth, true, error))
            return false;
    }
    if (IsAssetDecodeCancelled())
    {
        error = "Cluster generation cancelled";
        return false;
    }
    if (m_Vertices.size() > m_Mesh.Vertices.size())
    {
        const size_t baseCount = m_Mesh.Vertices.size();
        const size_t extraCount = m_Vertices.size() - baseCount;
        m_Dag.ExtraVertices.assign(m_Vertices.begin() + baseCount, m_Vertices.end());
        auto copyStream = [this, baseCount, extraCount](const Vector<float>& src, size_t width, Vector<float>& dst)
        {
            if (src.empty())
                return;
            dst.reserve(extraCount * width);
            for (size_t i = baseCount; i < m_Vertices.size(); ++i)
            {
                const uint32 orig = m_OriginalVertex[i];
                dst.insert(dst.end(), src.data() + orig * width, src.data() + (orig + 1) * width);
            }
        };
        copyStream(m_Mesh.Color0, 4, m_Dag.ExtraColor0);
        copyStream(m_Mesh.TexCoords1, 2, m_Dag.ExtraTexCoords1);
        if (!m_Mesh.ExtraTexCoords.empty())
        {
            m_Dag.ExtraTexCoords.resize(m_Mesh.ExtraTexCoords.size());
            for (size_t s = 0; s < m_Mesh.ExtraTexCoords.size(); ++s)
                copyStream(m_Mesh.ExtraTexCoords[s], 2, m_Dag.ExtraTexCoords[s]);
        }
    }
    dag = std::move(m_Dag);
    return true;
}

#endif

} // namespace

bool IsMeshClusterLODUnitInLevel(uint32 unitGroupDepth, bool unitGroupTerminal, uint32 depth)
{
    return unitGroupTerminal ? unitGroupDepth <= depth : unitGroupDepth == depth;
}

void CopyMeshClusterLODPlacement(const Mesh& source, Mesh& destination)
{
    destination.Name = source.Name;
    destination.MaterialIndex = source.MaterialIndex;
    destination.SourceNodeIndex = source.SourceNodeIndex;
    destination.SourceNodeParentIndex = source.SourceNodeParentIndex;
    std::copy(std::begin(source.SourceNodeTransform), std::end(source.SourceNodeTransform),
              std::begin(destination.SourceNodeTransform));
    std::copy(std::begin(source.SourceNodeLocalTransform), std::end(source.SourceNodeLocalTransform),
              std::begin(destination.SourceNodeLocalTransform));
    destination.ExtraPlacements = source.ExtraPlacements;
}

Mesh CompactMeshClusterLODTriangles(const Mesh& source, std::span<const uint32> indices,
                                   std::span<uint32> remap, Vector<uint32>& sourceVertices)
{
    Mesh result;
    CopyMeshClusterLODPlacement(source, result);
    result.Indices.reserve(indices.size());
    sourceVertices.clear();
    sourceVertices.reserve(std::min(indices.size(), source.Vertices.size()));
    for (const uint32 index : indices)
    {
        if (remap[index] == kMeshClusterLODUnusedVertex)
        {
            remap[index] = static_cast<uint32>(sourceVertices.size());
            sourceVertices.push_back(index);
        }
    }
    result.Vertices.reserve(sourceVertices.size());
    const bool copySkin = source.IsSkinned();
    const bool copySkin1 = source.HasSkinning1();
    if (copySkin)
    {
        result.Skinned = true;
        result.Joints0.reserve(sourceVertices.size() * 4u);
        result.Weights0.reserve(sourceVertices.size() * 4u);
        if (copySkin1)
        {
            result.Joints1.reserve(sourceVertices.size() * 4u);
            result.Weights1.reserve(sourceVertices.size() * 4u);
        }
    }
    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    for (const uint32 index : sourceVertices)
    {
        result.Vertices.push_back(source.Vertices[index]);
        if (copySkin)
        {
            for (size_t c = 0; c < 4; ++c)
            {
                result.Joints0.push_back(source.Joints0[index * 4u + c]);
                result.Weights0.push_back(source.Weights0[index * 4u + c]);
                if (copySkin1)
                {
                    result.Joints1.push_back(source.Joints1[index * 4u + c]);
                    result.Weights1.push_back(source.Weights1[index * 4u + c]);
                }
            }
        }
        const auto& position = source.Vertices[index].Position;
        bounds.Expand({position[0], position[1], position[2]});
    }
    if (source.HasMorphTargets())
    {
        result.MorphTargetDefaultWeights = source.MorphTargetDefaultWeights;
        result.MorphTargets.reserve(source.MorphTargets.size());
        for (const MorphTarget& target : source.MorphTargets)
        {
            MorphTarget outTarget;
            outTarget.Name = target.Name;
            const bool copyNormals = !target.NormalDeltas.empty();
            const bool copyTangents = !target.TangentDeltas.empty();
            for (size_t i = 0; i < target.VertexIndices.size(); ++i)
            {
                const uint32 srcVertex = target.VertexIndices[i];
                const uint32 dstVertex = srcVertex < remap.size() ? remap[srcVertex] : kMeshClusterLODUnusedVertex;
                if (dstVertex == kMeshClusterLODUnusedVertex)
                    continue;
                outTarget.VertexIndices.push_back(dstVertex);
                for (size_t axis = 0; axis < 3; ++axis)
                {
                    outTarget.PositionDeltas.push_back(target.PositionDeltas[i * 3u + axis]);
                    if (copyNormals)
                        outTarget.NormalDeltas.push_back(target.NormalDeltas[i * 3u + axis]);
                    if (copyTangents)
                        outTarget.TangentDeltas.push_back(target.TangentDeltas[i * 3u + axis]);
                }
            }
            if (!outTarget.VertexIndices.empty())
            {
                // Keep VertexIndices strictly ascending after remapping to local vertex order.
                Vector<size_t> order(outTarget.VertexIndices.size());
                for (size_t i = 0; i < order.size(); ++i)
                    order[i] = i;
                std::sort(order.begin(), order.end(), [&](size_t a, size_t b)
                { return outTarget.VertexIndices[a] < outTarget.VertexIndices[b]; });
                MorphTarget sortedTarget;
                sortedTarget.Name = std::move(outTarget.Name);
                sortedTarget.VertexIndices.reserve(order.size());
                sortedTarget.PositionDeltas.reserve(order.size() * 3u);
                if (copyNormals)
                    sortedTarget.NormalDeltas.reserve(order.size() * 3u);
                if (copyTangents)
                    sortedTarget.TangentDeltas.reserve(order.size() * 3u);
                for (const size_t idx : order)
                {
                    sortedTarget.VertexIndices.push_back(outTarget.VertexIndices[idx]);
                    for (size_t axis = 0; axis < 3; ++axis)
                    {
                        sortedTarget.PositionDeltas.push_back(outTarget.PositionDeltas[idx * 3u + axis]);
                        if (copyNormals)
                            sortedTarget.NormalDeltas.push_back(outTarget.NormalDeltas[idx * 3u + axis]);
                        if (copyTangents)
                            sortedTarget.TangentDeltas.push_back(outTarget.TangentDeltas[idx * 3u + axis]);
                    }
                }
                result.MorphTargets.push_back(std::move(sortedTarget));
            }
        }
    }
    for (const uint32 index : indices)
        result.Indices.push_back(remap[index]);
    for (const uint32 index : sourceVertices)
        remap[index] = kMeshClusterLODUnusedVertex;
    for (size_t axis = 0; axis < 3; ++axis)
    {
        result.MinBounds[axis] = bounds.min[axis];
        result.MaxBounds[axis] = bounds.max[axis];
    }
    return result;
}

void AppendMeshClusterLODExtraVertices(Mesh& mesh, const MeshClusterLODDag& dag)
{
    if (dag.ExtraVertices.empty())
        return;
    mesh.Vertices.insert(mesh.Vertices.end(), dag.ExtraVertices.begin(), dag.ExtraVertices.end());
    if (!mesh.Color0.empty() && !dag.ExtraColor0.empty())
        mesh.Color0.insert(mesh.Color0.end(), dag.ExtraColor0.begin(), dag.ExtraColor0.end());
    if (!mesh.TexCoords1.empty() && !dag.ExtraTexCoords1.empty())
        mesh.TexCoords1.insert(mesh.TexCoords1.end(), dag.ExtraTexCoords1.begin(), dag.ExtraTexCoords1.end());
    for (size_t s = 0; s < mesh.ExtraTexCoords.size() && s < dag.ExtraTexCoords.size(); ++s)
    {
        if (!mesh.ExtraTexCoords[s].empty() && !dag.ExtraTexCoords[s].empty())
            mesh.ExtraTexCoords[s].insert(mesh.ExtraTexCoords[s].end(),
                                          dag.ExtraTexCoords[s].begin(), dag.ExtraTexCoords[s].end());
    }
    for (const Vertex& v : dag.ExtraVertices)
    {
        for (size_t axis = 0; axis < 3; ++axis)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], v.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], v.Position[axis]);
        }
    }
}

bool GenerateMeshClusterLODDag(const Mesh& mesh, const MeshClusterLODConfig& config, MeshClusterLODDag& dag,
                               String& error)
{
    error.clear();
    if (!ValidateInput(mesh, config, error))
        return false;
    if (IsAssetDecodeCancelled())
    {
        error = "Cluster generation cancelled";
        return false;
    }
#if !defined(GE_HAVE_MESHOPTIMIZER)
    (void)dag;
    error = "Cluster generation requires meshoptimizer";
    return false;
#else
    DagBuilder builder(mesh, config);
    return builder.Build(dag, error);
#endif
}

} // namespace GameEngine
