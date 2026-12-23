#pragma once

#include "Assets/ModelAsset.h"
#include "Components/Rendering/SurfaceAging.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SurfaceAging/GeometryAnalysis.h"
#include "Terrain/Heightfield.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::SurfaceAging
{

struct MossTuftInstance
{
    Components::SurfaceMossSpecies Species = Components::SurfaceMossSpecies::Cushion;
    uint32 VariantIndex = 0u;
    Mathematics::Vector3 LocalPosition{};
    Mathematics::Quaternion LocalRotation{};
    Mathematics::Vector3 Scale{0.12f, 0.12f, 0.12f};
    ColorLinear Tint{0.22f, 0.34f, 0.13f, 1.0f};
    float32 FadeDistanceMeters = 40.0f;
};

/// Generates 3D moss tuft/cushion placements on a mesh driven by the unified moss mask
/// (upward orientation, crevices, curvature, shade/north bias, moisture/height, local brush).
std::vector<MossTuftInstance> GenerateMeshMossTufts(
    const Mesh& sourceMesh,
    const AnalyzedMeshAttributes& attributes,
    const Components::SurfaceAging& config,
    const Mathematics::Matrix4x4& localToWorld,
    float32 groundHeight = 0.0f,
    const Components::SurfaceAgingBrushMask* brushMask = nullptr);

/// Generates 3D moss tuft/cushion placements on a Terrain heightfield driven by curvature,
/// orientation, shade bias, and height/moisture masks.
std::vector<MossTuftInstance> GenerateTerrainMossTufts(
    const Terrain::HeightfieldData& heightfield,
    const TerrainHeightfieldFrame& frame,
    const Components::SurfaceAging& config,
    const Mathematics::Vector3& focusCenterWorld,
    float32 scatterRadiusMeters,
    const Components::SurfaceAgingBrushMask* brushMask = nullptr);

} // namespace GameEngine::SurfaceAging
