#pragma once

#include "GeoloJsTypes.h"

#include <array>
#include <cstdint>
#include <vector>

namespace GameEngine::GeoloJs
{

// Bedding and sediment height functions matching upstream geology.js.
float BedHeight(float x, float y, float z) noexcept;
float SedimentHeight(float x, float y, float z) noexcept;
float ElbeBedHeight(float x, float y, float z) noexcept;
float GrainShade(Lithology rock, float x, float y, float z, float h) noexcept;
std::array<float, 3> SandstoneMineralTint(float x, float h, float z) noexcept;
std::array<float, 3> ElbeMineralTint(float x, float h, float z) noexcept;

// Computes vertex normals (angle-weighted for Elbe sandstone), linear RGB lithology
// colors with mineral bands, bounding box, and topology audit.
void FinishGeoloMesh(GeoloMeshData& mesh, Lithology rock, float tint = 1.0f, bool runAudit = true);

// Updates MinBounds and MaxBounds from Positions.
void ComputeMeshBounds(GeoloMeshData& mesh) noexcept;

// Computes edge-manifold, winding consistency, degenerate count, and signed volume.
TopologyAudit ComputeTopologyAudit(const std::vector<float>& positions,
                                   const std::vector<uint32_t>& indices);

// Volume-preserving Taubin smoothing over an indexed triangle mesh.
void TaubinSmooth(std::vector<float>& positions,
                  const std::vector<uint32_t>& indices,
                  int iterations = 1,
                  float lambda = 0.5f,
                  float mu = -0.53f);

// Filters disconnected small components, retaining only the largest connected bedrock body.
void RetainLargestComponent(std::vector<uint32_t>& indices, std::size_t vertexCount);

// Compacts vertices referenced by indices and updates optional pigment array.
void CompactMesh(GeoloMeshData& mesh);

// Kuhn 6-tetrahedron marching tetrahedra extraction over a uniform scalar grid.
// Produces a closed, consistently oriented 2-manifold (negative inside).
struct ScalarGrid3D
{
    int32_t Nx = 0;
    int32_t Ny = 0;
    int32_t Nz = 0;
    float OriginX = 0.0f;
    float OriginY = 0.0f;
    float OriginZ = 0.0f;
    float Cell = 0.1f;
    std::vector<float> Values;
};

GeoloMeshData ExtractMarchingTetrahedra(const ScalarGrid3D& grid, Lithology rock);

} // namespace GameEngine::GeoloJs
