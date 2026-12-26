#include "RoadNetwork.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <utility>

namespace GameEngine::ProcgenCities
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

struct DisjointSet
{
    std::vector<std::uint32_t> Parent;

    explicit DisjointSet(std::size_t count)
        : Parent(count)
    {
        std::iota(Parent.begin(), Parent.end(), 0u);
    }

    std::uint32_t Find(std::uint32_t x)
    {
        while (Parent[x] != x)
        {
            Parent[x] = Parent[Parent[x]];
            x = Parent[x];
        }
        return x;
    }

    void Unite(std::uint32_t a, std::uint32_t b)
    {
        a = Find(a);
        b = Find(b);
        if (a == b)
            return;
        if (a < b)
            Parent[b] = a;
        else
            Parent[a] = b;
    }
};

TerrainSample QueryTerrainSafe(const TerrainQuery& terrain, const Mathematics::Vector2& pos)
{
    TerrainSample sample = terrain ? terrain(pos) : DefaultTerrainQuery(pos);
    if (!std::isfinite(sample.Height))
        sample.Height = 0.0f;
    if (!std::isfinite(sample.Slope) || sample.Slope < 0.0f)
        sample.Slope = 0.0f;
    return sample;
}

bool IsBuildable(const Mathematics::Vector2& pos, const RoadFieldParams& params, const TerrainQuery& terrain)
{
    if (Length2(pos) > params.WorldRadius)
        return false;
    const TerrainSample sample = QueryTerrainSafe(terrain, pos);
    return sample.Height > params.WaterLevel && sample.Slope <= params.MaxSlope;
}

Mathematics::Vector2 AlignDirection(const Mathematics::Vector2& dir, const Mathematics::Vector2& reference)
{
    return Dot2(dir, reference) < 0.0f ? dir * -1.0f : dir;
}

std::uint32_t AddNode(RoadGraph& graph, const Mathematics::Vector2& pos, const TerrainQuery& terrain)
{
    RoadNode node;
    node.Id = static_cast<std::uint32_t>(graph.Nodes.size());
    node.Position = pos;
    node.Elevation = QueryTerrainSafe(terrain, pos).Height;
    graph.Nodes.push_back(std::move(node));
    return static_cast<std::uint32_t>(graph.Nodes.size() - 1);
}

void AddSegment(RoadGraph& graph, std::uint32_t startNode, std::uint32_t endNode, RoadTier tier)
{
    if (startNode == endNode)
        return;
    RoadSegment seg;
    seg.Id = static_cast<std::uint32_t>(graph.Segments.size());
    seg.StartNode = startNode;
    seg.EndNode = endNode;
    seg.Tier = tier;
    seg.OneWay = false;
    graph.Segments.push_back(seg);
}

void RebuildAdjacency(RoadGraph& graph)
{
    for (RoadNode& node : graph.Nodes)
    {
        node.SegmentIds.clear();
        node.IsIntersection = false;
    }
    for (std::size_t i = 0; i < graph.Segments.size(); ++i)
    {
        RoadSegment& seg = graph.Segments[i];
        seg.Id = static_cast<std::uint32_t>(i);
        if (seg.StartNode < graph.Nodes.size() && seg.EndNode < graph.Nodes.size())
        {
            graph.Nodes[seg.StartNode].SegmentIds.push_back(seg.Id);
            graph.Nodes[seg.EndNode].SegmentIds.push_back(seg.Id);
        }
    }
    for (std::size_t i = 0; i < graph.Nodes.size(); ++i)
    {
        graph.Nodes[i].Id = static_cast<std::uint32_t>(i);
        graph.Nodes[i].IsIntersection = graph.Nodes[i].SegmentIds.size() >= 3;
    }
}

