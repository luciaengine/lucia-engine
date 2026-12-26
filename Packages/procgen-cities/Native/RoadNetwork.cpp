#include "RoadNetwork.h"

#include "Mathematics/BezierCurve.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <span>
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

namespace
{
using Point = Mathematics::Vector2;

struct Bend
{
    Point Out, In, End;
};

// Each lap starts on the pit straight. The last endpoint also starts the first curve.
std::span<const Bend> CourseBends(CityPlan plan)
{
    static const Bend kParkland[] = {
        {{-140, -160}, {-20, -160}, {100, -160}},
        {{167, -160}, {151, -94}, {218, -94}},
        {{310, -94}, {404, -80}, {404, 45}},
        {{404, 135}, {300, 184}, {224, 142}},
        {{170, 112}, {206, 36}, {128, 36}},
        {{51, 36}, {90, 128}, {12, 128}},
        {{-70, 128}, {-86, 42}, {-185, 42}},
        {{-297, 42}, {-402, 78}, {-402, -49}},
        {{-402, -122}, {-346, -160}, {-260, -160}},
    };
    static const Bend kAirfield[] = {
        {{-75, -238}, {20, -238}, {115, -238}},
        {{239, -238}, {275, -118}, {181, -74}},
        {{117, -44}, {8, -87}, {8, 7}},
        {{8, 97}, {138, 67}, {210, 89}},
        {{329, 125}, {287, 278}, {164, 258}},
        {{92, 246}, {69, 179}, {10, 180}},
        {{-58, 181}, {-62, 246}, {-123, 234}},
        {{-188, 221}, {-164, 130}, {-219, 101}},
        {{-274, 72}, {-340, 91}, {-340, 2}},
        {{-340, -86}, {-236, -48}, {-236, -126}},
        {{-236, -186}, {-226, -238}, {-145, -238}},
    };
    static const Bend kValley[] = {
        {{-114, -225}, {-5, -225}, {104, -225}},
        {{175, -225}, {180, -200}, {203, -128}},
        {{233, -34}, {253, 26}, {283, 120}},
        {{316, 224}, {260, 266}, {155, 240}},
        {{69, 219}, {-61, 195}, {-150, 161}},
        {{-252, 122}, {-208, 8}, {-120, 12}},
        {{-35, 16}, {7, 93}, {76, 45}},
        {{143, -2}, {99, -89}, {20, -89}},
        {{-74, -89}, {-139, -13}, {-219, -13}},
        {{-359, -13}, {-395, -225}, {-223, -225}},
    };
    static const Bend kQuarry[] = {
        {{-120, -150}, {40, -150}, {175, -150}},
        {{349, -150}, {337, 56}, {200, 56}},
        {{100, 56}, {135, -34}, {29, -34}},
        {{-61, -34}, {-19, 153}, {-153, 153}},
        {{-238, 153}, {-364, 37}, {-364, -49}},
        {{-364, -110}, {-311, -150}, {-235, -150}},
    };
    static const Bend kOrchard[] = {
        {{-58, -160}, {80, -160}, {180, -160}},
        {{304, -160}, {300, -25}, {220, 16}},
        {{138, 58}, {118, 184}, {22, 184}},
        {{-74, 184}, {-70, 104}, {-180, 104}},
        {{-336, 104}, {-327, -160}, {-164, -160}},
    };
    static const Bend kPineRun[] = {
        {{-63, -310}, {3, -310}, {112, -310}},
        {{265, -310}, {265, -93}, {121, -93}},
        {{-33, -93}, {-12, 58}, {85, 58}},
        {{187, 58}, {230, 84}, {230, 166}},
        {{230, 294}, {16, 326}, {-62, 219}},
        {{-119, 141}, {-266, 166}, {-266, 37}},
        {{-266, -45}, {-133, -52}, {-133, -127}},
        {{-133, -191}, {-237, -175}, {-237, -240}},
        {{-237, -280}, {-205, -310}, {-155, -310}},
    };
    static const Bend kEndurance[] = {
        {{-160, -204}, {178, -204}, {322, -204}},
        {{489, -204}, {491, -6}, {351, -6}},
        {{264, -6}, {245, -102}, {148, -102}},
        {{13, -102}, {20, 82}, {150, 82}},
        {{246, 82}, {360, 61}, {360, 164}},
        {{360, 270}, {141, 268}, {37, 206}},
        {{-72, 141}, {-164, 257}, {-286, 257}},
        {{-448, 257}, {-481, 60}, {-300, 47}},
        {{-203, 40}, {-120, 62}, {-120, -17}},
        {{-120, -138}, {-430, -33}, {-430, -138}},
        {{-430, -175}, {-404, -204}, {-345, -204}},
    };
    switch (plan)
    {
    case CityPlan::Parkland: return kParkland;
    case CityPlan::Airfield: return kAirfield;
    case CityPlan::Valley: return kValley;
    case CityPlan::Quarry: return kQuarry;
    case CityPlan::Orchard: return kOrchard;
    case CityPlan::PineRun: return kPineRun;
    case CityPlan::Endurance: return kEndurance;
    default: return {};
    }
}

// Duplicate the endpoint only in the length table. The road graph closes the last edge itself.
std::vector<Point> ResampleLoop(std::span<const Point> path, std::size_t count)
{
    if (path.size() < 3 || count == 0)
        return {};
    std::vector<float> distances(path.size() + 1);
    for (std::size_t i = 0; i < path.size(); ++i)
        distances[i + 1] = distances[i] + Distance2(path[i], path[(i + 1) % path.size()]);
    if (!std::isfinite(distances.back()) || distances.back() < 1.0f)
        return {};
    std::vector<Point> points;
    points.reserve(count);
    std::size_t next = 1;
    for (std::size_t i = 0; i < count; ++i)
    {
        const float distance = distances.back() * (static_cast<float>(i) / static_cast<float>(count));
        while (next < path.size() && distances[next] <= distance)
            ++next;
        const float t = (distance - distances[next - 1]) / (distances[next] - distances[next - 1]);
        points.push_back(Mathematics::Lerp(path[next - 1], path[next % path.size()], t));
    }
    return points;
}

TrackSpline SmoothLoop(std::span<const Point> points, float radius)
{
    TrackSpline spline;
    if (points.size() < 4 || points.size() > spline.Knots.size())
        return spline;
    spline.Count = points.size();
    spline.ReferenceRadius = radius;
    for (std::size_t i = 0; i < spline.Count; ++i)
        spline.Knots[i].Position = points[i];
    SmoothTrack(spline);
    return spline;
}

void ScaleSpline(TrackSpline& spline, float scale)
{
    for (std::size_t i = 0; i < spline.Count; ++i)
    {
        auto& knot = spline.Knots[i];
        knot.Position = knot.Position * scale;
        knot.Incoming = knot.Incoming * scale;
        knot.Outgoing = knot.Outgoing * scale;
    }
}

std::vector<Point> CoursePoints(float worldRadius, CircuitStyle style, CityPlan plan)
{
    std::vector<Point> points;
    const auto bends = CourseBends(plan);
    if (!bends.empty())
    {
        std::vector<Point> curve;
        Point start = bends.back().End;
        curve.reserve(96 * bends.size() + 1);
        for (const auto& bend : bends)
        {
            Math::SubdivideCubicBezier(start, bend.Out, bend.In, bend.End, curve, 96);
            curve.pop_back();
            start = bend.End;
        }
        points = ResampleLoop(curve, 448);
        for (auto& point : points)
            point = point * (worldRadius / 140.0f);
        return points;
    }

    constexpr int kSamples = 256;
    const float radius = worldRadius + 40.0f;
    for (int i = 0; i < kSamples; ++i)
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
        case CircuitStyle::Midtown:
            bend = 0.13f * std::cos(2 * angle) + 0.065f * std::sin(4 * angle);
            break;
        case CircuitStyle::Downtown:
            bend = 0.10f * std::sin(3 * angle) + 0.06f * std::sin(5 * angle);
            break;
        }
        points.push_back(direction * (radius * (1.0f + bend)));
    }
    return points;
}
} // namespace

