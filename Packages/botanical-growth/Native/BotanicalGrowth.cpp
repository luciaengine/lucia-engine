#include "BotanicalGrowth.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace GameEngine::BotanicalGrowth
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kEpsilon = 1e-6f;

float SanitizeFloat(float value, float fallback, float low, float high)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, low, high);
}

float SmoothStep01(float t)
{
    const float c = std::clamp(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

Mathematics::Vector3 Lerp(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float t)
{
    return a + (b - a) * t;
}

Mathematics::Vector3 EvalHermite(const Mathematics::Vector3& p0,
                                 const Mathematics::Vector3& t0,
                                 const Mathematics::Vector3& p1,
                                 const Mathematics::Vector3& t1,
                                 float s)
{
    const float s2 = s * s;
    const float s3 = s2 * s;
    const float h00 = 2.0f * s3 - 3.0f * s2 + 1.0f;
    const float h10 = s3 - 2.0f * s2 + s;
    const float h01 = -2.0f * s3 + 3.0f * s2;
    const float h11 = s3 - s2;
    return p0 * h00 + t0 * h10 + p1 * h01 + t1 * h11;
}

float NextUnitFloat(std::uint32_t& state)
{
    // Deterministic xorshift32 generator.
    state ^= state << 13u;
    state ^= state >> 17u;
    state ^= state << 5u;
    return static_cast<float>(state & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

std::uint64_t MakeUndirectedEdgeKey(std::uint32_t a, std::uint32_t b)
{
    const std::uint32_t lo = std::min(a, b);
    const std::uint32_t hi = std::max(a, b);
    return (static_cast<std::uint64_t>(lo) << 32u) | static_cast<std::uint64_t>(hi);
}

struct DirectedEdgeRecord
{
    std::uint64_t Key = 0u;
    bool Forward = true; // true when triangle edge is (lo -> hi)
};

void AuditMeshTopology(const BotanicalMesh& mesh,
                       std::uint32_t& outNonManifoldEdges,
                       std::uint32_t& outInconsistentWindingEdges)
{
    outNonManifoldEdges = 0u;
    outInconsistentWindingEdges = 0u;
    if (!mesh.IsValid())
        return;

    std::vector<DirectedEdgeRecord> records;
    records.reserve(mesh.Indices.size());

    for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const std::uint32_t tri[3] = {mesh.Indices[i], mesh.Indices[i + 1], mesh.Indices[i + 2]};
        for (int e = 0; e < 3; ++e)
        {
            const std::uint32_t a = tri[e];
            const std::uint32_t b = tri[(e + 1) % 3];
            if (a == b)
                continue;
            records.push_back({MakeUndirectedEdgeKey(a, b), a < b});
        }
    }

    std::sort(records.begin(), records.end(), [](const DirectedEdgeRecord& lhs, const DirectedEdgeRecord& rhs) {
        return lhs.Key < rhs.Key;
    });

    std::size_t cursor = 0;
    while (cursor < records.size())
    {
        const std::uint64_t key = records[cursor].Key;
        std::size_t end = cursor;
        int forwardCount = 0;
        int reverseCount = 0;
        while (end < records.size() && records[end].Key == key)
        {
            if (records[end].Forward)
                ++forwardCount;
            else
                ++reverseCount;
            ++end;
        }
        const std::size_t total = end - cursor;
        if (total > 2u)
        {
            ++outNonManifoldEdges;
        }
        else if (total == 2u && (forwardCount != 1 || reverseCount != 1))
        {
            ++outInconsistentWindingEdges;
        }
        cursor = end;
    }
}

void AppendCylinderSegment(BotanicalMesh& mesh,
                           const Mathematics::Vector3& basePos,
                           const Mathematics::Vector3& tipPos,
                           float baseRadius,
                           float tipRadius,
                           std::uint32_t radialSegments,
                           std::uint32_t heightSegments)
{
    const Mathematics::Vector3 axis = (tipPos - basePos).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 refUp = (std::fabs(axis.y) < 0.9f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 right = Mathematics::Vector3::Cross(refUp, axis).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 forward = Mathematics::Vector3::Cross(axis, right).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

    const std::uint32_t baseVertex = mesh.VertexCount();
    for (std::uint32_t v = 0; v <= heightSegments; ++v)
    {
        const float vt = static_cast<float>(v) / static_cast<float>(heightSegments);
        const Mathematics::Vector3 center = Lerp(basePos, tipPos, vt);
        const float radius = baseRadius + (tipRadius - baseRadius) * vt;
        for (std::uint32_t u = 0; u < radialSegments; ++u)
        {
            const float ut = static_cast<float>(u) / static_cast<float>(radialSegments);
            const float theta = ut * kTwoPi;
            const Mathematics::Vector3 radial = right * std::cos(theta) + forward * std::sin(theta);
            mesh.Positions.push_back(center + radial * radius);
            mesh.Normals.push_back(radial);
            mesh.UVs.emplace_back(ut, vt);
        }
    }

    for (std::uint32_t v = 0; v < heightSegments; ++v)
    {
        for (std::uint32_t u = 0; u < radialSegments; ++u)
        {
            const std::uint32_t uNext = (u + 1u) % radialSegments;
            const std::uint32_t v00 = baseVertex + v * radialSegments + u;
            const std::uint32_t v10 = baseVertex + v * radialSegments + uNext;
            const std::uint32_t v01 = baseVertex + (v + 1u) * radialSegments + u;
            const std::uint32_t v11 = baseVertex + (v + 1u) * radialSegments + uNext;
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v01);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v10);
        }
    }
}

float EvaluateRawBarkHeightOffset(const BarkProfile& profile, float theta, float y)
{
    const float height = std::max(kEpsilon, profile.Params.Height);
    const float yClamped = std::max(0.0f, y);
    float offset = 0.0f;

    for (const RootButtressAnchor& buttress : profile.Buttresses)
    {
        const float angularMatch = 0.5f + 0.5f * std::cos(theta - buttress.Angle);
        const float lobeWidth = std::max(0.5f, profile.Params.ButtressSharpness / std::max(0.15f, buttress.AngularWidth * 2.0f));
        const float angularShape = std::pow(std::clamp(angularMatch, 0.0f, 1.0f), lobeWidth);
        const float decay = std::exp(-yClamped / std::max(0.05f, buttress.DecayHeight));
        const float topTaper = 1.0f - SmoothStep01(yClamped / height);
        offset += buttress.Amplitude * angularShape * decay * (0.35f + 0.65f * topTaper);
    }

    for (const BarkRibAnchor& rib : profile.Ribs)
    {
        const float twistedAngle = theta + rib.Twist * yClamped - rib.Angle;
        const float wave = std::cos(rib.Frequency * twistedAngle + rib.PhaseOffset);
        const float ridge = 0.5f + 0.5f * wave;
        // Sharpened furrow valleys with smooth convex ridges.
        const float furrow = std::pow(std::clamp(std::fabs(std::sin(0.5f * rib.Frequency * twistedAngle + 0.5f * rib.PhaseOffset)), 0.0f, 1.0f), 1.6f);
        offset += rib.Amplitude * (ridge - 0.5f) - profile.Params.FurrowDepth * (1.0f - furrow) / std::max(1.0f, static_cast<float>(profile.Ribs.size()));
    }

    return offset;
}

} // namespace

// ---------------------------------------------------------------------------
// Shared Mesh Utilities
// ---------------------------------------------------------------------------

bool BotanicalMesh::IsValid() const
{
    if (Positions.empty() || Indices.empty() || (Indices.size() % 3u) != 0u)
        return false;
    const std::uint32_t count = VertexCount();
    for (std::uint32_t idx : Indices)
    {
        if (idx >= count)
            return false;
    }
    return true;
}

float ComputeTriangleArea(const Mathematics::Vector3& a,
                          const Mathematics::Vector3& b,
                          const Mathematics::Vector3& c)
{
    const Mathematics::Vector3 cross = Mathematics::Vector3::Cross(b - a, c - a);
    return 0.5f * cross.Length();
}

float ComputeTotalSurfaceArea(const BotanicalMesh& mesh)
{
    if (!mesh.IsValid())
        return 0.0f;
    float area = 0.0f;
    for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        area += ComputeTriangleArea(
            mesh.Positions[mesh.Indices[i]],
            mesh.Positions[mesh.Indices[i + 1]],
            mesh.Positions[mesh.Indices[i + 2]]);
    }
    return area;
}