void TraceStreamline(
    RoadGraph& graph,
    const Mathematics::Vector2& seedPos,
    const Mathematics::Vector2& initialDir,
    RoadTier tier,
    bool followMajor,
    const RoadFieldParams& params,
    const TerrainQuery& terrain,
    int maxSteps,
    int& nodeBudget)
{
    if (nodeBudget <= 1 || !IsBuildable(seedPos, params, terrain))
        return;

    Mathematics::Vector2 current = seedPos;
    Mathematics::Vector2 prevDir = NormalizeOr2(initialDir, Mathematics::Vector2(1.0f, 0.0f));
    std::uint32_t prevNode = AddNode(graph, current, terrain);
    --nodeBudget;

    for (int step = 0; step < maxSteps && nodeBudget > 0; ++step)
    {
        const TensorFieldSample field1 = EvaluateTensorField(current, params, terrain);
        const Mathematics::Vector2 raw1 = followMajor ? field1.MajorDirection : field1.MinorDirection;
        const Mathematics::Vector2 d1 = AlignDirection(raw1, prevDir);

        const Mathematics::Vector2 mid = current + d1 * (params.StepSize * 0.5f);
        const TensorFieldSample field2 = EvaluateTensorField(mid, params, terrain);
        const Mathematics::Vector2 raw2 = followMajor ? field2.MajorDirection : field2.MinorDirection;
        const Mathematics::Vector2 d2 = AlignDirection(raw2, d1);

        const Mathematics::Vector2 next = current + d2 * params.StepSize;
        if (!IsBuildable(next, params, terrain))
            break;

        const std::uint32_t nextNode = AddNode(graph, next, terrain);
        --nodeBudget;
        AddSegment(graph, prevNode, nextNode, tier);

        current = next;
        prevDir = d2;
        prevNode = nextNode;
    }
}

bool SplitCrossingSegmentsOnce(RoadGraph& graph)
{
    const std::size_t originalCount = graph.Segments.size();
    struct SplitEvent
    {
        float T = 0.0f;
        std::uint32_t NodeId = 0;
    };
    std::vector<std::vector<SplitEvent>> splits(originalCount);
    bool foundAny = false;

    for (std::size_t i = 0; i < originalCount; ++i)
    {
        const RoadSegment& a = graph.Segments[i];
        const Mathematics::Vector2 a0 = graph.Nodes[a.StartNode].Position;
        const Mathematics::Vector2 a1 = graph.Nodes[a.EndNode].Position;

        for (std::size_t j = i + 1; j < originalCount; ++j)
        {
            const RoadSegment& b = graph.Segments[j];
            if (a.StartNode == b.StartNode || a.StartNode == b.EndNode ||
                a.EndNode == b.StartNode || a.EndNode == b.EndNode)
            {
                continue;
            }

            const Mathematics::Vector2 b0 = graph.Nodes[b.StartNode].Position;
            const Mathematics::Vector2 b1 = graph.Nodes[b.EndNode].Position;
            float t = 0.0f;
            float u = 0.0f;
            Mathematics::Vector2 hit;
            if (!SegmentIntersection2(a0, a1, b0, b1, t, u, hit, 1e-4f))
                continue;
            if (t <= 0.02f || t >= 0.98f || u <= 0.02f || u >= 0.98f)
                continue;

            RoadNode interNode;
            interNode.Id = static_cast<std::uint32_t>(graph.Nodes.size());
            interNode.Position = hit;
            interNode.Elevation = (graph.Nodes[a.StartNode].Elevation + graph.Nodes[a.EndNode].Elevation) * 0.5f;
            const std::uint32_t nodeId = interNode.Id;
            graph.Nodes.push_back(std::move(interNode));

            splits[i].push_back({t, nodeId});
            splits[j].push_back({u, nodeId});
            foundAny = true;
        }
    }

    if (!foundAny)
        return false;

    std::vector<RoadSegment> newSegments;
    newSegments.reserve(originalCount + 32);

    for (std::size_t i = 0; i < originalCount; ++i)
    {
        const RoadSegment& seg = graph.Segments[i];
        if (splits[i].empty())
        {
            newSegments.push_back(seg);
            continue;
        }

        auto& events = splits[i];
        std::sort(events.begin(), events.end(), [](const SplitEvent& lhs, const SplitEvent& rhs) {
            return lhs.T < rhs.T;
        });

        std::uint32_t cursor = seg.StartNode;
        for (const SplitEvent& ev : events)
        {
            if (ev.NodeId == cursor)
                continue;
            RoadSegment part;
            part.StartNode = cursor;
            part.EndNode = ev.NodeId;
            part.Tier = seg.Tier;
            part.OneWay = seg.OneWay;
            newSegments.push_back(part);
            cursor = ev.NodeId;
        }
        if (cursor != seg.EndNode)
        {
            RoadSegment tail;
            tail.StartNode = cursor;
            tail.EndNode = seg.EndNode;
            tail.Tier = seg.Tier;
            tail.OneWay = seg.OneWay;
            newSegments.push_back(tail);
        }
    }

    graph.Segments = std::move(newSegments);
    return true;
}

