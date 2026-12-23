#pragma once

#include "Assets/ModelAsset.h"
#include "Components/Rendering/SurfaceAging.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SurfaceAging/GeometryAnalysis.h"
#include "SurfaceAging/PaintPeelGenerator.h"
#include "Terrain/Heightfield.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::SurfaceAging
{

enum class MicroScatterKind : uint8
{
    DirtClump = 0,
    DebrisChip = 1,
    FallenPaintFlake = 2,
    Pebble = 3,
    SurfaceSpeck = 4,
};

inline constexpr uint32 kMicroScatterKindCount = 5u;

struct MicroScatterInstance
{
    MicroScatterKind Kind = MicroScatterKind::DirtClump;
    Mathematics::Vector3 LocalPosition{};
    Mathematics::Quaternion LocalRotation{};
    Mathematics::Vector3 Scale{0.015f, 0.015f, 0.015f};
    ColorLinear Tint{0.4f, 0.36f, 0.31f, 1.0f};
    float32 LodFadeStartMeters = 14.0f;
    float32 CullDistanceMeters = 30.0f;
};

/// Generates a lightweight procedural 3D mesh archetype for a micro-scatter detail kind
/// (reuses LevelDesign::GenerateRubblePieces for fractured debris chips).
Mesh BuildMicroScatterArchetypeMesh(MicroScatterKind kind, uint32 seed = 1u);

/// Procedurally places tiny 3D surface details (dirt clumps, debris chips, fallen paint flakes,
/// pebbles, and surface specks) on an existing mesh driven by the unified aging masks.
std::vector<MicroScatterInstance> GenerateMeshMicroScatter(
    const Mesh& sourceMesh,
    const AnalyzedMeshAttributes& attributes,
    const Components::SurfaceAging& config,
    const Mathematics::Matrix4x4& localToWorld,
    float32 groundHeight = 0.0f,
    std::span<const PaintPeelAnchor> peelAnchors = {},
    const Components::SurfaceAgingBrushMask* brushMask = nullptr);

/// Procedurally places curvature/orientation/height-driven 3D micro-scatter details directly on a Terrain heightfield.
std::vector<MicroScatterInstance> GenerateTerrainMicroScatter(
    const Terrain::HeightfieldData& heightfield,
    const TerrainHeightfieldFrame& frame,
    const Components::SurfaceAging& config,
    const Mathematics::Vector3& focusCenterWorld,
    float32 scatterRadiusMeters,
    const Components::SurfaceAgingBrushMask* brushMask = nullptr);

} // namespace GameEngine::SurfaceAging
