#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SdfAndProcgeoTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{

enum class StoneType : std::uint8_t
{
    Granite = 0,
    Sandstone = 1,
    Limestone = 2
};

const char* StoneTypeLabel(StoneType type);

struct RockEllipsoid
{
    Mathematics::Vector3 Center = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Vector3 Radii = Mathematics::Vector3(1.0f, 1.0f, 1.0f);
    Mathematics::Quaternion InvRotation = Mathematics::Quaternion::Identity();
};

struct RockCutPlane
{
    Mathematics::Vector3 Normal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    float Distance = 1.0f;
};

struct RockFormationSettings
{
    std::uint32_t Seed = 42u;
    StoneType Stone = StoneType::Granite;
    std::uint32_t EllipsoidCount = 4;
    std::uint32_t CutPlaneCount = 6;
    float BaseRadius = 1.25f;
    float SmoothBlend = 0.28f;
    float PlaneBevel = 0.14f;
    float DisplacementScale = 0.14f;
    float StratificationFrequency = 6.5f;
    float TerrainY = 0.0f;
    std::uint32_t GridResolution = 28;

    void Sanitize();
    bool operator==(const RockFormationSettings& other) const = default;
};

struct RockField
{
    RockFormationSettings Settings;
    std::vector<RockEllipsoid> Ellipsoids;
    std::vector<RockCutPlane> CutPlanes;
    Bounds3D SamplingBounds;
};

struct RockFormationResult
{
    RockField Field;
    TriangleMeshData Mesh;
    EdgeTopologyStats Topology;
    float SignedVolume = 0.0f;
};

// Constructs the plane-cut smooth-unioned ellipsoid field for a rock formation.
RockField BuildRockField(const RockFormationSettings& settings);

// Evaluates the stratified, terrain-clipped rock SDF at a world-space point.
float EvaluateRockField(const RockField& field, const Mathematics::Vector3& worldPoint);

// Generates a watertight dual-grid surface-net rock mesh clipped flat to TerrainY.
RockFormationResult GenerateRockFormation(const RockFormationSettings& settings);

} // namespace GameEngine::SdfAndProcgeo