void MergeCloseNodes(RoadGraph& graph, float snapRadius)
{
    const std::size_t n = graph.Nodes.size();
    if (n == 0)
        return;

    const float snapSq = snapRadius * snapRadius;
    DisjointSet dsu(n);

    for (std::size_t i = 0; i < n; ++i)
    {
        for (std::size_t j = i + 1; j < n; ++j)
        {
            if (DistanceSquared2(graph.Nodes[i].Position, graph.Nodes[j].Position) <= snapSq)
                dsu.Unite(static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(j));
        }
    }

    std::vector<Mathematics::Vector2> posSum(n, Mathematics::Vector2(0.0f, 0.0f));
    std::vector<float> elevSum(n, 0.0f);
    std::vector<std::uint32_t> counts(n, 0u);
    std::vector<std::uint32_t> rootToNew(n, std::numeric_limits<std::uint32_t>::max());

    for (std::size_t i = 0; i < n; ++i)
    {
        const std::uint32_t root = dsu.Find(static_cast<std::uint32_t>(i));
        posSum[root] = posSum[root] + graph.Nodes[i].Position;
        elevSum[root] += graph.Nodes[i].Elevation;
        counts[root] += 1u;
    }

    std::vector<RoadNode> mergedNodes;
    mergedNodes.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        if (counts[i] == 0u)
            continue;
        RoadNode node;
        node.Id = static_cast<std::uint32_t>(mergedNodes.size());
        const float inv = 1.0f / static_cast<float>(counts[i]);
        node.Position = posSum[i] * inv;
        node.Elevation = elevSum[i] * inv;
        rootToNew[i] = node.Id;
        mergedNodes.push_back(std::move(node));
    }

    auto remapNode = [&](std::uint32_t oldId) -> std::uint32_t {
        return rootToNew[dsu.Find(oldId)];
    };

    FlatMap<std::uint64_t, std::size_t> edgeMap;
    std::vector<RoadSegment> mergedSegments;
    mergedSegments.reserve(graph.Segments.size());

    for (const RoadSegment& seg : graph.Segments)
    {
        const std::uint32_t u = remapNode(seg.StartNode);
        const std::uint32_t v = remapNode(seg.EndNode);
        if (u == v)
            continue;
        const std::uint32_t lo = std::min(u, v);
        const std::uint32_t hi = std::max(u, v);
        const std::uint64_t key = (static_cast<std::uint64_t>(lo) << 32u) | static_cast<std::uint64_t>(hi);
        if (const std::size_t* existing = edgeMap.Find(key))
        {
            if (seg.Tier == RoadTier::Highway)
                mergedSegments[*existing].Tier = RoadTier::Highway;
            continue;
        }
        RoadSegment out;
        out.Id = static_cast<std::uint32_t>(mergedSegments.size());
        out.StartNode = u;
        out.EndNode = v;
        out.Tier = seg.Tier;
        out.OneWay = seg.OneWay;
        edgeMap.InsertOrAssign(key, mergedSegments.size());
        mergedSegments.push_back(out);
    }

    graph.Nodes = std::move(mergedNodes);
    graph.Segments = std::move(mergedSegments);
}

void PruneIsolatedNodes(RoadGraph& graph)
{
    RebuildAdjacency(graph);
    std::vector<std::uint32_t> remap(graph.Nodes.size(), std::numeric_limits<std::uint32_t>::max());
    std::vector<RoadNode> keptNodes;
    keptNodes.reserve(graph.Nodes.size());
    for (std::size_t i = 0; i < graph.Nodes.size(); ++i)
    {
        if (graph.Nodes[i].SegmentIds.empty())
            continue;
        remap[i] = static_cast<std::uint32_t>(keptNodes.size());
        RoadNode node = std::move(graph.Nodes[i]);
        node.Id = remap[i];
        keptNodes.push_back(std::move(node));
    }
    for (RoadSegment& seg : graph.Segments)
    {
        seg.StartNode = remap[seg.StartNode];
        seg.EndNode = remap[seg.EndNode];
    }
    graph.Nodes = std::move(keptNodes);
    RebuildAdjacency(graph);
}

} // namespace