void RecomputeVertexNormals(BotanicalMesh& mesh)
{
    mesh.Normals.assign(mesh.Positions.size(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    if (!mesh.IsValid())
        return;

    for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const std::uint32_t i0 = mesh.Indices[i];
        const std::uint32_t i1 = mesh.Indices[i + 1];
        const std::uint32_t i2 = mesh.Indices[i + 2];
        const Mathematics::Vector3 faceCross = Mathematics::Vector3::Cross(
            mesh.Positions[i1] - mesh.Positions[i0],
            mesh.Positions[i2] - mesh.Positions[i0]);
        mesh.Normals[i0] = mesh.Normals[i0] + faceCross;
        mesh.Normals[i1] = mesh.Normals[i1] + faceCross;
        mesh.Normals[i2] = mesh.Normals[i2] + faceCross;
    }

    for (Mathematics::Vector3& n : mesh.Normals)
    {
        n = n.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    }
}

// ---------------------------------------------------------------------------
// 1. Plant Growth Animation
// ---------------------------------------------------------------------------

void GrowthAnimationParams::Sanitize()
{
    RevealWindow = SanitizeFloat(RevealWindow, 0.22f, 0.02f, 0.95f);
    HierarchyWeight = SanitizeFloat(HierarchyWeight, 0.5f, 0.0f, 4.0f);
    DistanceWeight = SanitizeFloat(DistanceWeight, 0.5f, 0.0f, 4.0f);
    CurvePower = SanitizeFloat(CurvePower, 1.0f, 0.25f, 4.0f);
    PreviewAge = SanitizeFloat(PreviewAge, 0.55f, 0.0f, 1.0f);
}

BotanicalMesh MakeHierarchySampleMesh(std::uint32_t stemRings, std::uint32_t branchCount)
{
    stemRings = std::clamp(stemRings, 2u, 32u);
    branchCount = std::clamp(branchCount, 1u, 12u);

    BotanicalMesh mesh;
    AppendCylinderSegment(mesh,
                          Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                          Mathematics::Vector3(0.0f, 2.4f, 0.0f),
                          0.16f, 0.08f, 10u, stemRings);

    for (std::uint32_t b = 0; b < branchCount; ++b)
    {
        const float frac = static_cast<float>(b + 1u) / static_cast<float>(branchCount + 1u);
        const float azimuth = static_cast<float>(b) * (kTwoPi / static_cast<float>(branchCount));
        const Mathematics::Vector3 start(0.0f, 0.5f + 1.6f * frac, 0.0f);
        const Mathematics::Vector3 end(std::cos(azimuth) * 0.95f, start.y + 0.55f, std::sin(azimuth) * 0.95f);
        AppendCylinderSegment(mesh, start, end, 0.06f, 0.025f, 6u, 4u);
    }

    RecomputeVertexNormals(mesh);
    return mesh;
}

VertexGrowthData ComputeVertexBirthTimes(const BotanicalMesh& mesh,
                                         std::span<const std::uint32_t> rootVertices,
                                         std::span<const std::uint32_t> vertexSupportDepths,
                                         const GrowthAnimationParams& rawParams)
{
    GrowthAnimationParams params = rawParams;
    params.Sanitize();

    VertexGrowthData result;
    const std::size_t count = mesh.Positions.size();
    result.BirthTimes.assign(count, 0.0f);
    result.GeodesicDistances.assign(count, 0.0f);
    result.SupportDepths.assign(count, 0u);
    if (count == 0u)
        return result;

    for (std::size_t i = 0; i < count; ++i)
    {
        const std::uint32_t depth = (i < vertexSupportDepths.size()) ? vertexSupportDepths[i] : 0u;
        result.SupportDepths[i] = depth;
        result.MaxDepth = std::max(result.MaxDepth, depth);
    }

    // Build undirected adjacency list with Euclidean edge weights.
    struct NeighborEdge
    {
        std::uint32_t Target = 0u;
        float Length = 0.0f;
    };
    std::vector<std::vector<NeighborEdge>> adjacency(count);
    for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const std::uint32_t tri[3] = {mesh.Indices[i], mesh.Indices[i + 1], mesh.Indices[i + 2]};
        for (int e = 0; e < 3; ++e)
        {
            const std::uint32_t u = tri[e];
            const std::uint32_t v = tri[(e + 1) % 3];
            if (u >= count || v >= count || u == v)
                continue;
            const float len = (mesh.Positions[u] - mesh.Positions[v]).Length();
            if (!std::isfinite(len))
                continue;
            adjacency[u].push_back({v, len});
            adjacency[v].push_back({u, len});
        }
    }

    constexpr float kUnreached = std::numeric_limits<float>::infinity();
    std::vector<float> dist(count, kUnreached);

    using QueueEntry = std::pair<float, std::uint32_t>;
    std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> frontier;

    bool seededAny = false;
    for (std::uint32_t root : rootVertices)
    {
        if (root < count)
        {
            dist[root] = 0.0f;
            frontier.emplace(0.0f, root);
            seededAny = true;
        }
    }
    if (!seededAny)
    {
        // Default to lowest vertex if caller provided no root vertices.
        std::uint32_t lowestIdx = 0u;
        for (std::uint32_t i = 1u; i < static_cast<std::uint32_t>(count); ++i)
        {
            if (mesh.Positions[i].y < mesh.Positions[lowestIdx].y)
                lowestIdx = i;
        }
        dist[lowestIdx] = 0.0f;
        frontier.emplace(0.0f, lowestIdx);
    }

    while (!frontier.empty())
    {
        const auto [d, u] = frontier.top();
        frontier.pop();
        if (d > dist[u])
            continue;
        for (const NeighborEdge& edge : adjacency[u])
        {
            const float candidate = d + edge.Length;
            if (candidate < dist[edge.Target])
            {
                dist[edge.Target] = candidate;
                frontier.emplace(candidate, edge.Target);
            }
        }
    }

    float maxFiniteDist = 0.0f;
    for (float d : dist)
    {
        if (std::isfinite(d))
            maxFiniteDist = std::max(maxFiniteDist, d);
    }
    for (float& d : dist)
    {
        if (!std::isfinite(d))
            d = maxFiniteDist;
    }

    result.GeodesicDistances = dist;
    result.MaxDistance = maxFiniteDist;

    float weightSum = params.HierarchyWeight + params.DistanceWeight;
    float hWeight = params.HierarchyWeight;
    float dWeight = params.DistanceWeight;
    if (weightSum <= kEpsilon)
    {
        hWeight = 0.0f;
        dWeight = 1.0f;
        weightSum = 1.0f;
    }
    hWeight /= weightSum;
    dWeight /= weightSum;

    for (std::size_t i = 0; i < count; ++i)
    {
        const float normDepth = (result.MaxDepth > 0u)
            ? static_cast<float>(result.SupportDepths[i]) / static_cast<float>(result.MaxDepth)
            : 0.0f;
        const float normDist = (result.MaxDistance > kEpsilon)
            ? dist[i] / result.MaxDistance
            : 0.0f;
        const float blended = std::clamp(hWeight * normDepth + dWeight * normDist, 0.0f, 1.0f);
        result.BirthTimes[i] = std::clamp(std::pow(blended, params.CurvePower), 0.0f, 1.0f);
    }

    return result;
}

float EvaluateGrowthReveal(float birthTime, float age, const GrowthAnimationParams& rawParams)
{
    GrowthAnimationParams params = rawParams;
    params.Sanitize();

    const float b = std::clamp(std::isfinite(birthTime) ? birthTime : 0.0f, 0.0f, 1.0f);
    const float t = std::clamp(std::isfinite(age) ? age : 0.0f, 0.0f, 1.0f);
    const float w = std::clamp(params.RevealWindow, 0.001f, 0.99f);
    const float start = b * (1.0f - w);
    const float linear = std::clamp((t - start) / w, 0.0f, 1.0f);
    return params.SmoothStep ? SmoothStep01(linear) : linear;
}

std::vector<float> EvaluateGrowthRevealField(const VertexGrowthData& data,
                                             float age,
                                             const GrowthAnimationParams& params)
{
    std::vector<float> reveal;
    reveal.reserve(data.BirthTimes.size());
    for (float birth : data.BirthTimes)
    {
        reveal.push_back(EvaluateGrowthReveal(birth, age, params));
    }
    return reveal;
}

// ---------------------------------------------------------------------------
// 2. Plant Growth Morph Rig
// ---------------------------------------------------------------------------

std::string_view MorphPartKindLabel(MorphPartKind kind)
{
    switch (kind)
    {
    case MorphPartKind::Wood: return "Wood";
    case MorphPartKind::Twig: return "Twig";
    case MorphPartKind::Tube: return "Tube";
    case MorphPartKind::Pop:  return "Pop";
    }
    return "Wood";
}

void MorphRigParams::Sanitize()
{
    WoodDuration = SanitizeFloat(WoodDuration, 0.36f, 0.05f, 2.0f);
    TwigDuration = SanitizeFloat(TwigDuration, 0.26f, 0.05f, 2.0f);
    TubeDuration = SanitizeFloat(TubeDuration, 0.22f, 0.05f, 2.0f);
    PopDuration = SanitizeFloat(PopDuration, 0.14f, 0.05f, 2.0f);
    PreviewAge = SanitizeFloat(PreviewAge, 0.65f, 0.0f, 1.0f);
}

