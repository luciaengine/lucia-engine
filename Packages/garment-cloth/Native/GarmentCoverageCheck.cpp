#include "GarmentCoverageCheck.h"

#include "Mathematics/Geometry.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace GameEngine::GarmentCloth
{
namespace
{

bool IsFinite(const Vector3& v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

struct ClosestSurfaceHit
{
    bool Valid = false;
    float DistanceSq = std::numeric_limits<float>::infinity();
    float SignedDistance = 0.0f;
};

ClosestSurfaceHit FindClosestTriangleSurface(const Vector3& point, const GarmentMesh& mesh) noexcept
{
    ClosestSurfaceHit best{};
    const std::size_t triCount = mesh.Indices.size() / 3u;
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const Vector3& a = mesh.Positions[i0];
        const Vector3& b = mesh.Positions[i1];
        const Vector3& c = mesh.Positions[i2];
        const Vector3 cross = Vector3::Cross(b - a, c - a);
        const float crossLenSq = cross.LengthSquared();
        if (crossLenSq <= 1e-12f)
            continue;

        const Vector3 closest = Mathematics::ClosestPointOnTriangle(point, a, b, c);
        const Vector3 delta = point - closest;
        const float distSq = delta.LengthSquared();
        if (distSq < best.DistanceSq)
        {
            const Vector3 normal = cross * (1.0f / std::sqrt(crossLenSq));
            best.Valid = true;
            best.DistanceSq = distSq;
            best.SignedDistance = Vector3::Dot(delta, normal);
        }
    }
    return best;
}

struct EdgePair
{
    std::uint32_t A = 0u;
    std::uint32_t B = 0u;

    bool operator==(const EdgePair& other) const = default;
};

struct EdgePairHash
{
    std::size_t operator()(const EdgePair& e) const noexcept
    {
        uint64_t h = Hashing::kFnv1a64OffsetBasis;
        h = Hashing::Fnv1a64Value(h, e.A);
        h = Hashing::Fnv1a64Value(h, e.B);
        return static_cast<std::size_t>(h);
    }
};

} // namespace

GarmentClippingReport EvaluateGarmentClipping(
    const GarmentMesh& bodyRest,
    const GarmentMesh& bodyPosed,
    const GarmentMesh& garmentRest,
    const GarmentMesh& garmentPosed,
    const GarmentClippingOptions& options)
{
    GarmentClippingReport report{};
    const std::size_t vertexCount = std::min(bodyRest.Positions.size(), bodyPosed.Positions.size());
    const float maxCoverSq = options.RestCoverMaxDistance * options.RestCoverMaxDistance;

    for (std::size_t v = 0; v < vertexCount; ++v)
    {
        const ClosestSurfaceHit restHit = FindClosestTriangleSurface(bodyRest.Positions[v], garmentRest);
        if (!restHit.Valid || restHit.DistanceSq > maxCoverSq)
            continue;
        if (restHit.SignedDistance > options.RestInsideTolerance)
            continue;

        ++report.CoveredVertexCount;

        const ClosestSurfaceHit posedHit = FindClosestTriangleSurface(bodyPosed.Positions[v], garmentPosed);
        if (!posedHit.Valid)
            continue;
        if (posedHit.SignedDistance > options.PokeThroughTolerance)
        {
            ++report.PokeThroughCount;
            report.MaxPenetrationDepth = std::max(report.MaxPenetrationDepth, posedHit.SignedDistance);
            report.OffendingBodyVertices.push_back(static_cast<std::uint32_t>(v));
        }
    }

    return report;
}

GarmentTearReport EvaluateGarmentTears(
    const GarmentMesh& garmentRest,
    const GarmentMesh& garmentPosed,
    float maxStretchRatio)
{
    GarmentTearReport report{};
    const std::size_t vertexCount = std::min(garmentRest.Positions.size(), garmentPosed.Positions.size());
    const std::size_t triCount = garmentRest.Indices.size() / 3u;
    std::unordered_set<EdgePair, EdgePairHash> seenEdges;
    seenEdges.reserve(triCount * 2u);

    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t idx[3] = {
            garmentRest.Indices[t * 3u],
            garmentRest.Indices[t * 3u + 1u],
            garmentRest.Indices[t * 3u + 2u],
        };
        for (int e = 0; e < 3; ++e)
        {
            std::uint32_t a = idx[e];
            std::uint32_t b = idx[(e + 1) % 3];
            if (a == b || a >= vertexCount || b >= vertexCount)
                continue;
            if (a > b)
                std::swap(a, b);
            if (!seenEdges.emplace(EdgePair{a, b}).second)
                continue;

            ++report.CheckedEdgeCount;
            const Vector3& pa = garmentPosed.Positions[a];
            const Vector3& pb = garmentPosed.Positions[b];
            if (!IsFinite(pa) || !IsFinite(pb))
            {
                ++report.TornEdgeCount;
                report.OffendingEdges.push_back(GarmentTearEdge{a, b, std::numeric_limits<float>::infinity(), true});
                continue;
            }

            const float restLen = (garmentRest.Positions[b] - garmentRest.Positions[a]).Length();
            if (restLen <= 1e-6f)
                continue;

            const float posedLen = (pb - pa).Length();
            const float ratio = posedLen / restLen;
            report.MaxStretchRatio = std::max(report.MaxStretchRatio, ratio);
            if (ratio > maxStretchRatio)
            {
                ++report.TornEdgeCount;
                report.OffendingEdges.push_back(GarmentTearEdge{a, b, ratio, false});
            }
        }
    }

    return report;
}

GarmentSeamReport EvaluateExposedSkinSeams(
    const GarmentMesh& bodyPosed,
    const GarmentMesh& garmentPosed,
    std::span<const std::uint32_t> seamBodyVertices,
    float maxGapDistance)
{
    GarmentSeamReport report{};
    const float maxGapSq = maxGapDistance * maxGapDistance;
    for (std::uint32_t v : seamBodyVertices)
    {
        if (v >= bodyPosed.Positions.size())
            continue;
        ++report.CheckedSeamVertexCount;
        const ClosestSurfaceHit hit = FindClosestTriangleSurface(bodyPosed.Positions[v], garmentPosed);
        const float dist = hit.Valid ? std::sqrt(hit.DistanceSq) : std::numeric_limits<float>::infinity();
        report.MaxGapDistance = std::max(report.MaxGapDistance, dist);
        if (!hit.Valid || hit.DistanceSq > maxGapSq)
        {
            ++report.ExposedCount;
            report.ExposedBodyVertices.push_back(v);
        }
    }
    return report;
}

} // namespace GameEngine::GarmentCloth