void RoadGraph::Clear()
{
    Nodes.clear();
    Segments.clear();
}

bool RoadGraph::ValidateConnectivity() const
{
    for (const RoadSegment& seg : Segments)
    {
        if (seg.StartNode >= Nodes.size() || seg.EndNode >= Nodes.size() || seg.StartNode == seg.EndNode)
            return false;
    }
    for (const RoadNode& node : Nodes)
    {
        for (std::uint32_t segId : node.SegmentIds)
        {
            if (segId >= Segments.size())
                return false;
            const RoadSegment& seg = Segments[segId];
            if (seg.StartNode != node.Id && seg.EndNode != node.Id)
                return false;
        }
    }
    return true;
}

std::size_t RoadGraph::CountIntersections() const
{
    std::size_t count = 0;
    for (const RoadNode& node : Nodes)
    {
        if (node.SegmentIds.size() >= 3)
            ++count;
    }
    return count;
}

TerrainSample DefaultTerrainQuery(const Mathematics::Vector2& position)
{
    const float r = Length2(position);
    const float hillWave = std::sin(position.x * 0.018f) * std::cos(position.y * 0.016f) * 1.4f;
    const float basin = 4.0f + hillWave + 0.00025f * r * r;
    const float dhdX = std::cos(position.x * 0.018f) * std::cos(position.y * 0.016f) * 0.0252f + 0.0005f * position.x;
    const float dhdY = -std::sin(position.x * 0.018f) * std::sin(position.y * 0.016f) * 0.0224f + 0.0005f * position.y;
    return TerrainSample{basin, std::sqrt(dhdX * dhdX + dhdY * dhdY)};
}

TensorFieldSample EvaluateTensorField(
    const Mathematics::Vector2& position,
    const RoadFieldParams& params,
    const TerrainQuery& terrain)
{
    const float gridAngle = params.GridAngleDegrees * kDegToRad;
    const float gridCos = std::cos(gridAngle);
    const float gridSin = std::sin(gridAngle);
    const Mathematics::Vector2 gridMajor(gridCos, gridSin);

    // Double-angle representation blends unsigned orientation tensors smoothly without sign flips.
    float tXX = std::cos(2.0f * gridAngle);
    float tXY = std::sin(2.0f * gridAngle);

    const float dist = Length2(position);
    const float radialFalloff = std::exp(-(dist * dist) / (params.WorldRadius * params.WorldRadius * 0.65f));
    const float radialWeight = std::clamp(params.RadialBlend, 0.0f, 1.0f) * radialFalloff;
    if (dist > 1e-3f && radialWeight > 1e-4f)
    {
        const float theta = std::atan2(position.y, position.x);
        const float rXX = std::cos(2.0f * theta);
        const float rXY = std::sin(2.0f * theta);
        tXX = tXX * (1.0f - radialWeight) + rXX * radialWeight;
        tXY = tXY * (1.0f - radialWeight) + rXY * radialWeight;
    }

    const float mag = std::sqrt(tXX * tXX + tXY * tXY);
    Mathematics::Vector2 major = gridMajor;
    if (mag > 1e-5f)
    {
        const float angle = 0.5f * std::atan2(tXY, tXX);
        major = Mathematics::Vector2(std::cos(angle), std::sin(angle));
    }

    const TerrainSample sample = QueryTerrainSafe(terrain, position);
    const float slopePenalty = std::clamp(1.0f - sample.Slope / std::max(0.05f, params.MaxSlope), 0.0f, 1.0f);
    const float radiusFalloff = std::clamp(1.0f - dist / std::max(1.0f, params.WorldRadius), 0.0f, 1.0f);
    const float waterMask = sample.Height > params.WaterLevel ? 1.0f : 0.0f;

    TensorFieldSample out;
    out.MajorDirection = NormalizeOr2(major, gridMajor);
    out.MinorDirection = PerpLeft(out.MajorDirection);
    out.Density = waterMask * slopePenalty * (0.25f + 0.75f * radiusFalloff);
    return out;
}