std::vector<MorphNodeInput> MakeSampleMorphSkeleton()
{
    return {
        // Primary trunk (Wood)
        {-1, MorphPartKind::Wood, {0.0f, 0.0f, 0.0f}, {0.0f, 1.2f, 0.0f}, 0.12f, 1.0f},
        // Secondary stem (Wood)
        {0, MorphPartKind::Wood, {0.0f, 1.2f, 0.0f}, {0.0f, 2.2f, 0.0f}, 0.08f, 0.9f},
        // Side branches (Twig)
        {0, MorphPartKind::Twig, {0.0f, 0.9f, 0.0f}, {0.75f, 1.45f, 0.15f}, 0.045f, 1.0f},
        {1, MorphPartKind::Twig, {0.0f, 1.9f, 0.0f}, {-0.65f, 2.45f, -0.2f}, 0.04f, 1.0f},
        // Petiole tubes (Tube)
        {2, MorphPartKind::Tube, {0.75f, 1.45f, 0.15f}, {0.98f, 1.68f, 0.22f}, 0.02f, 0.8f},
        {3, MorphPartKind::Tube, {-0.65f, 2.45f, -0.2f}, {-0.88f, 2.68f, -0.3f}, 0.02f, 0.8f},
        // Leaf buds (Pop)
        {4, MorphPartKind::Pop, {0.98f, 1.68f, 0.22f}, {1.22f, 1.82f, 0.28f}, 0.14f, 1.0f},
        {5, MorphPartKind::Pop, {-0.88f, 2.68f, -0.3f}, {-1.12f, 2.82f, -0.36f}, 0.14f, 1.0f},
        {1, MorphPartKind::Pop, {0.0f, 2.2f, 0.0f}, {0.0f, 2.55f, 0.0f}, 0.16f, 1.0f},
    };
}

MorphRig CompilePlantMorphRig(std::span<const MorphNodeInput> nodes,
                              const MorphRigParams& rawParams)
{
    MorphRigParams params = rawParams;
    params.Sanitize();

    MorphRig rig;
    const std::size_t count = nodes.size();
    rig.Bindings.resize(count);
    if (count == 0u)
        return rig;

    auto baseDuration = [&params](MorphPartKind kind) -> float {
        switch (kind)
        {
        case MorphPartKind::Wood: return params.WoodDuration;
        case MorphPartKind::Twig: return params.TwigDuration;
        case MorphPartKind::Tube: return params.TubeDuration;
        case MorphPartKind::Pop:  return params.PopDuration;
        }
        return params.WoodDuration;
    };

    // Resolve topological order safely, handling out-of-order parents and breaking any cycles.
    std::vector<std::uint8_t> visitState(count, 0u); // 0=unvisited, 1=visiting, 2=done
    std::vector<std::uint32_t> order;
    order.reserve(count);

    auto dfs = [&](auto&& self, std::uint32_t idx) -> void {
        if (visitState[idx] == 2u)
            return;
        if (visitState[idx] == 1u)
        {
            rig.IsCausallyValid = false;
            return;
        }
        visitState[idx] = 1u;
        const int parent = nodes[idx].ParentIndex;
        if (parent >= 0 && static_cast<std::size_t>(parent) < count)
            self(self, static_cast<std::uint32_t>(parent));
        visitState[idx] = 2u;
        order.push_back(idx);
    };

    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(count); ++i)
    {
        dfs(dfs, i);
    }

    float maxComplete = 0.0f;
    for (std::uint32_t idx : order)
    {
        const MorphNodeInput& input = nodes[idx];
        MorphBinding& binding = rig.Bindings[idx];
        binding.NodeIndex = idx;
        binding.ParentIndex = (input.ParentIndex >= 0 && static_cast<std::size_t>(input.ParentIndex) < count && input.ParentIndex != static_cast<int>(idx))
            ? input.ParentIndex
            : -1;
        binding.Kind = input.Kind;
        binding.BasePosition = input.BasePosition;
        binding.TipPosition = input.TipPosition;
        binding.Radius = SanitizeFloat(input.Radius, 0.05f, 0.001f, 5.0f);
        binding.ParentAttachT = 1.0f;

        const float localScale = SanitizeFloat(input.LocalDurationScale, 1.0f, 0.1f, 8.0f);
        const float duration = std::max(0.02f, baseDuration(input.Kind) * localScale);

        float arrival = 0.0f;
        if (binding.ParentIndex >= 0)
        {
            const MorphBinding& parentBinding = rig.Bindings[static_cast<std::size_t>(binding.ParentIndex)];
            const Mathematics::Vector3 pSeg = parentBinding.TipPosition - parentBinding.BasePosition;
            const float segLenSq = pSeg.LengthSquared();
            float attachT = 1.0f;
            if (segLenSq > kEpsilon && input.Kind != MorphPartKind::Pop)
            {
                const float proj = Mathematics::Vector3::Dot(input.BasePosition - parentBinding.BasePosition, pSeg) / segLenSq;
                attachT = std::clamp(proj, 0.0f, 1.0f);
            }
            binding.ParentAttachT = attachT;

            // Snap child base to exact point on parent segment for zero-detachment guarantee.
            if (parentBinding.Kind != MorphPartKind::Pop)
                binding.BasePosition = Lerp(parentBinding.BasePosition, parentBinding.TipPosition, attachT);
            else
                binding.BasePosition = parentBinding.TipPosition;

            // Causal arrival: leaves (Pop) strictly wait for their parent stem/tube to finish.
            if (input.Kind == MorphPartKind::Pop)
                arrival = parentBinding.CompleteTime;
            else
                arrival = parentBinding.ArrivalTime + (parentBinding.CompleteTime - parentBinding.ArrivalTime) * attachT;
        }

        binding.ArrivalTime = arrival;
        binding.CompleteTime = arrival + duration;
        maxComplete = std::max(maxComplete, binding.CompleteTime);
    }

    // Normalize all arrival/complete timestamps into [0, 1] preserving exact causal ordering.
    if (maxComplete > kEpsilon)
    {
        const float invMax = 1.0f / maxComplete;
        for (MorphBinding& binding : rig.Bindings)
        {
            binding.ArrivalTime = std::clamp(binding.ArrivalTime * invMax, 0.0f, 1.0f);
            binding.CompleteTime = std::clamp(binding.CompleteTime * invMax, binding.ArrivalTime, 1.0f);
        }
    }

    rig.MaxDetachmentDistance = MeasureMaxMorphDetachment(rig, 32u);
    if (rig.MaxDetachmentDistance > 1e-3f)
        rig.IsCausallyValid = false;

    return rig;
}

std::vector<MorphNodePose> EvaluateMorphRig(const MorphRig& rig, float age)
{
    const float t = std::clamp(std::isfinite(age) ? age : 0.0f, 0.0f, 1.0f);
    std::vector<MorphNodePose> poses(rig.Bindings.size());

    for (std::size_t i = 0; i < rig.Bindings.size(); ++i)
    {
        const MorphBinding& binding = rig.Bindings[i];
        MorphNodePose& pose = poses[i];
        const float span = std::max(kEpsilon, binding.CompleteTime - binding.ArrivalTime);
        const float raw = std::clamp((t - binding.ArrivalTime) / span, 0.0f, 1.0f);
        const float eased = SmoothStep01(raw);

        pose.Active = (t >= binding.ArrivalTime && raw > 0.0f) || (t >= 1.0f);
        pose.GrowthProgress = raw;
        pose.EvaluatedBase = binding.BasePosition;
        if (binding.Kind == MorphPartKind::Pop)
        {
            pose.PopScale = eased;
            pose.EvaluatedTip = Lerp(binding.BasePosition, binding.TipPosition, eased);
        }
        else
        {
            // Linear elongation ensures child attachT points are reached at the exact causal ArrivalTime.
            pose.PopScale = pose.Active ? 1.0f : 0.0f;
            pose.EvaluatedTip = Lerp(binding.BasePosition, binding.TipPosition, raw);
        }
    }

    return poses;
}

float MeasureMaxMorphDetachment(const MorphRig& rig, std::uint32_t ageSamples)
{
    if (rig.Bindings.empty())
        return 0.0f;
    const std::uint32_t samples = std::max(2u, ageSamples);
    float maxGap = 0.0f;

    for (std::uint32_t s = 0u; s <= samples; ++s)
    {
        const float age = static_cast<float>(s) / static_cast<float>(samples);
        const std::vector<MorphNodePose> poses = EvaluateMorphRig(rig, age);
        for (std::size_t i = 0; i < rig.Bindings.size(); ++i)
        {
            const MorphBinding& binding = rig.Bindings[i];
            if (binding.ParentIndex < 0 || !poses[i].Active)
                continue;
            const std::size_t pIdx = static_cast<std::size_t>(binding.ParentIndex);
            const MorphNodePose& parentPose = poses[pIdx];
            const MorphBinding& parentBinding = rig.Bindings[pIdx];
            const float parentLen = (parentBinding.TipPosition - parentBinding.BasePosition).Length();
            const float currentLen = (parentPose.EvaluatedTip - parentPose.EvaluatedBase).Length();
            const float requiredLen = binding.ParentAttachT * parentLen;
            if (currentLen + 1e-4f < requiredLen)
            {
                maxGap = std::max(maxGap, requiredLen - currentLen);
            }
            const float baseDrift = (poses[i].EvaluatedBase - Lerp(parentBinding.BasePosition, parentBinding.TipPosition, binding.ParentAttachT)).Length();
            maxGap = std::max(maxGap, baseDrift);
        }
    }
    return maxGap;
}

