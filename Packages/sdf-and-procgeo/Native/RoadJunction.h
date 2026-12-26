#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "SdfAndProcgeoTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{

struct RoadArmInput
{
    Mathematics::Vector2 DirectionXZ = Mathematics::Vector2(1.0f, 0.0f);
    float HalfWidth = 2.0f;
    float SidewalkWidth = 1.25f;
    // Set > 0 to enforce a minimum setback along this arm; <= 0 computes automatically.
    float SetbackOverride = 0.0f;
};

struct RoadJunctionSettings
{
    std::uint32_t ArmCount = 4;
    float RoadHalfWidth = 2.0f;
    float SidewalkWidth = 1.25f;
    float SidewalkHeight = 0.14f;
    float KerbRadius = 1.6f;
    std::uint32_t KerbSegments = 8;
    float StubLength = 4.0f;
    float ElevationY = 0.0f;
    float BaseAngleDeg = 0.0f;
    bool Asymmetric = false;

    void Sanitize();
    bool operator==(const RoadJunctionSettings& other) const = default;
};

struct RoadJunctionResult
{
    TriangleMeshData RoadMesh;
    TriangleMeshData SidewalkMesh;
    std::vector<Mathematics::Vector2> JunctionPolygon;
    std::vector<std::vector<Mathematics::Vector2>> KerbCurves;
    std::vector<float> ArmSetbacks;
    float PolygonArea = 0.0f;
};

// Constructs incident road arm descriptors from high-level settings.
std::vector<RoadArmInput> BuildRoadArms(const RoadJunctionSettings& settings);

// Cuts back incident road ribbons, connects adjacent edges with quadratic Bezier kerb corners,
// triangulates the flat junction polygon with Mathematics::EarClip, and sweeps sidewalks.
RoadJunctionResult BuildRoadJunction(const std::vector<RoadArmInput>& arms,
                                     const RoadJunctionSettings& settings = {});

// Convenience wrapper generating arms from settings and building the junction.
RoadJunctionResult GenerateRoadJunction(const RoadJunctionSettings& settings);

} // namespace GameEngine::SdfAndProcgeo