void SnapAndSplitIntersections(RoadGraph& graph, float snapRadius)
{
    if (graph.Nodes.empty() || graph.Segments.empty())
    {
        RebuildAdjacency(graph);
        return;
    }

    const float clampedSnap = ClampFinite(snapRadius, 0.25f, 40.0f, 4.0f);
    MergeCloseNodes(graph, clampedSnap * 0.45f);
    for (int pass = 0; pass < 3; ++pass)
    {
        if (!SplitCrossingSegmentsOnce(graph))
            break;
    }
    MergeCloseNodes(graph, clampedSnap);
    PruneIsolatedNodes(graph);
}

void AddRaceCircuit(RoadGraph& graph, float worldRadius, CircuitStyle style)
{

    // Join the four outermost streets to a closed course outside the buildable district.
    constexpr std::uint32_t kSamples = 256;
    const auto first = static_cast<std::uint32_t>(graph.Nodes.size());
    const float radius = worldRadius + 40.0f;
    for (std::uint32_t i = 0; i < kSamples; ++i)
    {
        const float angle = 360.0f * kDegToRad * static_cast<float>(i) / kSamples;
        const Mathematics::Vector2 direction(std::cos(angle), std::sin(angle));
        float bend = 0.0f;
        switch (style)
        {
        case CircuitStyle::RaceTrack:
            bend = 0.205f * std::cos(2 * angle) + 0.042f * std::cos(4 * angle) + 0.05f * std::sin(3 * angle);
            break;
        case CircuitStyle::CityCircuit:
            bend = 0.105f * std::cos(4 * angle + 0.6f) + 0.035f * std::sin(2 * angle);
            break;
        case CircuitStyle::Countryside:
            bend = 0.16f * std::sin(2 * angle) + 0.065f * std::cos(4 * angle) + 0.032f * std::sin(5 * angle);
            break;
        case CircuitStyle::Forest:
            bend = 0.14f * std::sin(3 * angle) - 0.065f * std::cos(6 * angle);
            break;
        case CircuitStyle::Downtown:
            bend = 0.10f * std::sin(3 * angle) + 0.06f * std::sin(5 * angle);
            break;
        }
        const auto id = AddNode(graph, direction * (radius * (1.0f + bend)), {});
        graph.Nodes[id].Elevation = 0.0f;
        if (first > 0 && i % (kSamples / 4) == 0)
        {
            std::uint32_t nearest = 0;
            for (std::uint32_t j = 1; j < first; ++j)
            {
                if (Length2(graph.Nodes[j].Position - graph.Nodes[id].Position) <
                    Length2(graph.Nodes[nearest].Position - graph.Nodes[id].Position))
                    nearest = j;
            }
            AddSegment(graph, nearest, id, RoadTier::Highway);
        }
    }

    for (std::uint32_t i = 0; i < kSamples; ++i)
    {
        const auto prev = first + (i + kSamples - 1) % kSamples;
        const auto next = first + (i + 1) % kSamples;
        // A shared cross section keeps both edges watertight through turns and the finish seam.
        graph.Nodes[first + i].CircuitRight = PerpRight(NormalizeOr2(
            graph.Nodes[next].Position - graph.Nodes[prev].Position, {1.0f, 0.0f}));
        AddSegment(graph, first + i, next, RoadTier::Highway);
        graph.Segments.back().Circuit = true;
    }
    RebuildAdjacency(graph);
}