// ---------------------------------------------------------------------------
// 3. Trellis-Guided Growth
// ---------------------------------------------------------------------------

void TrellisGrowthParams::Sanitize()
{
    Steps = std::clamp(Steps, 2u, 256u);
    SegmentLength = SanitizeFloat(SegmentLength, 0.16f, 0.02f, 2.0f);
    AttractionWeight = SanitizeFloat(AttractionWeight, 0.70f, 0.0f, 4.0f);
    TangentAlignWeight = SanitizeFloat(TangentAlignWeight, 0.55f, 0.0f, 4.0f);
    ClimbStiffness = SanitizeFloat(ClimbStiffness, 0.40f, 0.0f, 0.98f);
    UpwardBias = SanitizeFloat(UpwardBias, 0.35f, -1.0f, 2.0f);
    TrellisOffset = SanitizeFloat(TrellisOffset, 0.04f, 0.0f, 1.0f);
    AttractionRadius = SanitizeFloat(AttractionRadius, 2.5f, 0.1f, 20.0f);
}

TrellisQueryResult QueryNearestTrellisPoint(const TrellisGrid& grid,
                                            const Mathematics::Vector3& point)
{
    const float width = std::max(kEpsilon, grid.Width);
    const float height = std::max(kEpsilon, grid.Height);
    const Mathematics::Vector3 uDir = grid.AxisU.NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 vRaw = grid.AxisV - uDir * Mathematics::Vector3::Dot(grid.AxisV, uDir);
    const Mathematics::Vector3 vDir = vRaw.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 normal = Mathematics::Vector3::Cross(uDir, vDir).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

    const Mathematics::Vector3 rel = point - grid.Origin;
    const float projU = std::clamp(Mathematics::Vector3::Dot(rel, uDir), 0.0f, width);
    const float projV = std::clamp(Mathematics::Vector3::Dot(rel, vDir), 0.0f, height);

    TrellisQueryResult out;
    out.NearestPoint = grid.Origin + uDir * projU + vDir * projV;
    out.SurfaceNormal = normal;
    out.ClimbTangent = vDir;
    out.U = projU / width;
    out.V = projV / height;
    out.Distance = (point - out.NearestPoint).Length();
    return out;
}

TrellisBranchPath GrowBranchTowardTrellis(const TrellisGrid& grid,
                                          const Mathematics::Vector3& startPoint,
                                          const Mathematics::Vector3& startDirection,
                                          const TrellisGrowthParams& rawParams)
{
    TrellisGrowthParams params = rawParams;
    params.Sanitize();

    TrellisBranchPath path;
    path.Points.reserve(params.Steps + 1u);
    path.Tangents.reserve(params.Steps + 1u);

    Mathematics::Vector3 pos = startPoint;
    Mathematics::Vector3 dir = startDirection.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    const TrellisQueryResult initialQuery = QueryNearestTrellisPoint(grid, pos);
    path.InitialDistanceToTrellis = initialQuery.Distance;
    float distSum = initialQuery.Distance;

    path.Points.push_back(pos);
    path.Tangents.push_back(dir);

    for (std::uint32_t step = 0u; step < params.Steps; ++step)
    {
        const TrellisQueryResult query = QueryNearestTrellisPoint(grid, pos);
        const float sideSign = (Mathematics::Vector3::Dot(pos - query.NearestPoint, query.SurfaceNormal) >= 0.0f) ? 1.0f : -1.0f;
        const Mathematics::Vector3 targetSurfacePoint = query.NearestPoint + query.SurfaceNormal * (sideSign * params.TrellisOffset);
        const Mathematics::Vector3 toTarget = targetSurfacePoint - pos;
        const float targetDist = toTarget.Length();
        const float proximityFactor = std::clamp(1.0f - (query.Distance / params.AttractionRadius), 0.15f, 1.0f);

        Mathematics::Vector3 steering = query.ClimbTangent * params.UpwardBias;
        if (targetDist > kEpsilon)
            steering = steering + (toTarget / targetDist) * (params.AttractionWeight * (0.5f + 0.5f * proximityFactor));

        // Align tangent along the trellis vertical climb axis once close to the surface.
        steering = steering + query.ClimbTangent * (params.TangentAlignWeight * proximityFactor);

        const Mathematics::Vector3 desiredDir = steering.NormalizeOr(dir);
        const float turnBlend = 1.0f - params.ClimbStiffness;
        dir = Lerp(dir, desiredDir, turnBlend).NormalizeOr(desiredDir);
        pos = pos + dir * params.SegmentLength;

        const float updatedDist = QueryNearestTrellisPoint(grid, pos).Distance;
        distSum += updatedDist;
        path.Points.push_back(pos);
        path.Tangents.push_back(dir);
    }

    path.FinalDistanceToTrellis = QueryNearestTrellisPoint(grid, pos).Distance;
    path.MeanDistanceToTrellis = distSum / static_cast<float>(path.Points.size());
    return path;
}

// ---------------------------------------------------------------------------
// 4. Branch Collar Welding
// ---------------------------------------------------------------------------

void BranchCollarParams::Sanitize()
{
    TrunkRadius = SanitizeFloat(TrunkRadius, 0.55f, 0.15f, 4.0f);
    TrunkHeight = SanitizeFloat(TrunkHeight, 3.0f, 0.5f, 20.0f);
    TrunkRadialSegments = std::clamp(TrunkRadialSegments, 8u, 96u);
    TrunkHeightSegments = std::clamp(TrunkHeightSegments, 4u, 64u);
    BranchRadius = SanitizeFloat(BranchRadius, 0.22f, 0.04f, TrunkRadius * 0.7f);
    BranchLength = SanitizeFloat(BranchLength, 1.1f, 0.15f, 8.0f);
    BranchHeightRatio = SanitizeFloat(BranchHeightRatio, 0.55f, 0.2f, 0.8f);
    BranchAzimuthRadians = SanitizeFloat(BranchAzimuthRadians, 0.0f, -kPi * 2.0f, kPi * 2.0f);
    BranchPitchRadians = SanitizeFloat(BranchPitchRadians, 0.35f, -0.9f, 0.9f);
    CollarRings = std::clamp(CollarRings, 2u, 24u);
    CollarFlare = SanitizeFloat(CollarFlare, 0.12f, 0.0f, 0.8f);
    HermiteTangentScale = SanitizeFloat(HermiteTangentScale, 0.55f, 0.1f, 1.5f);
}

