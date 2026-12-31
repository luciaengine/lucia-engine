// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).

#include "Engine/Rendering/ClusterLOD/ClusterLODGpuBuilder.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace GameEngine::Engine::Renderer
{
namespace
{
struct ClusterRange
{
    uint32 Start = 0u;
    uint32 Count = 0u;
    uint32 PermanentCount = 0u;
    uint32 FirstMissingPage = 0u;
    bool HasMissingChildPage = false;
};

void AppendUnitPayload(const ClusterLODGpuUnitPayload& payload, float selfError, float parentError,
                       uint32 pageIndex, bool childrenMissing, ClusterLODGpuHierarchy& out)
{
    if (payload.Clusters.empty())
        return;
    const uint32 vBase = static_cast<uint32>(out.Vertices.size());
    const uint32 iBase = static_cast<uint32>(out.Indices.size());
    const uint32 dBase = static_cast<uint32>(out.MorphDeltas.size());
    const bool hasAnySkin = !payload.VertexSkins.empty() || !out.VertexSkins.empty();
    const bool hasAnyMorph = !payload.MorphHeaders.empty() || !out.MorphHeaders.empty();

    if (hasAnySkin && out.VertexSkins.size() < out.Vertices.size())
        out.VertexSkins.resize(out.Vertices.size());
    if (hasAnyMorph && out.MorphHeaders.size() < out.Vertices.size())
        out.MorphHeaders.resize(out.Vertices.size());

    out.Vertices.insert(out.Vertices.end(), payload.Vertices.begin(), payload.Vertices.end());
    if (hasAnySkin)
    {
        if (!payload.VertexSkins.empty())
            out.VertexSkins.insert(out.VertexSkins.end(), payload.VertexSkins.begin(), payload.VertexSkins.end());
        else
            out.VertexSkins.resize(out.Vertices.size());
    }
    if (hasAnyMorph)
    {
        if (!payload.MorphHeaders.empty())
        {
            for (const ClusterLODMorphHeaderGPU& hdr : payload.MorphHeaders)
                out.MorphHeaders.push_back(ClusterLODMorphHeaderGPU{hdr.firstDelta + dBase, hdr.deltaCount});
            out.MorphDeltas.insert(out.MorphDeltas.end(), payload.MorphDeltas.begin(), payload.MorphDeltas.end());
        }
        else
        {
            out.MorphHeaders.resize(out.Vertices.size());
        }
    }
    out.Indices.insert(out.Indices.end(), payload.Indices.begin(), payload.Indices.end());

    const uint32 flags = childrenMissing ? kClusterLODFlagChildrenMissing : 0u;
    for (ClusterLODClusterGPU cg : payload.Clusters)
    {
        cg.geomRange[0] += vBase;
        cg.geomRange[2] += iBase;
        cg.lodErrorAndFlags[0] = selfError;
        cg.lodErrorAndFlags[1] = parentError;
        std::memcpy(&cg.lodErrorAndFlags[2], &pageIndex, sizeof(uint32));
        std::memcpy(&cg.lodErrorAndFlags[3], &flags, sizeof(uint32));
        out.Clusters.push_back(cg);
    }
}

void AppendBoundedClusters(const Mesh& unitMesh, float selfError, float parentError, uint32 pageIndex,
                           bool childrenMissing, ClusterLODGpuUnitPayload& out)
{
    if (unitMesh.Vertices.empty() || unitMesh.Indices.size() < 3)
        return;

    FlatMap<uint32, uint32> localRemap;
    std::vector<uint32> localVertIndices;
    std::vector<uint32> localTriIndices;
    localRemap.Reserve(kClusterLODMaxVertices);
    localVertIndices.reserve(kClusterLODMaxVertices);
    localTriIndices.reserve(kClusterLODMaxTriangles * 3u);

    // Pre-index sparse morph deltas by source vertex once per unit mesh.
    const bool copyMorph = unitMesh.HasMorphTargets();
    struct PerVertMorphDelta
    {
        uint32 TargetIndex = 0u;
        Mathematics::Vector3 PosDelta{};
        Mathematics::Vector3 NormalDelta{};
    };
    FlatMap<uint32, std::vector<PerVertMorphDelta>> morphByVertex;
    if (copyMorph)
    {
        for (uint32 ti = 0u; ti < static_cast<uint32>(unitMesh.MorphTargets.size()); ++ti)
        {
            const MorphTarget& target = unitMesh.MorphTargets[ti];
            const bool hasNorm = target.NormalDeltas.size() == target.VertexIndices.size() * 3u;
            for (size_t i = 0u; i < target.VertexIndices.size(); ++i)
            {
                PerVertMorphDelta md{};
                md.TargetIndex = ti;
                md.PosDelta = {target.PositionDeltas[i * 3u + 0u],
                               target.PositionDeltas[i * 3u + 1u],
                               target.PositionDeltas[i * 3u + 2u]};
                if (hasNorm)
                {
                    md.NormalDelta = {target.NormalDeltas[i * 3u + 0u],
                                      target.NormalDeltas[i * 3u + 1u],
                                      target.NormalDeltas[i * 3u + 2u]};
                }
                morphByVertex.GetOrInsert(target.VertexIndices[i]).push_back(md);
            }
        }
    }

    auto flushCluster = [&]()
    {
        if (localTriIndices.empty())
            return;

        const uint32 vBase = static_cast<uint32>(out.Vertices.size());
        const uint32 iBase = static_cast<uint32>(out.Indices.size());

        constexpr float kFMax = std::numeric_limits<float>::max();
        constexpr float kFLow = std::numeric_limits<float>::lowest();
        Mathematics::Vector3 minB(kFMax, kFMax, kFMax);
        Mathematics::Vector3 maxB(kFLow, kFLow, kFLow);

        const bool copySkin = unitMesh.IsSkinned();
        const bool copySkin1 = unitMesh.HasSkinning1();
        for (uint32 srcVert : localVertIndices)
        {
            const Vertex& sv = unitMesh.Vertices[srcVert];
            ClusterLODVertexGPU gv{};
            gv.posU[0] = sv.Position[0];
            gv.posU[1] = sv.Position[1];
            gv.posU[2] = sv.Position[2];
            gv.posU[3] = sv.TexCoords[0];
            gv.normalV[0] = sv.Normal[0];
            gv.normalV[1] = sv.Normal[1];
            gv.normalV[2] = sv.Normal[2];
            gv.normalV[3] = sv.TexCoords[1];
            out.Vertices.push_back(gv);
            if (copySkin)
            {
                ClusterLODVertexSkinGPU sk{};
                for (size_t c = 0; c < 4; ++c)
                {
                    sk.joints0[c] = unitMesh.Joints0[srcVert * 4u + c];
                    sk.weights0[c] = unitMesh.Weights0[srcVert * 4u + c];
                    if (copySkin1)
                    {
                        sk.joints1[c] = unitMesh.Joints1[srcVert * 4u + c];
                        sk.weights1[c] = unitMesh.Weights1[srcVert * 4u + c];
                    }
                }
                out.VertexSkins.push_back(sk);
            }
            if (copyMorph)
            {
                ClusterLODMorphHeaderGPU hdr{};
                hdr.firstDelta = static_cast<uint32>(out.MorphDeltas.size());
                if (const auto* list = morphByVertex.Find(srcVert))
                {
                    hdr.deltaCount = static_cast<uint32>(list->size());
                    for (const PerVertMorphDelta& md : *list)
                    {
                        ClusterLODMorphDeltaGPU gd{};
                        gd.posDelta[0] = md.PosDelta.x;
                        gd.posDelta[1] = md.PosDelta.y;
                        gd.posDelta[2] = md.PosDelta.z;
                        gd.normalDeltaAndTarget[0] = md.NormalDelta.x;
                        gd.normalDeltaAndTarget[1] = md.NormalDelta.y;
                        gd.normalDeltaAndTarget[2] = md.NormalDelta.z;
                        std::memcpy(&gd.normalDeltaAndTarget[3], &md.TargetIndex, sizeof(uint32));
                        out.MorphDeltas.push_back(gd);
                    }
                }
                out.MorphHeaders.push_back(hdr);
            }

            minB.x = std::min(minB.x, sv.Position[0]);
            minB.y = std::min(minB.y, sv.Position[1]);
            minB.z = std::min(minB.z, sv.Position[2]);
            maxB.x = std::max(maxB.x, sv.Position[0]);
            maxB.y = std::max(maxB.y, sv.Position[1]);
            maxB.z = std::max(maxB.z, sv.Position[2]);
        }

        const Mathematics::Vector3 center = (minB + maxB) * 0.5f;
        float radiusSq = 0.0f;
        for (uint32 srcVert : localVertIndices)
        {
            const Vertex& sv = unitMesh.Vertices[srcVert];
            const float dx = sv.Position[0] - center.x;
            const float dy = sv.Position[1] - center.y;
            const float dz = sv.Position[2] - center.z;
            radiusSq = std::max(radiusSq, dx * dx + dy * dy + dz * dz);
        }

        for (uint32 idx : localTriIndices)
            out.Indices.push_back(idx);

        ClusterLODClusterGPU cg{};
        cg.boundSphere[0] = center.x;
        cg.boundSphere[1] = center.y;
        cg.boundSphere[2] = center.z;
        cg.boundSphere[3] = std::max(std::sqrt(radiusSq), 1.0e-4f);
        cg.geomRange[0] = vBase;
        cg.geomRange[1] = static_cast<uint32>(localVertIndices.size());
        cg.geomRange[2] = iBase;
        cg.geomRange[3] = static_cast<uint32>(localTriIndices.size() / 3u);
        cg.lodErrorAndFlags[0] = selfError;
        cg.lodErrorAndFlags[1] = parentError;
        std::memcpy(&cg.lodErrorAndFlags[2], &pageIndex, sizeof(uint32));
        const uint32 flags = childrenMissing ? kClusterLODFlagChildrenMissing : 0u;
        std::memcpy(&cg.lodErrorAndFlags[3], &flags, sizeof(uint32));
        static_assert(sizeof(Vertex) % sizeof(float) == 0u);
        static_assert(offsetof(Vertex, Position) == 0u);
        const size_t strideFloats = sizeof(Vertex) / sizeof(float);
        cg.coneAndReserved[0] = ComputeMeshletNormalCone(
            std::span<const float>(&unitMesh.Vertices.front().Position[0], unitMesh.Vertices.size() * strideFloats),
            strideFloats,
            std::span<const uint32>(localVertIndices),
            std::span<const uint32>(localTriIndices));
        out.Clusters.push_back(cg);

        localRemap.Clear();
        localVertIndices.clear();
        localTriIndices.clear();
    };

    const size_t triCount = unitMesh.Indices.size() / 3;
    for (size_t t = 0; t < triCount; ++t)
    {
        const uint32 i0 = unitMesh.Indices[t * 3 + 0];
        const uint32 i1 = unitMesh.Indices[t * 3 + 1];
        const uint32 i2 = unitMesh.Indices[t * 3 + 2];
        if (i0 >= unitMesh.Vertices.size() || i1 >= unitMesh.Vertices.size() ||
            i2 >= unitMesh.Vertices.size())
            continue;

        uint32 needed = 0u;
        if (!localRemap.Contains(i0))
            ++needed;
        if (i1 != i0 && !localRemap.Contains(i1))
            ++needed;
        if (i2 != i0 && i2 != i1 && !localRemap.Contains(i2))
            ++needed;

        if ((localTriIndices.size() / 3u) + 1u > kClusterLODMaxTriangles ||
            localVertIndices.size() + needed > kClusterLODMaxVertices)
        {
            flushCluster();
        }

        auto pushVert = [&](uint32 v) -> uint32
        {
            if (const uint32* existing = localRemap.Find(v))
                return *existing;
            const uint32 localIdx = static_cast<uint32>(localVertIndices.size());
            localRemap.InsertOrAssign(v, localIdx);
            localVertIndices.push_back(v);
            return localIdx;
        };

        localTriIndices.push_back(pushVert(i0));
        localTriIndices.push_back(pushVert(i1));
        localTriIndices.push_back(pushVert(i2));
    }
    flushCluster();
}

const Mesh* ResolveUnitMesh(const Mesh& coarseMesh, const MeshClusterLODManifest::Unit& unit,
                            uint32 localUnit, std::span<const Mesh* const> residentFineUnitMeshes,
                            Mesh& scratchResident)
{
    if (!unit.IsStreamed())
    {
        scratchResident = ExtractMeshClusterLODResidentUnit(coarseMesh, unit);
        return scratchResident.Indices.empty() ? nullptr : &scratchResident;
    }
    if (localUnit < residentFineUnitMeshes.size() && residentFineUnitMeshes[localUnit] != nullptr)
    {
        const Mesh* fine = residentFineUnitMeshes[localUnit];
        return fine->Indices.empty() ? nullptr : fine;
    }
    return nullptr;
}

bool AreGroupUnitsResident(const MeshClusterLODManifest& manifest, uint32 absGroup, uint32 firstUnit,
                           std::span<const Mesh* const> residentFineUnitMeshes, uint32 basePageOffset,
                           uint32& outFirstMissingPage)
{
    const auto& g = manifest.Groups[absGroup];
    for (uint32 u = g.FirstUnit; u < g.FirstUnit + g.UnitCount; ++u)
    {
        const auto& unit = manifest.Units[u];
        if (!unit.IsStreamed())
            continue;
        const uint32 localU = u - firstUnit;
        if (localU >= residentFineUnitMeshes.size() || residentFineUnitMeshes[localU] == nullptr)
        {
            outFirstMissingPage = basePageOffset + localU;
            return false;
        }
    }
    return true;
}

} // namespace

void BuildClusterLODUnitPayload(const Mesh& unitMesh, float selfError, float parentError, uint32 pageIndex,
                                bool childrenMissing, ClusterLODGpuUnitPayload& outPayload)
{
    outPayload = {};
    AppendBoundedClusters(unitMesh, selfError, parentError, pageIndex, childrenMissing, outPayload);
}

bool BuildClusterLODGpuHierarchy(const MeshClusterLODManifest& manifest, uint32 meshIndex,
                                 const Mesh& coarseMesh,
                                 std::span<const Mesh* const> residentFineUnitMeshes,
                                 ClusterLODGpuHierarchy& outHierarchy, uint32 basePageOffset,
                                 std::span<const ClusterLODGpuUnitPayload* const> prebuiltFineUnits)
{
    outHierarchy = {};
    outHierarchy.BasePageOffset = basePageOffset;
    if (meshIndex >= manifest.Meshes.size() || coarseMesh.Vertices.empty() || coarseMesh.Indices.empty())
        return false;

    const auto& range = manifest.Meshes[meshIndex];
    if (range.GroupCount == 0u || range.UnitCount == 0u ||
        range.FirstGroup + range.GroupCount > manifest.Groups.size() ||
        range.FirstUnit + range.UnitCount > manifest.Units.size())
        return false;

    outHierarchy.PageCount = range.UnitCount;

    // 1. Discover DAG group parent/child topology (top groups have in-degree 0 inside `range`).
    std::vector<uint32> inDegree(range.GroupCount, 0u);
    std::vector<std::vector<uint32>> childProducers(range.GroupCount);
    uint32 maxGroupDepth = 0u;
    for (uint32 lg = 0u; lg < range.GroupCount; ++lg)
    {
        const auto& g = manifest.Groups[range.FirstGroup + lg];
        maxGroupDepth = std::max(maxGroupDepth, g.Depth);
        for (uint32 u = g.FirstUnit; u < g.FirstUnit + g.UnitCount; ++u)
        {
            const uint32 prod = manifest.Units[u].Producer;
            if (prod == kMeshClusterLODSourceGroup)
                continue;
            if (prod < range.FirstGroup || prod >= range.FirstGroup + range.GroupCount)
                continue;
            const uint32 localProd = prod - range.FirstGroup;
            if (localProd == lg)
                continue;
            if (std::find(childProducers[lg].begin(), childProducers[lg].end(), localProd) ==
                childProducers[lg].end())
            {
                childProducers[lg].push_back(localProd);
                ++inDegree[localProd];
            }
        }
    }

    std::vector<uint32> topGroups;
    for (uint32 lg = 0u; lg < range.GroupCount; ++lg)
    {
        if (inDegree[lg] == 0u)
            topGroups.push_back(lg);
    }
    if (topGroups.empty())
    {
        for (uint32 lg = 0u; lg < range.GroupCount; ++lg)
        {
            if (manifest.Groups[range.FirstGroup + lg].Depth == maxGroupDepth)
                topGroups.push_back(lg);
        }
    }
    if (topGroups.empty())
        topGroups.push_back(0u);

    // 2. Materialize GPU clusters once per group (`Source`-produced permanent units first).
    std::vector<ClusterRange> groupClusters(range.GroupCount);
    Mesh scratchResident;
    for (uint32 lg = 0u; lg < range.GroupCount; ++lg)
    {
        const auto& g = manifest.Groups[range.FirstGroup + lg];
        ClusterRange cr{};
        cr.Start = static_cast<uint32>(outHierarchy.Clusters.size());

        const float parentErr = g.Terminal ? 1.0e30f : std::max(g.Error, 1.0e-5f);

        // Emit permanent units (Producer == Source) first so DAG descent can retain them.
        for (uint32 u = g.FirstUnit; u < g.FirstUnit + g.UnitCount; ++u)
        {
            const auto& unit = manifest.Units[u];
            if (unit.Producer != kMeshClusterLODSourceGroup)
                continue;
            const uint32 localU = u - range.FirstUnit;
            if (unit.IsStreamed() && localU < prebuiltFineUnits.size() && prebuiltFineUnits[localU] != nullptr)
            {
                AppendUnitPayload(*prebuiltFineUnits[localU], 0.0f, parentErr, basePageOffset + localU, false,
                                  outHierarchy);
                continue;
            }
            const Mesh* src =
                ResolveUnitMesh(coarseMesh, unit, localU, residentFineUnitMeshes, scratchResident);
            if (!src)
                continue;
            ClusterLODGpuUnitPayload payload;
            BuildClusterLODUnitPayload(*src, 0.0f, parentErr, basePageOffset + localU, false, payload);
            AppendUnitPayload(payload, 0.0f, parentErr, basePageOffset + localU, false, outHierarchy);
        }
        cr.PermanentCount = static_cast<uint32>(outHierarchy.Clusters.size()) - cr.Start;

        // Emit replaceable units (Producer != Source).
        for (uint32 u = g.FirstUnit; u < g.FirstUnit + g.UnitCount; ++u)
        {
            const auto& unit = manifest.Units[u];
            if (unit.Producer == kMeshClusterLODSourceGroup)
                continue;
            const uint32 localU = u - range.FirstUnit;
            uint32 missingPage = 0u;
            const bool prodResident = AreGroupUnitsResident(manifest, unit.Producer, range.FirstUnit,
                                                            residentFineUnitMeshes, basePageOffset, missingPage);
            if (!prodResident && !cr.HasMissingChildPage)
            {
                cr.HasMissingChildPage = true;
                cr.FirstMissingPage = missingPage;
            }
            const float selfErr = prodResident ? manifest.Groups[unit.Producer].Error : 0.0f;
            if (unit.IsStreamed() && localU < prebuiltFineUnits.size() && prebuiltFineUnits[localU] != nullptr)
            {
                AppendUnitPayload(*prebuiltFineUnits[localU], selfErr, parentErr,
                                  prodResident ? (basePageOffset + localU) : missingPage,
                                  !prodResident, outHierarchy);
                continue;
            }
            const Mesh* src =
                ResolveUnitMesh(coarseMesh, unit, localU, residentFineUnitMeshes, scratchResident);
            if (!src)
                continue;
            ClusterLODGpuUnitPayload payload;
            BuildClusterLODUnitPayload(*src, selfErr, parentErr,
                                       prodResident ? (basePageOffset + localU) : missingPage,
                                       !prodResident, payload);
            AppendUnitPayload(payload, selfErr, parentErr,
                              prodResident ? (basePageOffset + localU) : missingPage,
                              !prodResident, outHierarchy);
        }
        cr.Count = static_cast<uint32>(outHierarchy.Clusters.size()) - cr.Start;
        groupClusters[lg] = cr;
    }

    if (outHierarchy.Clusters.empty())
        return false;

    // Encode each cluster into a contiguous CompressedMeshletStream matching outHierarchy.Clusters 1:1.
    {
        MeshletGeometry geom{};
        std::vector<Vertex> flatVerts;
        flatVerts.reserve(outHierarchy.Vertices.size());
        geom.Vertices.reserve(outHierarchy.Vertices.size());
        geom.Triangles.reserve(outHierarchy.Indices.size() / 3u);
        geom.Ranges.reserve(outHierarchy.Clusters.size());

        for (const ClusterLODClusterGPU& cg : outHierarchy.Clusters)
        {
            MeshletGeometry::Range r{};
            r.FirstVertex = static_cast<uint32>(geom.Vertices.size());
            r.VertexCount = cg.geomRange[1];
            r.FirstTriangle = static_cast<uint32>(geom.Triangles.size());
            r.TriangleCount = cg.geomRange[3];

            for (uint32 v = 0u; v < r.VertexCount; ++v)
            {
                const ClusterLODVertexGPU& gv = outHierarchy.Vertices[cg.geomRange[0] + v];
                Vertex sv{};
                sv.Position[0] = gv.posU[0];
                sv.Position[1] = gv.posU[1];
                sv.Position[2] = gv.posU[2];
                sv.Normal[0] = gv.normalV[0];
                sv.Normal[1] = gv.normalV[1];
                sv.Normal[2] = gv.normalV[2];
                sv.TexCoords[0] = gv.posU[3];
                sv.TexCoords[1] = gv.normalV[3];
                const uint32 idx = static_cast<uint32>(flatVerts.size());
                flatVerts.push_back(sv);
                geom.Vertices.push_back(idx);
            }
            for (uint32 t = 0u; t < r.TriangleCount; ++t)
            {
                const uint32 base = cg.geomRange[2] + t * 3u;
                const uint32 i0 = outHierarchy.Indices[base + 0u] & 0xFFu;
                const uint32 i1 = outHierarchy.Indices[base + 1u] & 0xFFu;
                const uint32 i2 = outHierarchy.Indices[base + 2u] & 0xFFu;
                geom.Triangles.push_back(i0 | (i1 << 8u) | (i2 << 16u));
            }
            geom.Ranges.push_back(r);
        }

        String encodeErr;
        if (!EncodeMeshletStream(geom, flatVerts, MeshletCompressionConfig{}, outHierarchy.Compressed, encodeErr))
            outHierarchy.Compressed = {};
    }

    // 3. Lay out nodes breadth-first with contiguous child slices under a synthetic root node 0.
    // Shared DAG children use `localGroup` indices (`pageInfo.w`), deduplicated on GPU by `visitedNodes`.
    struct PendingNode
    {
        uint32 OutNodeIndex = 0u;
        uint32 LocalGroup = 0u;
        uint32 Level = 0u;
    };

    outHierarchy.Nodes.push_back(ClusterLODNodeGPU{});
    ClusterLODNodeGPU& root = outHierarchy.Nodes[0];

    constexpr float kFMax = std::numeric_limits<float>::max();
    constexpr float kFLow = std::numeric_limits<float>::lowest();
    Mathematics::Vector3 rMin(kFMax, kFMax, kFMax);
    Mathematics::Vector3 rMax(kFLow, kFLow, kFLow);
    for (uint32 lg : topGroups)
    {
        const auto& g = manifest.Groups[range.FirstGroup + lg];
        rMin.x = std::min(rMin.x, g.Center.x - g.Radius);
        rMin.y = std::min(rMin.y, g.Center.y - g.Radius);
        rMin.z = std::min(rMin.z, g.Center.z - g.Radius);
        rMax.x = std::max(rMax.x, g.Center.x + g.Radius);
        rMax.y = std::max(rMax.y, g.Center.y + g.Radius);
        rMax.z = std::max(rMax.z, g.Center.z + g.Radius);
    }
    const Mathematics::Vector3 rCenter = (rMin + rMax) * 0.5f;
    const float rRadius = std::max((rMax - rCenter).Length(), 1.0e-3f);

    root.boundSphere[0] = rCenter.x;
    root.boundSphere[1] = rCenter.y;
    root.boundSphere[2] = rCenter.z;
    root.boundSphere[3] = rRadius;
    root.lodSphere[0] = rCenter.x;
    root.lodSphere[1] = rCenter.y;
    root.lodSphere[2] = rCenter.z;
    root.lodSphere[3] = 1.0e30f; // Always expand root at level 0
    root.childAndPage[0] = 1u;
    root.childAndPage[1] = static_cast<uint32>(topGroups.size());
    root.childAndPage[2] = 0u;
    root.childAndPage[3] = kClusterLODNodeFlagInstalled;

    std::vector<PendingNode> work;
    work.reserve(range.GroupCount * 2u);
    for (uint32 lg : topGroups)
    {
        const uint32 nodeIdx = static_cast<uint32>(outHierarchy.Nodes.size());
        outHierarchy.Nodes.push_back(ClusterLODNodeGPU{});
        work.push_back({nodeIdx, lg, 1u});
    }

    size_t cursor = 0u;
    constexpr size_t kMaxExpandedNodes = 65536u;
    while (cursor < work.size())
    {
        const PendingNode cur = work[cursor++];
        outHierarchy.MaxDepth = std::max(outHierarchy.MaxDepth, cur.Level);

        const auto& g = manifest.Groups[range.FirstGroup + cur.LocalGroup];
        const ClusterRange& cr = groupClusters[cur.LocalGroup];
        const auto& children = childProducers[cur.LocalGroup];

        bool allChildrenInstalled = !children.empty();
        uint32 firstMissingPage = cr.FirstMissingPage;
        bool hasMissing = cr.HasMissingChildPage;
        float maxChildError = 0.0f;
        for (uint32 childLg : children)
        {
            const auto& cg = manifest.Groups[range.FirstGroup + childLg];
            maxChildError = std::max(maxChildError, cg.Error);
            uint32 mp = 0u;
            if (!AreGroupUnitsResident(manifest, range.FirstGroup + childLg, range.FirstUnit,
                                       residentFineUnitMeshes, basePageOffset, mp))
            {
                allChildrenInstalled = false;
                if (!hasMissing)
                {
                    hasMissing = true;
                    firstMissingPage = mp;
                }
            }
        }
        if (maxChildError <= 0.0f)
            maxChildError = g.Error;

        const bool isLeaf = children.empty();
        uint32 firstChildNode = 0u;
        uint32 emittedChildCount = 0u;
        if (!isLeaf && allChildrenInstalled &&
            outHierarchy.Nodes.size() + children.size() <= kMaxExpandedNodes)
        {
            firstChildNode = static_cast<uint32>(outHierarchy.Nodes.size());
            emittedChildCount = static_cast<uint32>(children.size());
            for (uint32 childLg : children)
            {
                const uint32 childNodeIdx = static_cast<uint32>(outHierarchy.Nodes.size());
                outHierarchy.Nodes.push_back(ClusterLODNodeGPU{});
                work.push_back({childNodeIdx, childLg, cur.Level + 1u});
            }
        }
        else if (!isLeaf)
        {
            // Keep childCount populated even when uninstalled so GPU knows refinement was wanted
            // (and emits missing page requests while rendering coarse fallback clusters).
            emittedChildCount = static_cast<uint32>(children.size());
        }

        uint32 flags = (cr.Count & kClusterLODNodeClusterCountMask);
        if (isLeaf)
            flags |= kClusterLODNodeFlagLeaf | kClusterLODNodeFlagInstalled;
        else if (allChildrenInstalled && firstChildNode != 0u)
            flags |= kClusterLODNodeFlagInstalled;

        ClusterLODNodeGPU& dst = outHierarchy.Nodes[cur.OutNodeIndex];
        dst.boundSphere[0] = g.Center.x;
        dst.boundSphere[1] = g.Center.y;
        dst.boundSphere[2] = g.Center.z;
        dst.boundSphere[3] = std::max(g.Radius, 1.0e-4f);
        dst.lodSphere[0] = g.Center.x;
        dst.lodSphere[1] = g.Center.y;
        dst.lodSphere[2] = g.Center.z;
        dst.lodSphere[3] = isLeaf ? 0.0f : maxChildError;
        dst.childAndPage[0] = firstChildNode;
        dst.childAndPage[1] = emittedChildCount;
        dst.childAndPage[2] = cr.Start;
        dst.childAndPage[3] = flags;
        dst.pageInfo[0] = hasMissing ? firstMissingPage : 0xFFFFFFFFu;
        const float selfErr = isLeaf ? 0.0f : maxChildError;
        std::memcpy(&dst.pageInfo[1], &selfErr, sizeof(uint32));
        dst.pageInfo[2] = cr.PermanentCount;
        dst.pageInfo[3] = cur.LocalGroup;
    }
    return true;
}

} // namespace GameEngine::Engine::Renderer
