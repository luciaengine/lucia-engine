#pragma once

#include "Assets/ModelAsset.h"
#include "Components/Rendering/SurfaceAging.h"
#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
#include "Terrain/Heightfield.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::SurfaceAging
{

struct SurfaceGeometryAnalysisOptions
{
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float32 CurvatureRadiusMeters = 0.25f;
    float32 GroundHeight = 0.0f;
    float32 GroundFadeDistance = 0.85f;
    float32 WeldEpsilon = 1.0e-4f;
};

struct AnalyzedMeshAttributes
{
    uint32 VertexCount = 0u;
    uint32 TriangleCount = 0u;
    Mathematics::AABB Bounds{};
    // Signed multi-scale curvature in [-1, 1] (positive = convex ridges/edges, negative = concave valleys/crevices).
    std::vector<float32> SignedCurvature;
    // Convex edge mask in [0, 1].
    std::vector<float32> Convexity;
    // Concave cavity/crevice mask in [0, 1].
    std::vector<float32> Cavity;
    // Distance from open mesh boundaries normalized to [0, 1].
    std::vector<float32> EdgeDistance;
    // Normalized height along Up in [0, 1] across the mesh bounds.
    std::vector<float32> LocalHeight;
    // Ground proximity mask in [0, 1] (1 at groundHeight, fading to 0 at groundHeight + fadeDistance).
    std::vector<float32> GroundProximity;
    // Smoothed geometric normals in mesh-local space.
    std::vector<Mathematics::Vector3> SmoothNormals;

    bool Empty() const { return VertexCount == 0u; }
};

/// Analyzes any GameEngine::Mesh (imported FBX/glTF/OBJ or primitive) by welding topological
/// positions into a LevelDesign::PolyMesh, reusing GeometryAttribute computation, and computing
/// multi-scale Laplacian/dihedral signed curvature over CurvatureRadiusMeters.
AnalyzedMeshAttributes AnalyzeMeshSurface(const Mesh& mesh,
                                          const SurfaceGeometryAnalysisOptions& options = {});

/// Analyzes a LevelDesign::PolyMesh directly and maps attributes to its triangulated BuildLevelMesh vertices.
AnalyzedMeshAttributes AnalyzePolyMeshSurface(const LevelDesign::PolyMesh& polyMesh,
                                              const SurfaceGeometryAnalysisOptions& options = {});

/// Creates a non-destructive copy of `sourceMesh` with analyzed geometry masks packed into Color0:
///   R = signedCurvature * 0.5 + 0.5, G = cavity, B = localHeight, A = localBrushMask (0.5 = neutral).
/// Source vertex positions, normals, tangents, UV0, UV1, and indices remain untouched.
Mesh BuildAnalyzedOverlayMesh(const Mesh& sourceMesh, const AnalyzedMeshAttributes& attributes,
                              const Components::SurfaceAgingBrushMask* brushMask = nullptr);

/// World-space mapping frame for analyzing a Terrain::HeightfieldData grid.
struct TerrainHeightfieldFrame
{
    Mathematics::Vector3 Origin{};
    float32 SizeX = 1024.0f;
    float32 SizeZ = 1024.0f;
    float32 HeightScale = 256.0f;
};

struct TerrainCurvatureSample
{
    float32 WorldHeight = 0.0f;
    float32 NormalizedHeight = 0.0f;
    Mathematics::Vector3 WorldNormal{0.0f, 1.0f, 0.0f};
    // Signed multi-scale mean (Laplacian) curvature normalized to [-1, 1] (convex ridge > 0, concave gully < 0).
    float32 SignedCurvature = 0.0f;
    // Signed Gaussian curvature normalized to [-1, 1] (peaks/bowls > 0, saddles < 0).
    float32 GaussianCurvature = 0.0f;
    float32 Convexity = 0.0f;
    float32 Cavity = 0.0f;
};

/// Evaluates multi-scale signed mean & Gaussian curvature, normal, and height on a Terrain heightfield
/// at (worldX, worldZ) over the requested sampling radius in meters.
TerrainCurvatureSample SampleHeightfieldCurvature(const Terrain::HeightfieldData& heightfield,
                                                  const TerrainHeightfieldFrame& frame,
                                                  float32 worldX, float32 worldZ,
                                                  float32 radiusMeters);

struct AnalyzedTerrainGrid
{
    uint32 Width = 0u;
    uint32 Height = 0u;
    TerrainHeightfieldFrame Frame{};
    std::vector<float32> SignedCurvature;
    std::vector<float32> GaussianCurvature;
    std::vector<float32> Cavity;
    std::vector<float32> NormalizedHeight;
    std::vector<Mathematics::Vector3> WorldNormals;

    bool Empty() const { return Width == 0u || Height == 0u || SignedCurvature.empty(); }
};

/// Computes a downsampled curvature/orientation/height analysis grid for a Terrain heightfield.
AnalyzedTerrainGrid AnalyzeHeightfieldSurface(const Terrain::HeightfieldData& heightfield,
                                              const TerrainHeightfieldFrame& frame,
                                              float32 radiusMeters = 2.0f,
                                              uint32 maxResolution = 128u);

} // namespace GameEngine::SurfaceAging