RoadGraph GenerateRoadNetwork(
    const RoadFieldParams& rawParams,
    std::uint32_t seed,
    const TerrainQuery& terrain)
{
    RoadFieldParams params = rawParams;
    params.Sanitize();

    DeterministicRng rng(seed);
    RoadGraph graph;

    const float baseAngle = (params.GridAngleDegrees + rng.Range(-2.5f, 2.5f)) * kDegToRad;
    const Mathematics::Vector2 axisMajor(std::cos(baseAngle), std::sin(baseAngle));
    const Mathematics::Vector2 axisMinor = PerpLeft(axisMajor);

    int highwayBudget = params.MaxHighwayNodes;
    const float halfSpan = params.WorldRadius * 0.86f;
    const int hwLines = std::max(1, static_cast<int>(std::floor(halfSpan / params.HighwaySpacing)));
    const int hwMaxSteps = std::max(4, static_cast<int>(std::ceil(halfSpan * 1.1f / params.StepSize)));

    // Primary arterial streamlines along major tensor field lines.
    for (int i = -hwLines; i <= hwLines && highwayBudget > 2; ++i)
    {
        const Mathematics::Vector2 offset = axisMinor * (static_cast<float>(i) * params.HighwaySpacing);
        TraceStreamline(graph, offset, axisMajor, RoadTier::Highway, true, params, terrain, hwMaxSteps, highwayBudget);
        TraceStreamline(graph, offset, axisMajor * -1.0f, RoadTier::Highway, true, params, terrain, hwMaxSteps, highwayBudget);
    }

    // Cross arterial streamlines along minor tensor field lines.
    for (int i = -hwLines; i <= hwLines && highwayBudget > 2; ++i)
    {
        const Mathematics::Vector2 offset = axisMajor * (static_cast<float>(i) * params.HighwaySpacing);
        TraceStreamline(graph, offset, axisMinor, RoadTier::Highway, false, params, terrain, hwMaxSteps, highwayBudget);
        TraceStreamline(graph, offset, axisMinor * -1.0f, RoadTier::Highway, false, params, terrain, hwMaxSteps, highwayBudget);
    }

    // Local grid streets seeded between arterial corridors.
    int localBudget = params.MaxLocalNodes;
    const float localHalfSpan = params.WorldRadius * 0.78f;
    const int localLines = std::max(0, static_cast<int>(std::floor(localHalfSpan / params.LocalSpacing)));
    const int localMaxSteps = std::max(3, static_cast<int>(std::ceil(localHalfSpan * 0.9f / params.StepSize)));

    for (int i = -localLines; i <= localLines && localBudget > 2; ++i)
    {
        const float distFromCenter = static_cast<float>(std::abs(i)) * params.LocalSpacing;
        if (std::fmod(distFromCenter, params.HighwaySpacing) < params.SnapRadius * 0.6f)
            continue;
        const Mathematics::Vector2 seedA = axisMinor * (static_cast<float>(i) * params.LocalSpacing);
        const TensorFieldSample fieldA = EvaluateTensorField(seedA, params, terrain);
        if (fieldA.Density > 0.15f)
        {
            TraceStreamline(graph, seedA, axisMajor, RoadTier::Local, true, params, terrain, localMaxSteps, localBudget);
            TraceStreamline(graph, seedA, axisMajor * -1.0f, RoadTier::Local, true, params, terrain, localMaxSteps, localBudget);
        }

        const Mathematics::Vector2 seedB = axisMajor * (static_cast<float>(i) * params.LocalSpacing);
        const TensorFieldSample fieldB = EvaluateTensorField(seedB, params, terrain);
        if (fieldB.Density > 0.15f)
        {
            TraceStreamline(graph, seedB, axisMinor, RoadTier::Local, false, params, terrain, localMaxSteps, localBudget);
            TraceStreamline(graph, seedB, axisMinor * -1.0f, RoadTier::Local, false, params, terrain, localMaxSteps, localBudget);
        }
    }

    // Bend whole corridors together before resolving crossings. Keep terrain streamlines
    // on their sampled grades and taper the displacement near the perimeter.
    if (!terrain && params.StreetBend > 0.0f)
    {
        for (auto& node : graph.Nodes)
        {
            const auto local = node.Position / params.WorldRadius;
            const float amplitude = params.StreetBend * params.WorldRadius * 0.105f *
                                    std::max(0.0f, 1.0f - LengthSquared2(local));
            node.Position.x += amplitude * std::sin(5.2f * local.y + 0.4f);
            node.Position.y += amplitude * std::sin(4.4f * local.x - 0.7f);
        }
    }
    SnapAndSplitIntersections(graph, params.SnapRadius);
    return graph;
}

} // namespace GameEngine::ProcgenCities