CollarWeldResult BuildWeldedBranchCollar(const BranchCollarParams& rawParams)
{
    BranchCollarParams params = rawParams;
    params.Sanitize();

    CollarWeldResult result;
    BotanicalMesh& mesh = result.Mesh;

    const std::uint32_t S = params.TrunkRadialSegments;
    const std::uint32_t H = params.TrunkHeightSegments;
    const float R = params.TrunkRadius;
    const float trunkH = params.TrunkHeight;

    // 1. Construct seamless cylindrical trunk vertices (u wraps modulo S so there is no split seam).
    mesh.Positions.reserve(static_cast<std::size_t>(H + 1u) * S + 256u);
    mesh.UVs.reserve(static_cast<std::size_t>(H + 1u) * S + 256u);
    for (std::uint32_t v = 0u; v <= H; ++v)
    {
        const float vt = static_cast<float>(v) / static_cast<float>(H);
        const float y = vt * trunkH;
        for (std::uint32_t u = 0u; u < S; ++u)
        {
            const float ut = static_cast<float>(u) / static_cast<float>(S);
            const float theta = ut * kTwoPi;
            mesh.Positions.emplace_back(R * std::cos(theta), y, R * std::sin(theta));
            mesh.UVs.emplace_back(ut, vt);
        }
    }

    auto trunkVid = [S](std::uint32_t u, std::uint32_t v) -> std::uint32_t {
        return v * S + (u % S);
    };

    // 2. Select patch window [u0, u0+patchW) x [v0, v0+patchH) strictly inside the trunk height.
    float azWrapped = std::fmod(params.BranchAzimuthRadians, kTwoPi);
    if (azWrapped < 0.0f)
        azWrapped += kTwoPi;
    const float centerUf = (azWrapped / kTwoPi) * static_cast<float>(S);
    const std::uint32_t centerU = static_cast<std::uint32_t>(std::lround(centerUf)) % S;
    const std::uint32_t centerV = std::clamp(
        static_cast<std::uint32_t>(std::lround(params.BranchHeightRatio * static_cast<float>(H))),
        2u, H - 2u);

    const float cellArc = (kTwoPi * R) / static_cast<float>(S);
    const float cellHeight = trunkH / static_cast<float>(H);
    const std::uint32_t halfW = std::clamp(
        static_cast<std::uint32_t>(std::max(1.0f, std::round(params.BranchRadius / std::max(kEpsilon, cellArc)))),
        1u, std::max(1u, (S - 2u) / 2u));
    const std::uint32_t halfH = std::clamp(
        static_cast<std::uint32_t>(std::max(1.0f, std::round(params.BranchRadius / std::max(kEpsilon, cellHeight)))),
        1u, std::max(1u, (H - 2u) / 2u));

    const std::uint32_t patchW = std::min(halfW * 2u, S - 2u);
    const std::uint32_t u0 = (centerU + S - (patchW / 2u)) % S;
    std::uint32_t v0 = (centerV > halfH) ? (centerV - halfH) : 1u;
    std::uint32_t v1 = std::min(H - 1u, v0 + halfH * 2u);
    if (v1 <= v0)
        v1 = std::min(H - 1u, v0 + 1u);
    const std::uint32_t patchH = v1 - v0;

    std::vector<std::uint8_t> removedQuad(static_cast<std::size_t>(S) * H, 0u);
    for (std::uint32_t dv = 0u; dv < patchH; ++dv)
    {
        const std::uint32_t v = v0 + dv;
        for (std::uint32_t du = 0u; du < patchW; ++du)
        {
            const std::uint32_t u = (u0 + du) % S;
            removedQuad[static_cast<std::size_t>(v) * S + u] = 1u;
            ++result.RemovedPatchQuadCount;
        }
    }

    // 3. Emit kept trunk quads with outward CCW winding.
    for (std::uint32_t v = 0u; v < H; ++v)
    {
        for (std::uint32_t u = 0u; u < S; ++u)
        {
            if (removedQuad[static_cast<std::size_t>(v) * S + u] != 0u)
                continue;
            const std::uint32_t v00 = trunkVid(u, v);
            const std::uint32_t v10 = trunkVid(u + 1u, v);
            const std::uint32_t v01 = trunkVid(u, v + 1u);
            const std::uint32_t v11 = trunkVid(u + 1u, v + 1u);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v01);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v10);
        }
    }

    // 4. Trace exact patch boundary rim loop (matching removed patch half-edges so collar reverses kept trunk edges).
    result.RimVertexIndices.reserve(static_cast<std::size_t>(2u * (patchW + patchH)));
    for (std::uint32_t dv = 0u; dv < patchH; ++dv)
        result.RimVertexIndices.push_back(trunkVid(u0, v0 + dv));
    for (std::uint32_t du = 0u; du < patchW; ++du)
        result.RimVertexIndices.push_back(trunkVid(u0 + du, v0 + patchH));
    for (std::uint32_t dv = patchH; dv > 0u; --dv)
        result.RimVertexIndices.push_back(trunkVid(u0 + patchW, v0 + dv));
    for (std::uint32_t du = patchW; du > 0u; --du)
        result.RimVertexIndices.push_back(trunkVid(u0 + du, v0));

    const std::size_t rimCount = result.RimVertexIndices.size();

    // 5. Build branch coordinate frame centered directly over the removed patch.
    const float midTheta = ((static_cast<float>(u0) + 0.5f * static_cast<float>(patchW)) / static_cast<float>(S)) * kTwoPi;
    const float midY = ((static_cast<float>(v0) + 0.5f * static_cast<float>(patchH)) / static_cast<float>(H)) * trunkH;
    const Mathematics::Vector3 radialOut(std::cos(midTheta), 0.0f, std::sin(midTheta));
    const Mathematics::Vector3 tangentU(-std::sin(midTheta), 0.0f, std::cos(midTheta));
    const Mathematics::Vector3 trunkUp(0.0f, 1.0f, 0.0f);
    const Mathematics::Vector3 holeCenter = radialOut * R + trunkUp * midY;

    const Mathematics::Vector3 branchDir = (radialOut * std::cos(params.BranchPitchRadians) + trunkUp * std::sin(params.BranchPitchRadians)).NormalizeOr(radialOut);
    const Mathematics::Vector3 branchRight = tangentU;
    const Mathematics::Vector3 branchUp = Mathematics::Vector3::Cross(branchRight, branchDir).NormalizeOr(trunkUp);

    const float collarOffset = std::max(params.BranchRadius * 0.85f, params.BranchLength * 0.32f);
    const Mathematics::Vector3 branchBaseCenter = holeCenter + branchDir * collarOffset;
    const Mathematics::Vector3 branchTipCenter = branchBaseCenter + branchDir * std::max(0.1f, params.BranchLength);

    // Precompute rim-matched radial unit vectors in the branch cross-section plane (zero twist).
    std::vector<Mathematics::Vector3> branchRadials;
    branchRadials.reserve(rimCount);
    result.BranchBaseRingIndices.resize(rimCount, 0u);

    std::vector<Mathematics::Vector3> startTangents;
    startTangents.reserve(rimCount);
    std::vector<Mathematics::Vector3> endPositions;
    endPositions.reserve(rimCount);
    std::vector<Mathematics::Vector3> endTangents;
    endTangents.reserve(rimCount);

    for (std::size_t k = 0; k < rimCount; ++k)
    {
        const Mathematics::Vector3 p0 = mesh.Positions[result.RimVertexIndices[k]];
        const Mathematics::Vector3 rel = p0 - holeCenter;
        const float px = Mathematics::Vector3::Dot(rel, branchRight);
        const float py = Mathematics::Vector3::Dot(rel, branchUp);
        const Mathematics::Vector3 dir2d = (branchRight * px + branchUp * py).NormalizeOr(branchRight);
        branchRadials.push_back(dir2d);

        const Mathematics::Vector3 p1 = branchBaseCenter + dir2d * params.BranchRadius;
        endPositions.push_back(p1);

        const float span = (p1 - p0).Length();
        const float flareFactor = std::clamp(0.35f + params.CollarFlare, 0.0f, 1.0f);
        const Mathematics::Vector3 p0Out = Mathematics::Vector3(p0.x, 0.0f, p0.z).NormalizeOr(radialOut);
        const Mathematics::Vector3 toCenter = (holeCenter - p0).NormalizeOr(branchDir);
        const Mathematics::Vector3 trunkTangent = (toCenter - p0Out * Mathematics::Vector3::Dot(toCenter, p0Out)).NormalizeOr(branchDir);
        const Mathematics::Vector3 t0Dir = Lerp(trunkTangent, branchDir, flareFactor).NormalizeOr(branchDir);
        startTangents.push_back(t0Dir * (span * params.HermiteTangentScale));
        endTangents.push_back(branchDir * (span * params.HermiteTangentScale));
    }

    // 6. Loft Hermite collar rings from RimVertexIndices (ring 0) to BranchBaseRingIndices (ring CollarRings).
    std::vector<std::uint32_t> prevRing = result.RimVertexIndices;
    float minAlign = 1.0f;

    for (std::uint32_t r = 1u; r <= params.CollarRings; ++r)
    {
        const float s = static_cast<float>(r) / static_cast<float>(params.CollarRings);
        const float ringFlare = std::sin(s * kPi) * params.CollarFlare * params.BranchRadius;
        const float stripMidS = (static_cast<float>(r) - 0.5f) / static_cast<float>(params.CollarRings);
        const Mathematics::Vector3 ringAxisCenter = Lerp(holeCenter, branchBaseCenter, stripMidS);

        std::vector<std::uint32_t> currRing;
        currRing.reserve(rimCount);
        for (std::size_t k = 0; k < rimCount; ++k)
        {
            const Mathematics::Vector3 p0 = mesh.Positions[result.RimVertexIndices[k]];
            const Mathematics::Vector3 pos = EvalHermite(p0, startTangents[k], endPositions[k], endTangents[k], s) + branchRadials[k] * ringFlare;
            const std::uint32_t vid = mesh.VertexCount();
            mesh.Positions.push_back(pos);
            mesh.UVs.emplace_back(static_cast<float>(k) / static_cast<float>(rimCount), s);
            currRing.push_back(vid);
        }

        if (r == params.CollarRings)
            result.BranchBaseRingIndices = currRing;

        for (std::size_t k = 0; k < rimCount; ++k)
        {
            const std::size_t kNext = (k + 1u) % rimCount;
            const std::uint32_t a = prevRing[k];
            const std::uint32_t b = prevRing[kNext];
            const std::uint32_t c = currRing[k];
            const std::uint32_t d = currRing[kNext];

            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(c);
            result.CollarTriangleCount += 2u;

            // Measure outward normal alignment relative to the collar axis point.
            const Mathematics::Vector3 n1 = Mathematics::Vector3::Cross(
                mesh.Positions[b] - mesh.Positions[a],
                mesh.Positions[d] - mesh.Positions[a]).NormalizeOr(branchRadials[k]);
            const Mathematics::Vector3 c1 = (mesh.Positions[a] + mesh.Positions[b] + mesh.Positions[d]) * (1.0f / 3.0f);
            const Mathematics::Vector3 out1 = (c1 - ringAxisCenter).NormalizeOr(branchRadials[k]);
            minAlign = std::min(minAlign, Mathematics::Vector3::Dot(n1, out1));
        }

        prevRing = std::move(currRing);
    }

    // 7. Extend child branch tube cleanly past the welded base ring.
    constexpr std::uint32_t kBranchExtensionRings = 2u;
    for (std::uint32_t r = 1u; r <= kBranchExtensionRings; ++r)
    {
        const float vt = static_cast<float>(r) / static_cast<float>(kBranchExtensionRings);
        const Mathematics::Vector3 center = Lerp(branchBaseCenter, branchTipCenter, vt);
        const float rad = params.BranchRadius * (1.0f - 0.18f * vt);
        std::vector<std::uint32_t> currRing;
        currRing.reserve(rimCount);
        for (std::size_t k = 0; k < rimCount; ++k)
        {
            const std::uint32_t vid = mesh.VertexCount();
            mesh.Positions.push_back(center + branchRadials[k] * rad);
            mesh.UVs.emplace_back(static_cast<float>(k) / static_cast<float>(rimCount), 1.0f + vt);
            currRing.push_back(vid);
        }
        for (std::size_t k = 0; k < rimCount; ++k)
        {
            const std::size_t kNext = (k + 1u) % rimCount;
            const std::uint32_t a = prevRing[k];
            const std::uint32_t b = prevRing[kNext];
            const std::uint32_t c = currRing[k];
            const std::uint32_t d = currRing[kNext];
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(c);
        }
        prevRing = std::move(currRing);
    }

    RecomputeVertexNormals(mesh);
    result.MinOutwardAlignment = minAlign;
    AuditMeshTopology(mesh, result.NonManifoldEdgeCount, result.InconsistentWindingEdgeCount);
    return result;
}