void SmoothTrack(TrackSpline& spline)
{
    if (spline.Count < 4 || spline.Count > spline.Knots.size())
        return;
    spline.AutoTangents = true;
    for (auto& knot : spline.Knots)
        knot.Outgoing = {};
    // Solve the periodic cubic equations for equal second derivatives at the joins.
    // The diagonally dominant system halves its worst residual with each pass.
    for (std::size_t pass = 0; pass < 18; ++pass)
    {
        for (std::size_t i = 0; i < spline.Count; ++i)
        {
            const auto next = (i + 1) % spline.Count;
            const auto prev = (i + spline.Count - 1) % spline.Count;
            const auto tangent = (spline.Knots[next].Position - spline.Knots[prev].Position - spline.Knots[prev].Outgoing -
                                  spline.Knots[next].Outgoing) * 0.25f;
            spline.Knots[i].Incoming = tangent * -1.0f;
            spline.Knots[i].Outgoing = tangent;
        }
    }

    // A point pulled away from its neighbors can pinch a bend. At the start
    // of a cubic the radius is 3|handle|³ / (2|handle × second control|).
    // Lengthen both handles together to keep the direction and anchor fixed.
    // Aim for 22 m/s at 8 m/s² lateral acceleration, limiting overshoot.
    constexpr float targetRadius = 60.0f;
    std::array<float, std::tuple_size_v<decltype(spline.Knots)>> scales{};
    for (std::size_t i = 0; i < spline.Count; ++i)
    {
        const auto& knot = spline.Knots[i];
        const auto& next = spline.Knots[(i + 1) % spline.Count];
        const auto handle = knot.Outgoing;
        const float length = Length2(handle);
        scales[i] = 1.0f;
        if (length < 0.01f)
            continue;
        const auto second = next.Position + next.Incoming - knot.Position;
        const float curvature = 2 * std::abs(Cross2(handle, second)) / (3 * length * length * length);
        scales[i] = std::clamp(std::sqrt(targetRadius * curvature), 1.0f, 1.45f);
    }
    for (std::size_t i = 0; i < spline.Count; ++i)
    {
        auto& knot = spline.Knots[i];
        // Give the longer handle room so the tightest turn does not just shift down the span.
        const float neighbor = std::max(scales[(i + 1) % spline.Count], scales[(i + spline.Count - 1) % spline.Count]);
        const float scale = scales[i] - 0.45f * std::max(0.0f, neighbor - scales[i]);
        knot.Outgoing = knot.Outgoing * scale;
        knot.Incoming = knot.Outgoing * -1.0f;
    }
}

