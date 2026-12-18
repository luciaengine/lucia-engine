#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::LevelDesign
{

struct RockDesc
{
    uint32 Seed = 1337u;
    float32 Radius = 1.0f;
    Mathematics::Vector3 Scale{1.2f, 0.85f, 1.0f};
    uint32 Subdivisions = 2u; // [1, 4] icosahedron subdivision levels
    float32 NoiseAmplitude = 0.28f;
    float32 NoiseFrequency = 1.8f;
    float32 StrataStrength = 0.14f;
    float32 BottomFlatten = 0.25f;
    uint32 MaterialSlot = 0u;
    uint32 SmoothingGroup = 1u;
    std::vector<GeometryAttributeChannel> VertexAttributes;
};

struct CliffDesc
{
    uint32 Seed = 42u;
    std::vector<Mathematics::Vector3> SpinePoints;
    float32 Width = 4.0f;
    float32 Height = 8.0f;
    uint32 WidthSegments = 10u;
    uint32 HeightSegments = 8u;
    float32 StrataDepth = 0.65f;
    float32 NoiseFrequency = 0.35f;
    uint32 MaterialSlot = 0u;
    uint32 SmoothingGroup = 1u;
};

/// Generates a deterministic procedural boulder/rock PolyMesh from a subdivided icosahedron + 3D fBm + strata.
PolyMesh BuildProceduralRock(const RockDesc& desc);

/// Generates a stratified rock cliff wall shell along SpinePoints.
PolyMesh BuildCliffShell(const CliffDesc& desc);

} // namespace GameEngine::LevelDesign