// ---------------------------------------------------------------------------
// 5. Procedural Bark Sculpting
// ---------------------------------------------------------------------------

void BarkSculptParams::Sanitize()
{
    BaseRadius = SanitizeFloat(BaseRadius, 0.45f, 0.1f, 5.0f);
    Height = SanitizeFloat(Height, 3.5f, 0.5f, 20.0f);
    ButtressCount = std::clamp(ButtressCount, 0u, 16u);
    ButtressAmplitude = SanitizeFloat(ButtressAmplitude, 0.28f, 0.0f, 1.5f);
    ButtressHeight = SanitizeFloat(ButtressHeight, 1.1f, 0.1f, 10.0f);
    ButtressSharpness = SanitizeFloat(ButtressSharpness, 2.2f, 0.5f, 8.0f);
    RibCount = std::clamp(RibCount, 1u, 64u);
    RibAmplitude = SanitizeFloat(RibAmplitude, 0.045f, 0.0f, 0.4f);
    RibTwist = SanitizeFloat(RibTwist, 0.35f, -3.0f, 3.0f);
    FurrowDepth = SanitizeFloat(FurrowDepth, 0.03f, 0.0f, 0.3f);
    StripWidth = std::clamp(StripWidth, 8u, 512u);
    StripHeight = std::clamp(StripHeight, 8u, 512u);
}

BarkProfile CreateBarkProfile(const BarkSculptParams& rawParams)
{
    BarkProfile profile;
    profile.Params = rawParams;
    profile.Params.Sanitize();

    std::uint32_t rng = (profile.Params.Seed == 0u) ? 0xA3C59AC3u : profile.Params.Seed;

    profile.Buttresses.reserve(profile.Params.ButtressCount);
    for (std::uint32_t i = 0u; i < profile.Params.ButtressCount; ++i)
    {
        const float evenAngle = (static_cast<float>(i) / static_cast<float>(std::max(1u, profile.Params.ButtressCount))) * kTwoPi;
        const float jitter = (NextUnitFloat(rng) - 0.5f) * (kTwoPi * 0.12f / static_cast<float>(std::max(1u, profile.Params.ButtressCount)));
        RootButtressAnchor anchor;
        anchor.Angle = evenAngle + jitter;
        anchor.AngularWidth = 0.28f + 0.16f * NextUnitFloat(rng);
        anchor.Amplitude = profile.Params.ButtressAmplitude * (0.75f + 0.5f * NextUnitFloat(rng));
        anchor.DecayHeight = profile.Params.ButtressHeight * (0.8f + 0.4f * NextUnitFloat(rng));
        profile.Buttresses.push_back(anchor);
    }

    // Anchor 3 harmonious rib bands with integer frequencies so r(theta, y) is strictly 2*pi periodic.
    const std::uint32_t baseFreq = std::max(1u, profile.Params.RibCount);
    const std::uint32_t layerCount = 3u;
    profile.Ribs.reserve(layerCount);
    for (std::uint32_t l = 0u; l < layerCount; ++l)
    {
        BarkRibAnchor rib;
        rib.Angle = NextUnitFloat(rng) * kTwoPi;
        rib.Frequency = static_cast<float>(baseFreq * (l + 1u));
        rib.Amplitude = profile.Params.RibAmplitude / static_cast<float>(1u << l);
        rib.Twist = profile.Params.RibTwist * (1.0f + 0.25f * static_cast<float>(l));
        rib.PhaseOffset = NextUnitFloat(rng) * kTwoPi;
        profile.Ribs.push_back(rib);
    }

    return profile;
}

float EvaluateBarkRadius(const BarkProfile& profile, float theta, float y)
{
    const float offset = EvaluateRawBarkHeightOffset(profile, theta, y);
    return std::max(0.05f, profile.Params.BaseRadius + offset);
}

BarkSample EvaluateBarkSample(const BarkProfile& profile, float theta, float y)
{
    const float radius = EvaluateBarkRadius(profile, theta, y);
    const float dTheta = 0.004f;
    const float dY = 0.004f;
    const float rThetaPlus = EvaluateBarkRadius(profile, theta + dTheta, y);
    const float rThetaMinus = EvaluateBarkRadius(profile, theta - dTheta, y);
    const float rYPlus = EvaluateBarkRadius(profile, theta, y + dY);
    const float rYMinus = EvaluateBarkRadius(profile, theta, std::max(0.0f, y - dY));

    const float drDTheta = (rThetaPlus - rThetaMinus) / (2.0f * dTheta);
    const float drDY = (rYPlus - rYMinus) / std::max(kEpsilon, (y + dY) - std::max(0.0f, y - dY));

    const float cosT = std::cos(theta);
    const float sinT = std::sin(theta);
    const Mathematics::Vector3 tangentTheta(drDTheta * cosT - radius * sinT, 0.0f, drDTheta * sinT + radius * cosT);
    const Mathematics::Vector3 tangentY(drDY * cosT, 1.0f, drDY * sinT);

    BarkSample sample;
    sample.Radius = radius;
    sample.Displacement = radius - profile.Params.BaseRadius;
    sample.Normal = Mathematics::Vector3::Cross(tangentY, tangentTheta).NormalizeOr(Mathematics::Vector3(cosT, 0.0f, sinT));
    return sample;
}

BarkStrip BakeBarkStrip(const BarkProfile& profile)
{
    BarkStrip strip;
    strip.Width = profile.Params.StripWidth;
    strip.Height = profile.Params.StripHeight;
    const std::size_t total = static_cast<std::size_t>(strip.Width) * strip.Height;
    strip.Displacements.resize(total, 0.0f);
    strip.Normals.resize(total, Mathematics::Vector3(1.0f, 0.0f, 0.0f));

    for (std::uint32_t row = 0u; row < strip.Height; ++row)
    {
        const float v = (strip.Height > 1u) ? static_cast<float>(row) / static_cast<float>(strip.Height - 1u) : 0.0f;
        const float y = v * profile.Params.Height;
        for (std::uint32_t col = 0u; col < strip.Width; ++col)
        {
            const float u = static_cast<float>(col) / static_cast<float>(strip.Width);
            const float theta = u * kTwoPi;
            const BarkSample sample = EvaluateBarkSample(profile, theta, y);
            const std::size_t idx = static_cast<std::size_t>(row) * strip.Width + col;
            strip.Displacements[idx] = sample.Displacement;
            strip.Normals[idx] = sample.Normal;
        }
    }

    return strip;
}

