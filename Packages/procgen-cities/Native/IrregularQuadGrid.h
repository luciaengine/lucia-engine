#pragma once

#include "ProcgenCitiesTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenCities
{

struct QuadFace
{
    std::uint32_t Vertices[4] = {0, 0, 0, 0};
};

struct QuadGridQuality
{
    float MinAngleDegrees = 90.0f;
    float MaxAngleDegrees = 90.0f;
    float MeanAngleErrorDegrees = 0.0f; // Mean |angle - 90|
    float MinEdgeLength = 0.0f;
    float MaxEdgeLength = 0.0f;
};

struct IrregularQuadMesh
{
    std::vector<Mathematics::Vector2> Vertices;
    std::vector<bool> IsBoundary;
    std::vector<QuadFace> Quads;
    std::size_t MergedTrianglePairs = 0;
    std::size_t UnpairedTriangles = 0;
    QuadGridQuality InitialQuality;
    QuadGridQuality RelaxedQuality;
};

// Computes angle/edge regularity metrics for a planar quad mesh.
QuadGridQuality EvaluateQuadGridQuality(
    const std::vector<Mathematics::Vector2>& vertices,
    const std::vector<QuadFace>& quads);

// Hex-ring triangle subdivision -> random pair merging -> midpoint all-quad refinement -> Laplacian/edge relaxation.
IrregularQuadMesh GenerateIrregularQuadGrid(
    const IrregularGridParams& params,
    std::uint32_t seed);

} // namespace GameEngine::ProcgenCities