TrackSpline EditableTrack(const CitySettings& settings)
{
    const float radius = settings.Roads.WorldRadius;
    if (settings.Track.Count)
    {
        auto spline = settings.Track;
        if (spline.Count > spline.Knots.size() || !(spline.ReferenceRadius > 0))
            return {};
        ScaleSpline(spline, radius / spline.ReferenceRadius);
        spline.ReferenceRadius = radius;
        return spline;
    }

    const auto bends = CourseBends(settings.Plan);
    if (!bends.empty())
    {
        TrackSpline spline;
        spline.Count = bends.size();
        spline.ReferenceRadius = radius;
        for (std::size_t i = 0; i < bends.size(); ++i)
        {
            const auto& prev = bends[(i + bends.size() - 1) % bends.size()];
            spline.Knots[i] = {prev.End, prev.In - prev.End, bends[i].Out - prev.End};
        }
        ScaleSpline(spline, radius / 140.0f);
        return spline;
    }
    const auto path = CoursePoints(radius, settings.Circuit, settings.Plan);
    // Include each original arterial junction among the editable anchors.
    std::array<Point, 16> anchors;
    for (std::size_t i = 0; i < anchors.size(); ++i)
        anchors[i] = path[i * path.size() / anchors.size()];
    return SmoothLoop(anchors, radius);
}

