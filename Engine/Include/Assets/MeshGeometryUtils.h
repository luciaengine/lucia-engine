#pragma once

#include "Assets/ModelAsset.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine
{

struct MeshDistanceFieldGrid
{
    Mathematics::Vector3 MinBounds{};
    Mathematics::Vector3 MaxBounds{};
    uint32 DimX = 0;
    uint32 DimY = 0;
    uint32 DimZ = 0;
    std::vector<float32> Distances;

    float32 Sample(const Mathematics::Vector3& position) const;
};

struct VoxelGrid
{
    Mathematics::Vector3 Origin{};
    float32 VoxelSize = 0.1f;
    uint32 DimX = 0;
    uint32 DimY = 0;
    uint32 DimZ = 0;
    std::vector<float32> Values;

    float32 At(uint32 x, uint32 y, uint32 z) const
    {
        if (x >= DimX || y >= DimY || z >= DimZ)
            return 0.0f;
        return Values[(static_cast<size_t>(z) * DimY + y) * DimX + x];
    }

    void Set(uint32 x, uint32 y, uint32 z, float32 value)
    {
        if (x >= DimX || y >= DimY || z >= DimZ)
            return;
        Values[(static_cast<size_t>(z) * DimY + y) * DimX + x] = value;
    }
};

namespace MeshGeometryUtils
{

/// Concatenates submeshes into a single Mesh and recomputes bounds.
Mesh MergeMeshes(std::span<const Mesh> meshes);

/// Welds vertices whose position (and optionally normal/UV) match within epsilon, dropping degenerate triangles.
Mesh WeldVertices(const Mesh& mesh, float32 positionEpsilon = 1.0e-5f, bool ignoreAttributes = false);

/// Recomputes area-weighted smooth vertex normals and updates bounds.
void RecomputeNormals(Mesh& mesh);

/// Computes vertex tangents using the engine's tangent generator.
void ComputeTangents(Mesh& mesh);

/// Triangulates a 2D outer polygon ring with optional interior holes into triangle indices into flattened rings.
std::vector<uint32> TriangulatePolygon2D(std::span<const Mathematics::Vector2> outerRing,
                                         std::span<const std::vector<Mathematics::Vector2>> holes = {});

/// Builds a closed outward-facing 3D convex hull mesh from a point cloud.
Mesh BuildConvexHull3D(std::span<const Mathematics::Vector3> points);

/// Clips `target` triangles against the projector OBB [-halfExtents, +halfExtents] in projector local space.
/// Interpolates normals, tangents and skin influences; TexCoords[0] receives projector decal UVs on the local XZ plane.
Mesh ClipMeshDecal(const Mesh& target,
                   const Mathematics::Matrix4x4& projectorWorldToLocal,
                   const Mathematics::Vector3& halfExtents);

/// Extracts pairs of endpoints [a0, b0, ...] for crease edges whose adjacent face normals differ by > thresholdDegrees.
std::vector<Mathematics::Vector3> ExtractCreaseEdges(const Mesh& mesh, float32 thresholdDegrees = 15.0f);

/// Extracts unique edge endpoint pairs [a0, b0, ...] for wireframe visualization.
std::vector<Mathematics::Vector3> ExtractWireframeEdges(const Mesh& mesh);

/// Bakes a signed distance field around `mesh` at the requested cubic grid resolution.
MeshDistanceFieldGrid BakeMeshDistanceField(const Mesh& mesh, uint32 resolution = 24, float32 padding = 0.1f);

/// Extracts an outward-facing triangle mesh from a scalar VoxelGrid at `isoLevel` via Marching Cubes.
Mesh ExtractMarchingCubesMesh(const VoxelGrid& grid, float32 isoLevel = 0.0f);

} // namespace MeshGeometryUtils
} // namespace GameEngine
