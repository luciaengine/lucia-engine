#pragma once

#include "GarmentCloth.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace GameEngine::GarmentCloth
{

struct GarmentClippingOptions
{
    /// Maximum distance at rest between a body vertex and its nearest garment triangle
    /// for the vertex to be considered covered by the garment.
    float RestCoverMaxDistance = 0.08f;
    /// Signed-distance tolerance at rest allowing a covered vertex to sit slightly on
    /// the garment plane before being treated as uncovered.
    float RestInsideTolerance = 0.005f;
    /// Positive outward offset beyond the posed garment face that counts as poke-through.
    float PokeThroughTolerance = 0.004f;
};

struct GarmentClippingReport
{
    std::uint32_t CoveredVertexCount = 0u;
    std::uint32_t PokeThroughCount = 0u;
    float MaxPenetrationDepth = 0.0f;
    std::vector<std::uint32_t> OffendingBodyVertices;

    bool IsClean() const noexcept { return PokeThroughCount == 0u; }
};

/// Identify body vertices covered by @p garmentRest in the rest pose, then check whether
/// any of those vertices protrude outside @p garmentPosed beyond PokeThroughTolerance.
GarmentClippingReport EvaluateGarmentClipping(
    const GarmentMesh& bodyRest,
    const GarmentMesh& bodyPosed,
    const GarmentMesh& garmentRest,
    const GarmentMesh& garmentPosed,
    const GarmentClippingOptions& options = {});

struct GarmentTearEdge
{
    std::uint32_t VertexA = 0u;
    std::uint32_t VertexB = 0u;
    float StretchRatio = 0.0f;
    bool NonFinite = false;
};

struct GarmentTearReport
{
    std::uint32_t CheckedEdgeCount = 0u;
    std::uint32_t TornEdgeCount = 0u;
    float MaxStretchRatio = 0.0f;
    std::vector<GarmentTearEdge> OffendingEdges;

    bool IsClean() const noexcept { return TornEdgeCount == 0u; }
};

/// Check every unique triangle edge for non-finite coordinates or stretch beyond @p maxStretchRatio.
GarmentTearReport EvaluateGarmentTears(
    const GarmentMesh& garmentRest,
    const GarmentMesh& garmentPosed,
    float maxStretchRatio = 1.6f);

struct GarmentSeamReport
{
    std::uint32_t CheckedSeamVertexCount = 0u;
    std::uint32_t ExposedCount = 0u;
    float MaxGapDistance = 0.0f;
    std::vector<std::uint32_t> ExposedBodyVertices;

    bool IsClean() const noexcept { return ExposedCount == 0u; }
};

/// Check seam-guarded body vertices to ensure each stays within @p maxGapDistance
/// of the posed garment surface.
GarmentSeamReport EvaluateExposedSkinSeams(
    const GarmentMesh& bodyPosed,
    const GarmentMesh& garmentPosed,
    std::span<const std::uint32_t> seamBodyVertices,
    float maxGapDistance = 0.03f);

} // namespace GameEngine::GarmentCloth
