#pragma once

#include "Assets/ModelAsset.h"
#include "Components/Rendering/SurfaceAging.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "SurfaceAging/GeometryAnalysis.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::SurfaceAging
{

struct PaintPeelAnchor
{
    Mathematics::Vector3 LocalPosition{};
    Mathematics::Vector3 WorldPosition{};
    Mathematics::Vector3 LocalNormal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 LocalPeelDir{1.0f, 0.0f, 0.0f};
    float32 WidthMeters = 0.04f;
    float32 LengthMeters = 0.05f;
    float32 CurlAngleRad = 1.1f;
    float32 LiftMeters = 0.012f;
};

struct GeneratedPaintPeels
{
    Mesh FlakeMesh;
    std::vector<PaintPeelAnchor> Anchors;
    uint32 FlakeCount = 0u;

    bool Empty() const { return FlakeCount == 0u || FlakeMesh.Indices.empty(); }
};

/// Procedurally generates thin double-sided curled 3D paint-peel flakes anchored along
/// decaying-paint peel boundaries of `sourceMesh`. Returned mesh is in the host mesh's local space
/// with full normals, tangents, UV0 (u = attach->tip curl progress, v = across width), and Color0.
GeneratedPaintPeels GeneratePaintPeelGeometry(
    const Mesh& sourceMesh,
    const AnalyzedMeshAttributes& attributes,
    const Components::SurfaceAging& config,
    const Mathematics::Matrix4x4& localToWorld,
    float32 groundHeight = 0.0f,
    const Components::SurfaceAgingBrushMask* brushMask = nullptr);

} // namespace GameEngine::SurfaceAging