std::vector<Point> SampleTrack(const TrackSpline& spline, std::size_t count)
{
    if (spline.Count < 4 || spline.Count > spline.Knots.size())
        return {};
    std::vector<Point> path;
    path.reserve(96 * spline.Count + 1);
    for (std::size_t i = 0; i < spline.Count; ++i)
    {
        const auto& a = spline.Knots[i];
        const auto& b = spline.Knots[(i + 1) % spline.Count];
        Math::SubdivideCubicBezier(a.Position, a.Position + a.Outgoing, b.Position + b.Incoming, b.Position, path, 96);
        path.pop_back();
    }
    return ResampleLoop(path, count);
}

TrackSpline FitTrackStroke(const std::vector<Point>& stroke, const CitySettings& settings)
{
    if (stroke.size() < 6)
        return {};
    float length = 0;
    for (std::size_t i = 1; i < stroke.size(); ++i)
        length += Distance2(stroke[i - 1], stroke[i]);
    if (length < 120 || Distance2(stroke.front(), stroke.back()) > length * 0.24f)
        return {};

    // Uniform spacing makes the fit independent of pen speed. Filter across the seam too.
    auto points = ResampleLoop(stroke, 16);
    if (points.empty())
        return {};
    if (PolygonSignedArea(points) < 0)
        std::reverse(points.begin() + 1, points.end());
    for (int pass = 0; pass < 2; ++pass)
    {
        const auto original = points;
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const auto prev = original[(i + points.size() - 1) % points.size()];
            const auto next = original[(i + 1) % points.size()];
            points[i] = original[i] * 0.6f + (prev + next) * 0.2f;
        }
    }

    auto spline = SmoothLoop(points, settings.Roads.WorldRadius);
    if (!settings.TrackOnly())
    {
        // Preserve the sketch proportions while leaving space for the existing district.
        if (!PointInPolygon(points, {0, 0}))
            return spline;
        float nearest = std::numeric_limits<float>::max();
        for (const auto& point : SampleTrack(spline, 256))
            nearest = std::min(nearest, Length2(point));
        const float room = settings.Roads.WorldRadius + 2 * settings.Lanes.HighwayLanesPerDirection *
                           settings.Lanes.LaneWidth + 6.0f;
        if (nearest < room / 4.0f)
            return spline;
        ScaleSpline(spline, std::max(1.0f, room / nearest));
    }
    return spline;
}

bool SplitTrackBend(TrackSpline& spline, std::size_t index, float t)
{
    if (spline.Count < 4 || spline.Count >= spline.Knots.size() || index >= spline.Count ||
        !(t > 0.0f && t < 1.0f))
        return false;
    auto& a = spline.Knots[index];
    auto& b = spline.Knots[(index + 1) % spline.Count];
    // De Casteljau subdivision preserves both sides of the original bend.
    const auto p = a.Position + a.Outgoing;
    const auto q = b.Position + b.Incoming;
    const auto left = Mathematics::Lerp(a.Position, p, t);
    const auto middle = Mathematics::Lerp(p, q, t);
    const auto right = Mathematics::Lerp(q, b.Position, t);
    const auto in = Mathematics::Lerp(left, middle, t);
    const auto out = Mathematics::Lerp(middle, right, t);
    const auto point = Mathematics::Lerp(in, out, t);
    a.Outgoing = left - a.Position;
    b.Incoming = right - b.Position;
    auto begin = spline.Knots.begin();
    std::move_backward(begin + index + 1, begin + spline.Count, begin + spline.Count + 1);
    spline.Knots[index + 1] = {point, in - point, out - point};
    spline.AutoTangents = false;
    ++spline.Count;
    return true;
}

