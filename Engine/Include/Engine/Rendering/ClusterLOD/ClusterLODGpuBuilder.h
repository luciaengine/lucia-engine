#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Converts a cooked MeshClusterLODManifest submesh + resident coarse/fine meshes into
// GPU-ready DAG nodes (ClusterLODNodeGPU) and bounded-cluster geometry chunks
// (ClusterLODClusterGPU / VertexGPU / Indices) for GPU DAG traversal & SW/HW culling.

#include "Assets/ClusterLOD/MeshClusterLODAsset.h"
#include "Assets/ClusterLOD/MeshletCompression.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

struct ClusterLODGpuUnitPayload
{
    std::vector<ClusterLODClusterGPU> Clusters;
    std::vector<ClusterLODVertexGPU> Vertices;
    std::vector<ClusterLODVertexSkinGPU> VertexSkins;
    std::vector<ClusterLODMorphHeaderGPU> MorphHeaders;
    std::vector<ClusterLODMorphDeltaGPU> MorphDeltas;
    std::vector<uint32> Indices;
};

struct ClusterLODGpuHierarchy
{
    std::vector<ClusterLODNodeGPU> Nodes;
    std::vector<ClusterLODClusterGPU> Clusters;
    std::vector<ClusterLODVertexGPU> Vertices;
    std::vector<ClusterLODVertexSkinGPU> VertexSkins;
    std::vector<ClusterLODMorphHeaderGPU> MorphHeaders;
    std::vector<ClusterLODMorphDeltaGPU> MorphDeltas;
    std::vector<uint32> Indices;
    CompressedMeshletStream Compressed;
    uint32 RootNodeIndex = 0u;
    uint32 MaxDepth = 0u;
    /// Total per-unit page request slots (local units [0 .. UnitCount) of the manifest submesh).
    uint32 PageCount = 0u;
    /// Page request slot base offset added to each unit's pageIndex during global batching.
    uint32 BasePageOffset = 0u;

    bool Valid() const { return !Nodes.empty() && !Clusters.empty() && !Vertices.empty() && !Indices.empty(); }
};

/// Pre-builds bounded GPU clusters, vertices, skinning, and sparse morph deltas for one decoded unit mesh
/// (safe to call off-thread inside AssetIOService::DecodePage).
void BuildClusterLODUnitPayload(const Mesh& unitMesh, float selfError, float parentError, uint32 pageIndex,
                                bool childrenMissing, ClusterLODGpuUnitPayload& outPayload);

/// Builds the GPU DAG hierarchy for submesh `meshIndex` of `manifest`.
/// `residentFineUnitMeshes` is indexed by local unit `[0 .. manifest.Meshes[meshIndex].UnitCount)`:
/// non-null entries supply decoded fine unit meshes; empty span or null entries fall back to the
/// enclosing resident coarse unit and mark missing children for GPU page requests.
/// Optional `prebuiltFineUnits` supplies worker-thread built GPU payloads matching `residentFineUnitMeshes`.
bool BuildClusterLODGpuHierarchy(const MeshClusterLODManifest& manifest, uint32 meshIndex,
                                 const Mesh& coarseMesh,
                                 std::span<const Mesh* const> residentFineUnitMeshes,
                                 ClusterLODGpuHierarchy& outHierarchy,
                                 uint32 basePageOffset = 0u,
                                 std::span<const ClusterLODGpuUnitPayload* const> prebuiltFineUnits = {});

} // namespace GameEngine::Engine::Renderer