BotanicalMesh BuildSculptedBarkMesh(const BarkProfile& profile,
                                    std::uint32_t radialSegments,
                                    std::uint32_t heightSegments)
{
    radialSegments = std::clamp(radialSegments, 8u, 128u);
    heightSegments = std::clamp(heightSegments, 4u, 96u);

    BotanicalMesh mesh;
    for (std::uint32_t v = 0u; v <= heightSegments; ++v)
    {
        const float vt = static_cast<float>(v) / static_cast<float>(heightSegments);
        const float y = vt * profile.Params.Height;
        for (std::uint32_t u = 0u; u < radialSegments; ++u)
        {
            const float ut = static_cast<float>(u) / static_cast<float>(radialSegments);
            const float theta = ut * kTwoPi;
            const BarkSample sample = EvaluateBarkSample(profile, theta, y);
            mesh.Positions.emplace_back(sample.Radius * std::cos(theta), y, sample.Radius * std::sin(theta));
            mesh.Normals.push_back(sample.Normal);
            mesh.UVs.emplace_back(ut, vt);
        }
    }

    for (std::uint32_t v = 0u; v < heightSegments; ++v)
    {
        for (std::uint32_t u = 0u; u < radialSegments; ++u)
        {
            const std::uint32_t uNext = (u + 1u) % radialSegments;
            const std::uint32_t v00 = v * radialSegments + u;
            const std::uint32_t v10 = v * radialSegments + uNext;
            const std::uint32_t v01 = (v + 1u) * radialSegments + u;
            const std::uint32_t v11 = (v + 1u) * radialSegments + uNext;
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v01);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v10);
        }
    }

    return mesh;
}

// ---------------------------------------------------------------------------
// 6. Differential Growth Meshes
// ---------------------------------------------------------------------------

void DifferentialGrowthParams::Sanitize()
{
    Iterations = std::clamp(Iterations, 1u, 256u);
    TimeStep = SanitizeFloat(TimeStep, 0.08f, 0.005f, 0.4f);
    GrowthRate = SanitizeFloat(GrowthRate, 0.05f, 0.0f, 0.25f);
    EdgeBias = SanitizeFloat(EdgeBias, 1.6f, 0.25f, 5.0f);
    SpringStiffness = SanitizeFloat(SpringStiffness, 0.65f, 0.05f, 4.0f);
    RepulsionRadius = SanitizeFloat(RepulsionRadius, 0.24f, 0.02f, 2.0f);
    RepulsionStrength = SanitizeFloat(RepulsionStrength, 0.18f, 0.0f, 2.0f);
    SmoothingStrength = SanitizeFloat(SmoothingStrength, 0.12f, 0.0f, 1.0f);
    MaxDisplacementPerStep = SanitizeFloat(MaxDisplacementPerStep, 0.05f, 0.002f, 0.5f);
    MaxRestLengthFactor = SanitizeFloat(MaxRestLengthFactor, 3.2f, 1.0f, 8.0f);
}

DifferentialGrowthSheet MakeRadialLeafSheet(std::uint32_t rings,
                                            std::uint32_t sectors,
                                            float radius,
                                            bool pinCenter)
{
    rings = std::clamp(rings, 2u, 16u);
    sectors = std::clamp(sectors, 6u, 48u);
    radius = SanitizeFloat(radius, 1.0f, 0.1f, 10.0f);

    DifferentialGrowthSheet sheet;
    BotanicalMesh& mesh = sheet.Mesh;

    // Center vertex (index 0)
    mesh.Positions.emplace_back(0.0f, 0.0f, 0.0f);
    mesh.UVs.emplace_back(0.5f, 0.5f);
    sheet.PinnedMask.push_back(pinCenter ? 1u : 0u);
    sheet.GrowthWeights.push_back(0.0f);

    for (std::uint32_t r = 1u; r <= rings; ++r)
    {
        const float rt = static_cast<float>(r) / static_cast<float>(rings);
        const float ringRadius = radius * rt;
        for (std::uint32_t s = 0u; s < sectors; ++s)
        {
            const float st = static_cast<float>(s) / static_cast<float>(sectors);
            const float angle = st * kTwoPi;
            // Subtle deterministic initial out-of-plane ripple so non-uniform growth buckles cleanly into ruffles.
            const float ripple = 0.015f * radius * rt * std::sin(angle * 3.0f + static_cast<float>(r) * 0.7f);
            mesh.Positions.emplace_back(ringRadius * std::cos(angle), ripple, ringRadius * std::sin(angle));
            mesh.UVs.emplace_back(0.5f + 0.5f * rt * std::cos(angle), 0.5f + 0.5f * rt * std::sin(angle));
            sheet.PinnedMask.push_back(0u);
            sheet.GrowthWeights.push_back(rt);
        }
    }

    auto ringVid = [sectors](std::uint32_t r, std::uint32_t s) -> std::uint32_t {
        return 1u + (r - 1u) * sectors + (s % sectors);
    };

    for (std::uint32_t s = 0u; s < sectors; ++s)
    {
        mesh.Indices.push_back(0u);
        mesh.Indices.push_back(ringVid(1u, s + 1u));
        mesh.Indices.push_back(ringVid(1u, s));
    }

    for (std::uint32_t r = 1u; r < rings; ++r)
    {
        for (std::uint32_t s = 0u; s < sectors; ++s)
        {
            const std::uint32_t a = ringVid(r, s);
            const std::uint32_t b = ringVid(r, s + 1u);
            const std::uint32_t c = ringVid(r + 1u, s);
            const std::uint32_t d = ringVid(r + 1u, s + 1u);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(d);
            mesh.Indices.push_back(c);
        }
    }

    // Collect unique undirected edges using FlatMap (copy key before InsertOrAssign).
    FlatMap<std::uint64_t, std::uint32_t> edgeLookup;
    edgeLookup.Reserve(mesh.Indices.size());
    for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const std::uint32_t tri[3] = {mesh.Indices[i], mesh.Indices[i + 1], mesh.Indices[i + 2]};
        for (int e = 0; e < 3; ++e)
        {
            const std::uint32_t u = tri[e];
            const std::uint32_t v = tri[(e + 1) % 3];
            if (u == v)
                continue;
            const std::uint64_t key = MakeUndirectedEdgeKey(u, v);
            if (!edgeLookup.Contains(key))
            {
                const std::uint32_t edgeIdx = static_cast<std::uint32_t>(sheet.EdgeA.size());
                edgeLookup.InsertOrAssign(key, edgeIdx);
                sheet.EdgeA.push_back(std::min(u, v));
                sheet.EdgeB.push_back(std::max(u, v));
                const float len = (mesh.Positions[u] - mesh.Positions[v]).Length();
                sheet.InitialRestLengths.push_back(len);
                sheet.EdgeRestLengths.push_back(len);
            }
        }
    }

    RecomputeVertexNormals(mesh);
    sheet.InitialArea = ComputeTotalSurfaceArea(mesh);
    sheet.CurrentArea = sheet.InitialArea;
    return sheet;
}