std::string_view CheckTrack(const TrackSpline& spline, const CitySettings& settings)
{
    const auto path = SampleTrack(spline, settings.TrackOnly() ? 448 : 256);
    if (path.empty())
        return "Draw a longer loop and finish near the start.";
    if (PolygonSignedArea(path) <= 0 || (!settings.TrackOnly() && !PointInPolygon(path, {0, 0})))
        return settings.TrackOnly() ? "Draw one loop without crossing the road." :
               "Draw one loop around the city without crossing the road.";
    const float half = std::max(4.5f, settings.Lanes.LaneWidth * settings.Lanes.HighwayLanesPerDirection);
    const float gap = 2 * (half + 2.5f);
    const auto count = path.size();
    std::vector<float> lengths(count + 1);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& point = path[i];
        const auto a = point - path[(i + count - 1) % count];
        const auto b = path[(i + 1) % count] - point;
        const float chord = Length2(a + b);
        if (Length2(b) < 0.4f || chord < 0.4f || Dot2(a, b) <= 0 ||
            2 * std::abs(Cross2(a, b)) * std::max(18.0f, half + 8.0f) > Length2(a) * Length2(b) * chord)
            return "Bend too tight. Spread the points or lengthen the handles.";
        if (!settings.TrackOnly() && Length2(point) < settings.Roads.WorldRadius + half + 2.0f)
            return "Keep the loop outside the district.";
        lengths[i + 1] = lengths[i] + Length2(b);
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        for (std::size_t j = i + 2; j < count; ++j)
        {
            const float arc = lengths[j] - lengths[i];
            if (std::min(arc, lengths.back() - arc) < gap * 1.6f)
                continue;
            const auto edge = path[(j + 1) % count] - path[j];
            const float t = std::clamp(Dot2(path[i] - path[j], edge) / LengthSquared2(edge), 0.0f, 1.0f);
            if (DistanceSquared2(path[i], path[j] + edge * t) < gap * gap)
                return "Roads overlap. Separate the bends and avoid crossings.";
        }
    }
    return {};
}

float RidgeHeight(const Point& p)
{
    const float ridge = (p.x + 185.0f + 32.0f * std::sin(p.y * 0.01f)) / 37.0f;
    return 7.0f * std::sin(p.x * 0.009f) + 4.0f * std::sin(p.y * 0.016f) +
           25.0f * std::exp(-ridge * ridge);
}

