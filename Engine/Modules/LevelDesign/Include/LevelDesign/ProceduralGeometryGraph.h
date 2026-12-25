#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::LevelDesign
{

/// Terrain surface properties sampled by PCG placement, filtering, and alignment nodes.
struct ProceduralSurfaceSample
{
    float32 Height = 0.0f;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float32 SlopeDegrees = 0.0f;
    float32 Curvature = 0.0f;
    std::array<float32, 4> SplatWeights{1.0f, 0.0f, 0.0f, 0.0f};
    uint32 DominantMaterialSlot = 0u;
    bool Valid = true;
};

/// World-space entity footprint passed into CanopySampler and SpatialExclusionFilter nodes.
struct ProceduralSceneFootprint
{
    std::string Name;
    std::string Tag;
    std::string Category;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    float32 Radius = 0.5f;
    float32 CanopyRadius = 2.0f;
    float32 Height = 2.0f;
};

/// One point carried through PCG-style point sampling, filtering, clustering, and transform nodes.
struct ProceduralPoint
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    Mathematics::Vector3 HalfExtents{0.5f, 0.5f, 0.5f};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float32 Density = 1.0f;
    float32 SlopeDegrees = 0.0f;
    float32 Curvature = 0.0f;
    std::array<float32, 4> TerrainLayerWeights{1.0f, 0.0f, 0.0f, 0.0f};
    uint32 DominantTerrainLayer = 0u;
    uint32 ClusterId = 0u;
    int32 SpeciesIndex = -1;
    std::string MeshPath;
    std::string MaterialPath;
    std::string Tag;
    uint32 Seed = 0u;
};

/// One unbaked mesh instance emitted by a spawner or parametric array node.
struct ProceduralInstance
{
    std::string MeshPath;
    std::string MaterialPath;
    std::string SourceNodeId;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    uint32 Seed = 0u;
};

/// One live procedural mesh output (evaluated on demand, never baked on disk).
struct ProceduralMeshPart
{
    std::string Name;
    std::string MaterialPath;
    std::string SourceNodeId;
    PolyMesh Mesh;
};

/// Polyline input passed to SplineSampler nodes from an owning entity's SplineComponent.
struct ProceduralSplineInput
{
    std::vector<Mathematics::Vector3> Points;
    bool Closed = false;
};

/// Runtime inputs supplied when evaluating a `procedural_geometry` `.graph` asset.
struct ProceduralEvalContext
{
    uint32 Seed = 1337u;
    Mathematics::Vector3 BoundsOrigin{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 BoundsExtent{10.0f, 10.0f, 10.0f};
    /// Optional ground height sampler (e.g. Terrain height query). Defaults to y = BoundsOrigin.y.
    std::function<float32(float32 x, float32 z)> SampleSurfaceHeight;
    /// Optional full surface sampler (height, normal, slope, curvature, splat weights).
    /// When empty, falls back to SampleSurfaceHeight with finite-difference normal/slope.
    std::function<ProceduralSurfaceSample(float32 x, float32 z)> SampleSurface;
    /// Optional scene entity footprints for CanopySampler and SpatialExclusionFilter nodes.
    std::vector<ProceduralSceneFootprint> SceneFootprints;
    /// Optional spline input for SplineSampler nodes.
    ProceduralSplineInput Spline;
    /// Hard cap on generated points per node so malformed parameters stay bounded.
    uint32 MaxPointsPerNode = 100'000u;
};

struct ProceduralEvalResult
{
    bool Success = false;
    std::vector<ProceduralMeshPart> Meshes;
    std::vector<ProceduralInstance> Instances;
    std::vector<std::string> Diagnostics;
};

/// Evaluates a Lucia `.graph` JSON document (`kind == "procedural_geometry"`) into
/// live unbaked PolyMesh parts and deterministic ProceduralInstance placements.
ProceduralEvalResult EvaluateProceduralGeometryGraphJson(std::string_view graphJson,
                                                         const ProceduralEvalContext& context = {});

} // namespace GameEngine::LevelDesign