void StepDifferentialGrowth(DifferentialGrowthSheet& sheet,
                            const DifferentialGrowthParams& rawParams,
                            std::uint32_t iterations)
{
    DifferentialGrowthParams params = rawParams;
    params.Sanitize();

    const std::size_t vertCount = sheet.Mesh.Positions.size();
    const std::size_t edgeCount = sheet.EdgeA.size();
    if (vertCount == 0u || edgeCount == 0u || iterations == 0u)
        return;

    std::vector<Mathematics::Vector3> forces(vertCount);
    std::vector<Mathematics::Vector3> neighborSum(vertCount);
    std::vector<std::uint32_t> neighborCount(vertCount);

    for (std::uint32_t iter = 0u; iter < iterations; ++iter)
    {
        std::fill(forces.begin(), forces.end(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        std::fill(neighborSum.begin(), neighborSum.end(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        std::fill(neighborCount.begin(), neighborCount.end(), 0u);

        // 1. Non-uniform rest-length growth + edge spring relaxation.
        for (std::size_t e = 0; e < edgeCount; ++e)
        {
            const std::uint32_t a = sheet.EdgeA[e];
            const std::uint32_t b = sheet.EdgeB[e];
            const float wa = (a < sheet.GrowthWeights.size()) ? sheet.GrowthWeights[a] : 1.0f;
            const float wb = (b < sheet.GrowthWeights.size()) ? sheet.GrowthWeights[b] : 1.0f;
            const float biasedWeight = std::pow(std::clamp(0.5f * (wa + wb), 0.0f, 1.0f), params.EdgeBias);
            const float maxLen = sheet.InitialRestLengths[e] * params.MaxRestLengthFactor;
            sheet.EdgeRestLengths[e] = std::min(maxLen, sheet.EdgeRestLengths[e] * (1.0f + params.GrowthRate * biasedWeight));

            const Mathematics::Vector3 delta = sheet.Mesh.Positions[b] - sheet.Mesh.Positions[a];
            const float dist = delta.Length();
            if (dist > kEpsilon)
            {
                const Mathematics::Vector3 dir = delta / dist;
                const float stretch = dist - sheet.EdgeRestLengths[e];
                const Mathematics::Vector3 springForce = dir * (params.SpringStiffness * stretch);
                forces[a] = forces[a] + springForce;
                forces[b] = forces[b] - springForce;
            }

            neighborSum[a] = neighborSum[a] + sheet.Mesh.Positions[b];
            neighborSum[b] = neighborSum[b] + sheet.Mesh.Positions[a];
            ++neighborCount[a];
            ++neighborCount[b];
        }

        // 2. Pairwise vertex repulsion within RepulsionRadius.
        const float repRad = params.RepulsionRadius;
        const float repRadSq = repRad * repRad;
        if (params.RepulsionStrength > kEpsilon && repRad > kEpsilon)
        {
            for (std::size_t i = 0; i < vertCount; ++i)
            {
                for (std::size_t j = i + 1; j < vertCount; ++j)
                {
                    const Mathematics::Vector3 diff = sheet.Mesh.Positions[i] - sheet.Mesh.Positions[j];
                    const float distSq = diff.LengthSquared();
                    if (distSq <= kEpsilon || distSq >= repRadSq)
                        continue;
                    const float dist = std::sqrt(distSq);
                    const float falloff = 1.0f - (dist / repRad);
                    const Mathematics::Vector3 push = (diff / dist) * (params.RepulsionStrength * falloff);
                    forces[i] = forces[i] + push;
                    forces[j] = forces[j] - push;
                }
            }
        }

        // 3. Umbrella Laplacian smoothing.
        if (params.SmoothingStrength > kEpsilon)
        {
            for (std::size_t i = 0; i < vertCount; ++i)
            {
                if (neighborCount[i] == 0u)
                    continue;
                const Mathematics::Vector3 centroid = neighborSum[i] / static_cast<float>(neighborCount[i]);
                forces[i] = forces[i] + (centroid - sheet.Mesh.Positions[i]) * params.SmoothingStrength;
            }
        }

        // 4. Integrate with displacement clamp and anchor pinning.
        for (std::size_t i = 0; i < vertCount; ++i)
        {
            if (i < sheet.PinnedMask.size() && sheet.PinnedMask[i] != 0u)
                continue;
            Mathematics::Vector3 step = forces[i] * params.TimeStep;
            const float stepLen = step.Length();
            if (!std::isfinite(stepLen))
                continue;
            if (stepLen > params.MaxDisplacementPerStep)
                step = step * (params.MaxDisplacementPerStep / stepLen);
            sheet.Mesh.Positions[i] = sheet.Mesh.Positions[i] + step;
        }

        ++sheet.CompletedIterations;
    }

    RecomputeVertexNormals(sheet.Mesh);
    sheet.CurrentArea = ComputeTotalSurfaceArea(sheet.Mesh);
}

// ---------------------------------------------------------------------------
// Aggregate Settings & Metrics
// ---------------------------------------------------------------------------

std::string_view BotanicalStageLabel(BotanicalStage stage)
{
    switch (stage)
    {
    case BotanicalStage::GrowthAnimation:    return "Growth Animation";
    case BotanicalStage::MorphRig:           return "Morph Rig";
    case BotanicalStage::TrellisGrowth:      return "Trellis-Guided Growth";
    case BotanicalStage::BranchCollar:       return "Branch Collar Welding";
    case BotanicalStage::BarkSculpt:         return "Procedural Bark Sculpting";
    case BotanicalStage::DifferentialGrowth: return "Differential Growth";
    }
    return "Growth Animation";
}

void BotanicalSettings::Sanitize()
{
    Growth.Sanitize();
    Morph.Sanitize();
    Trellis.Sanitize();
    Collar.Sanitize();
    Bark.Sanitize();
    Differential.Sanitize();
}

BotanicalMetrics EvaluateStageMetrics(const BotanicalSettings& rawSettings)
{
    BotanicalSettings settings = rawSettings;
    settings.Sanitize();

    BotanicalMetrics metrics;
    metrics.Stage = settings.Stage;

    switch (settings.Stage)
    {
    case BotanicalStage::GrowthAnimation:
    {
        const BotanicalMesh mesh = MakeHierarchySampleMesh(8u, 4u);
        std::vector<std::uint32_t> roots = {0u};
        std::vector<std::uint32_t> depths(mesh.VertexCount(), 0u);
        for (std::uint32_t i = 0u; i < mesh.VertexCount(); ++i)
            depths[i] = (mesh.Positions[i].y > 1.2f) ? 1u : 0u;
        const VertexGrowthData data = ComputeVertexBirthTimes(mesh, roots, depths, settings.Growth);
        const std::vector<float> reveal = EvaluateGrowthRevealField(data, settings.Growth.PreviewAge, settings.Growth);
        float avgReveal = 0.0f;
        for (float v : reveal)
            avgReveal += v;
        if (!reveal.empty())
            avgReveal /= static_cast<float>(reveal.size());
        metrics.VertexCount = mesh.VertexCount();
        metrics.TriangleCount = mesh.TriangleCount();
        metrics.PrimaryValue = data.MaxDistance;
        metrics.SecondaryValue = avgReveal;
        metrics.Valid = mesh.IsValid();
        break;
    }
    case BotanicalStage::MorphRig:
    {
        const auto nodes = MakeSampleMorphSkeleton();
        const MorphRig rig = CompilePlantMorphRig(nodes, settings.Morph);
        metrics.VertexCount = static_cast<std::uint32_t>(rig.Bindings.size());
        metrics.TriangleCount = 0u;
        metrics.PrimaryValue = rig.MaxDetachmentDistance;
        metrics.SecondaryValue = settings.Morph.PreviewAge;
        metrics.Valid = rig.IsCausallyValid;
        break;
    }
    case BotanicalStage::TrellisGrowth:
    {
        TrellisGrid trellis;
        trellis.Origin = Mathematics::Vector3(-1.0f, 0.0f, 0.8f);
        const TrellisBranchPath path = GrowBranchTowardTrellis(
            trellis,
            Mathematics::Vector3(0.0f, 0.0f, -0.8f),
            Mathematics::Vector3(0.0f, 1.0f, 0.2f),
            settings.Trellis);
        metrics.VertexCount = static_cast<std::uint32_t>(path.Points.size());
        metrics.TriangleCount = static_cast<std::uint32_t>(path.Points.empty() ? 0u : path.Points.size() - 1u);
        metrics.PrimaryValue = path.InitialDistanceToTrellis;
        metrics.SecondaryValue = path.FinalDistanceToTrellis;
        metrics.Valid = path.FinalDistanceToTrellis <= path.InitialDistanceToTrellis;
        break;
    }
    case BotanicalStage::BranchCollar:
    {
        const CollarWeldResult weld = BuildWeldedBranchCollar(settings.Collar);
        metrics.VertexCount = weld.Mesh.VertexCount();
        metrics.TriangleCount = weld.Mesh.TriangleCount();
        metrics.PrimaryValue = static_cast<float>(weld.NonManifoldEdgeCount + weld.InconsistentWindingEdgeCount);
        metrics.SecondaryValue = weld.MinOutwardAlignment;
        metrics.Valid = (weld.NonManifoldEdgeCount == 0u && weld.InconsistentWindingEdgeCount == 0u);
        break;
    }
    case BotanicalStage::BarkSculpt:
    {
        const BarkProfile profile = CreateBarkProfile(settings.Bark);
        const BotanicalMesh mesh = BuildSculptedBarkMesh(profile, 24u, 16u);
        float maxRadius = 0.0f;
        for (const auto& pos : mesh.Positions)
            maxRadius = std::max(maxRadius, std::sqrt(pos.x * pos.x + pos.z * pos.z));
        metrics.VertexCount = mesh.VertexCount();
        metrics.TriangleCount = mesh.TriangleCount();
        metrics.PrimaryValue = profile.Params.BaseRadius;
        metrics.SecondaryValue = maxRadius;
        metrics.Valid = mesh.IsValid();
        break;
    }
    case BotanicalStage::DifferentialGrowth:
    {
        DifferentialGrowthSheet sheet = MakeRadialLeafSheet(4u, 14u, 1.0f, true);
        StepDifferentialGrowth(sheet, settings.Differential, settings.Differential.Iterations);
        metrics.VertexCount = sheet.Mesh.VertexCount();
        metrics.TriangleCount = sheet.Mesh.TriangleCount();
        metrics.PrimaryValue = sheet.InitialArea;
        metrics.SecondaryValue = sheet.CurrentArea;
        metrics.Valid = std::isfinite(sheet.CurrentArea) && sheet.CurrentArea >= sheet.InitialArea;
        break;
    }
    }

    return metrics;
}

} // namespace GameEngine::BotanicalGrowth