namespace
{
// Work in arc order, never array order across the seam. The lower envelope
// of admissible uphill grades cuts through ridges instead of cresting them.
void GradeCircuit(RoadGraph& graph, std::uint32_t first, const CitySettings& settings, const TerrainQuery& terrain)
{
    const auto count = graph.Nodes.size() - first;
    if (count < 4)
        return;
    auto node = [&](std::size_t i) -> RoadNode& { return graph.Nodes[first + i % count]; };
    std::vector<float> grade(count), bank(count), lengths(count), weight(count, 1.0f);
    const float maxSlope = settings.GradePercent / 100;
    const float maxBank = std::tan(settings.BankDegrees * kDegToRad);
    const auto center = first ? graph.Nodes.front().Elevation : 0.0f;
    for (std::size_t i = 0; i < count; ++i)
    {
        auto& current = node(i);
        const auto incoming = current.Position - node(i + count - 1).Position;
        const auto outgoing = node(i + 1).Position - current.Position;
        lengths[i] = Length2(outgoing);
        const float turn = 2 * Cross2(incoming, outgoing) /
            std::max(0.001f, Length2(incoming) * lengths[i] * Length2(incoming + outgoing));
        bank[i] = maxBank * std::clamp(turn * 85.0f, -1.0f, 1.0f);
        const float height = terrain ? QueryTerrainSafe(terrain, current.Position).Height :
            settings.Terrain == TrackTerrain::Hills ? RidgeHeight(current.Position) : 0.0f;
        current.CutDepth = height;
        grade[i] = height;
        if (first)
        {
            // Reserve a level apron at the four feeder intersections.
            const auto quarter = count / 4;
            const auto step = std::min(i % quarter, quarter - i % quarter);
            const float u = Math::Clamp01((step * lengths[i] - 12) / 80);
            weight[i] = u * u * (3 - 2 * u);
            const float limit = maxSlope * std::max(0.0f, Length2(current.Position) - settings.Roads.WorldRadius);
            grade[i] = std::clamp(height, center - limit, center + limit);
        }
    }
    for (std::size_t j = 0; j < 2 * count; ++j)
    {
        const auto i = j % count;
        const auto next = (i + 1) % count;
        grade[next] = std::min(grade[next], grade[i] + maxSlope * lengths[i]);
    }
    for (std::size_t j = 2 * count; j > 0; --j)
    {
        const auto i = (j - 1) % count;
        grade[i] = std::min(grade[i], grade[(i + 1) % count] + maxSlope * lengths[i]);
    }
    // Smooth both the vertical curves and the transitions into banked corners.
    std::vector<float> buffer(count);
    auto smooth = [&](std::vector<float>& values) {
        for (std::size_t i = 0; i < count; ++i)
            buffer[i] = (values[(i + count - 1) % count] + 2 * values[i] + values[(i + 1) % count]) * 0.25f;
        values.swap(buffer);
    };
    for (int pass = 0; pass < 60; ++pass)
    {
        smooth(grade);
        if (pass < 18)
            smooth(bank);
    }
    // A flat intersection can otherwise introduce a steeper climb than the road
    // it joins. Scale each approach pair about its common level, preserving both
    // the apron and the smooth crest between them.
    if (first)
    {
        const auto quarter = count / 4;
        for (std::size_t i = 0; i < count; ++i)
            grade[i] = (grade[i] - center) * weight[i];
        for (std::size_t begin = 0; begin < count; begin += quarter)
        {
            float scale = 1.0f;
            float previous = 0;
            for (std::size_t i = begin; i < begin + quarter; ++i)
            {
                const float slope = (grade[(i + 1) % count] - grade[i]) / std::max(lengths[i], 0.01f);
                scale = std::min(scale, maxSlope / std::max(0.001f, std::abs(slope)));
                // Limit vertical acceleration over the crest at race pace.
                scale = std::min(scale, 0.0015f * lengths[i] / std::max(0.0001f, std::abs(slope - previous)));
                previous = slope;
            }
            for (std::size_t i = begin; i < begin + quarter; ++i)
                grade[i] = center + grade[i] * scale;
        }
    }
    const auto start = graph.Segments.size() - count;
    for (std::size_t i = 0; i < count; ++i)
    {
        auto& current = node(i);
        current.Elevation = grade[i];
        current.CrossSlope = bank[i] * weight[i];
        current.CutDepth -= current.Elevation;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        // Require continuous cover. A lone deep sample is an open cut.
        const float depth = std::max(7.5f, settings.TunnelDepth);
        graph.Segments[start + i].Tunnel = settings.TunnelDepth > 0 && weight[i] == 1 &&
            node(i).CutDepth >= depth && node(i + 1).CutDepth >= depth &&
            (node(i + count - 1).CutDepth >= depth || node(i + 2).CutDepth >= depth);
    }
}
} // namespace

void AddRaceCircuit(RoadGraph& graph, const CitySettings& settings, const TerrainQuery& terrain)
{
    const auto points = settings.Track.Count ? SampleTrack(EditableTrack(settings), settings.TrackOnly() ? 448 : 256) :
                        CoursePoints(settings.Roads.WorldRadius, settings.Circuit, settings.Plan);
    const auto count = static_cast<std::uint32_t>(points.size());
    const auto first = static_cast<std::uint32_t>(graph.Nodes.size());
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto id = AddNode(graph, points[i], {});
        graph.Nodes[id].Elevation = 0.0f;
        if (first > 0 && i % (count / 4) == 0)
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

    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto prev = first + (i + count - 1) % count;
        const auto next = first + (i + 1) % count;
        // A shared cross section keeps both edges watertight through turns and the finish seam.
        graph.Nodes[first + i].CircuitRight = PerpRight(NormalizeOr2(
            graph.Nodes[next].Position - graph.Nodes[prev].Position, {1.0f, 0.0f}));
        AddSegment(graph, first + i, next, RoadTier::Highway);
        graph.Segments.back().Circuit = true;
    }
    if (terrain || settings.Terrain == TrackTerrain::Hills || settings.BankDegrees > 0)
        GradeCircuit(graph, first, settings, terrain);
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
