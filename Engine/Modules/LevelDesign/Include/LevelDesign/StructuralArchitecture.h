#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <vector>

namespace GameEngine::LevelDesign
{

enum class OpeningShape : uint8
{
    Rectangular = 0,
    Arch,
};

struct WallOpeningSpec
{
    OpeningShape Shape = OpeningShape::Rectangular;
    float32 CenterDistanceAlongWall = 0.0f;
    float32 SillHeight = 0.0f;
    float32 Width = 1.2f;
    float32 Height = 2.2f;
    uint32 ArchSegments = 8u;
};

struct StructuralWallSpec
{
    Mathematics::Vector3 Start{};
    Mathematics::Vector3 End{4.0f, 0.0f, 0.0f};
    float32 BaseY = 0.0f;
    float32 Height = 3.5f;
    float32 Thickness = 0.4f;
    uint32 MaterialSlot = 0u;
    std::vector<WallOpeningSpec> Openings;
};

struct ArchitectureOpeningQuad
{
    std::array<Mathematics::Vector3, 4> Corners{};
    Mathematics::Vector3 Center{};
    Mathematics::Vector3 Normal{};
    float32 Width = 0.0f;
    float32 Height = 0.0f;
};

/// Single-source wall assembly producing watertight visuals, exact solid colliders,
/// doorway/window opening portals, and conservative occlusion quads together.
struct CoupledArchitectureAssembly
{
    PolyMesh VisualMesh;
    std::vector<Mathematics::AABB> Colliders;
    std::vector<ArchitectureOpeningQuad> OpeningPortals;
    std::vector<ArchitectureOpeningQuad> OcclusionQuads;
};

CoupledArchitectureAssembly BuildCoupledWallAssembly(const StructuralWallSpec& spec);

/// Verify that every collider is finite and non-degenerate and no collider blocks
/// the interior center of any emitted opening portal.
bool VerifyCoupledAssemblyCoherence(const CoupledArchitectureAssembly& assembly);

} // namespace GameEngine::LevelDesign
