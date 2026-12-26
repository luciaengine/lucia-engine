#include "BlockLotFiller.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

struct HalfEdge
{
    std::uint32_t From = 0;
    std::uint32_t To = 0;
    std::uint32_t Twin = 0;
    RoadTier Tier = RoadTier::Local;
    float Angle = 0.0f;
};

struct InsetEdgeData
{
    Mathematics::Vector2 Point;
    Mathematics::Vector2 Dir;
    Mathematics::Vector2 Normal;
    float Offset = 0.0f;
};

bool IsConvexPolygonPointInside(const std::vector<Mathematics::Vector2>& poly, const OrientedBox2D& box)
{
    const auto corners = box.GetCorners();
    for (const Mathematics::Vector2& corner : corners)
    {
        if (!PointInPolygon(poly, corner))
            return false;
    }
    return PointInPolygon(poly, box.Center);
}

std::vector<Mathematics::Vector2> InsetPolygonCCW(
    const std::vector<Mathematics::Vector2>& poly,
    const std::vector<float>& edgeOffsets)
{
    const std::size_t n = poly.size();
    if (n < 3 || edgeOffsets.size() != n)
        return {};

    std::vector<InsetEdgeData> edges;
    edges.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const Mathematics::Vector2 a = poly[i];
        const Mathematics::Vector2 b = poly[(i + 1) % n];
        const Mathematics::Vector2 dir = NormalizeOr2(b - a, Mathematics::Vector2(1.0f, 0.0f));
        const Mathematics::Vector2 inward = PerpLeft(dir);
        edges.push_back({a + inward * edgeOffsets[i], dir, inward, edgeOffsets[i]});
    }

    std::vector<Mathematics::Vector2> result;
    result.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const InsetEdgeData& prev = edges[(i + n - 1) % n];
        const InsetEdgeData& curr = edges[i];
        const float denom = Cross2(prev.Dir, curr.Dir);
        if (std::fabs(denom) < 0.08f)
        {
            result.push_back(poly[i] + (prev.Normal + curr.Normal) * (0.5f * curr.Offset));
            continue;
        }
        const float t = Cross2(curr.Point - prev.Point, curr.Dir) / denom;
        Mathematics::Vector2 vertex = prev.Point + prev.Dir * t;

        // Clamp extreme miter spikes on very sharp corners.
        const float maxShift = std::max(prev.Offset, curr.Offset) * 3.0f;
        const Mathematics::Vector2 delta = vertex - poly[i];
        const float shiftLen = Length2(delta);
        if (shiftLen > maxShift && shiftLen > 1e-5f)
            vertex = poly[i] + delta * (maxShift / shiftLen);

        result.push_back(vertex);
    }

    const float origArea = PolygonSignedArea(poly);
    const float insetArea = PolygonSignedArea(result);
    if (insetArea <= 12.0f || insetArea >= origArea * 0.99f)
        return {};
    return result;
}

float ComputeMaxRadius(const RoadGraph& roadGraph)
{
    float maxR = 1.0f;
    for (const RoadNode& node : roadGraph.Nodes)
        maxR = std::max(maxR, Length2(node.Position));
    return maxR;
}

} // namespace

BlockLotResult GenerateBlocksAndLots(
    const RoadGraph& roadGraph,
    const BlockLotParams& rawParams,
    std::uint32_t seed,
    const TerrainQuery& terrain)
{
    BlockLotParams params = rawParams;
    params.Sanitize();

    BlockLotResult output;
    if (roadGraph.Nodes.size() < 3 || roadGraph.Segments.size() < 3)
        return output;

    // Build half-edges and CCW-sorted outgoing lists per node.
    std::vector<HalfEdge> halfEdges;
    halfEdges.reserve(roadGraph.Segments.size() * 2);
    std::vector<std::vector<std::uint32_t>> outgoing(roadGraph.Nodes.size());

    for (const RoadSegment& seg : roadGraph.Segments)
    {
        if (seg.StartNode >= roadGraph.Nodes.size() || seg.EndNode >= roadGraph.Nodes.size())
            continue;
        const Mathematics::Vector2 p0 = roadGraph.Nodes[seg.StartNode].Position;
        const Mathematics::Vector2 p1 = roadGraph.Nodes[seg.EndNode].Position;
        const std::uint32_t h0 = static_cast<std::uint32_t>(halfEdges.size());
        const std::uint32_t h1 = h0 + 1u;

        halfEdges.push_back({seg.StartNode, seg.EndNode, h1, seg.Tier, std::atan2(p1.y - p0.y, p1.x - p0.x)});
        halfEdges.push_back({seg.EndNode, seg.StartNode, h0, seg.Tier, std::atan2(p0.y - p1.y, p0.x - p1.x)});

        outgoing[seg.StartNode].push_back(h0);
        outgoing[seg.EndNode].push_back(h1);
    }

    for (auto& list : outgoing)
    {
        std::sort(list.begin(), list.end(), [&](std::uint32_t a, std::uint32_t b) {
            return halfEdges[a].Angle < halfEdges[b].Angle;
        });
    }

    // Map each half-edge to its position in its origin node's sorted outgoing ring.
    std::vector<std::size_t> indexInOutgoing(halfEdges.size(), 0);
    for (const auto& list : outgoing)
    {
        for (std::size_t i = 0; i < list.size(); ++i)
            indexInOutgoing[list[i]] = i;
    }

    std::vector<bool> visited(halfEdges.size(), false);
    const float worldRadius = ComputeMaxRadius(roadGraph);
    DeterministicRng rng(seed ^ 0x51A7BEEFull);

    std::uint32_t nextLotId = 0;
    for (std::uint32_t start = 0; start < halfEdges.size(); ++start)
    {
        if (visited[start])
            continue;

        std::vector<Mathematics::Vector2> cycle;
        std::vector<float> edgeOffsets;
        std::uint32_t curr = start;
        bool validCycle = false;

        for (std::size_t step = 0; step < halfEdges.size() + 2; ++step)
        {
            if (visited[curr])
                break;
            visited[curr] = true;

            const HalfEdge& he = halfEdges[curr];
            cycle.push_back(roadGraph.Nodes[he.From].Position);
            edgeOffsets.push_back(he.Tier == RoadTier::Highway ? params.HighwayHalfWidth : params.LocalHalfWidth);

            const auto& nextRing = outgoing[he.To];
            if (nextRing.empty())
                break;
            const std::size_t twinIdx = indexInOutgoing[he.Twin];
            const std::size_t nextIdx = (twinIdx + nextRing.size() - 1) % nextRing.size();
            curr = nextRing[nextIdx];
            if (curr == start)
            {
                validCycle = true;
                break;
            }
        }

        if (!validCycle || cycle.size() < 3)
            continue;

        const float signedArea = PolygonSignedArea(cycle);
        if (signedArea <= 16.0f)
            continue;

        std::vector<Mathematics::Vector2> inset = InsetPolygonCCW(cycle, edgeOffsets);
        if (inset.size() < 3)
            continue;

        CityBlock block;
        block.Id = static_cast<std::uint32_t>(output.Blocks.size());
        block.OuterBoundary = std::move(cycle);
        block.InsetBoundary = std::move(inset);
        block.Area = PolygonSignedArea(block.InsetBoundary);
        block.Centroid = PolygonCentroid(block.InsetBoundary);

        const float radialRatio = Length2(block.Centroid) / std::max(1.0f, worldRadius);
        const bool nearWater = terrain && terrain(block.Centroid).Height <= 0.5f;
        if (block.Area < params.ParkAreaThreshold || nearWater || rng.NextFloat01() < 0.12f)
            block.Zone = ZoneType::Park;
        else if (radialRatio <= params.CommercialRadiusRatio)
            block.Zone = ZoneType::Commercial;
        else
            block.Zone = ZoneType::Residential;

        const bool naturalPark = block.Zone == ZoneType::Park;
        for (std::size_t i = 0; i < params.PinCount && !nearWater; ++i)
        {
            const ZonePin& pin = params.Pins[i];
            if (PointInPolygon(block.OuterBoundary, {pin.X, pin.Z}))
            {
                block.Zone = pin.Zone;
                block.ZonedByUser = true;
            }
        }

        // Preserve the original random stream and lot IDs in every other block.
        // A newly buildable park gets its own sequence and reserved ID range.
        if (!naturalPark || block.Zone != ZoneType::Park)
        {
            DeterministicRng parkRng(seed ^ block.Id);
            auto& lotRng = naturalPark ? parkRng : rng;
            std::vector<OrientedBox2D> blockBoxes;
            const std::size_t edgeCount = block.InsetBoundary.size();
            for (std::size_t e = 0; e < edgeCount; ++e)
            {
                const Mathematics::Vector2 p0 = block.InsetBoundary[e];
                const Mathematics::Vector2 p1 = block.InsetBoundary[(e + 1) % edgeCount];
                const Mathematics::Vector2 edgeVec = p1 - p0;
                const float edgeLen = Length2(edgeVec);
                if (edgeLen < params.MinLotWidth + params.SetbackSide * 2.0f)
                    continue;

                const Mathematics::Vector2 tangent = edgeVec / edgeLen;
                const Mathematics::Vector2 inward = PerpLeft(tangent);
                const float frontageAngle = std::atan2(inward.y, inward.x);

                float cursor = params.SetbackSide;
                while (cursor + params.MinLotWidth + params.SetbackSide <= edgeLen)
                {
                    const float remaining = edgeLen - cursor - params.SetbackSide;
                    const float targetW = lotRng.Range(params.MinLotWidth, params.MaxLotWidth);
                    const float lotWidth = std::min(targetW, remaining);
                    if (lotWidth < params.MinLotWidth)
                        break;

                    const float targetD = lotRng.Range(params.MinLotDepth, params.MaxLotDepth);
                    // Try progressively shallower depths if the block tapers behind the edge.
                    bool placed = false;
                    for (float depthScale : {1.0f, 0.8f, 0.65f, 0.5f})
                    {
                        const float lotDepth = std::max(params.MinLotDepth * 0.5f, targetD * depthScale);
                        if (lotDepth < 3.0f)
                            continue;

                        OrientedBox2D box;
                        box.AxisU = tangent;
                        box.AxisV = inward;
                        box.HalfWidth = lotWidth * 0.5f;
                        box.HalfDepth = lotDepth * 0.5f;
                        box.Center = p0 + tangent * (cursor + box.HalfWidth) +
                                     inward * (params.SetbackFront + box.HalfDepth);

                        if (!IsConvexPolygonPointInside(block.InsetBoundary, box))
                            continue;

                        bool overlaps = false;
                        for (const OrientedBox2D& existing : blockBoxes)
                        {
                            if (DoOrientedBoxesOverlap(box, existing, 0.0f))
                            {
                                overlaps = true;
                                break;
                            }
                        }
                        if (overlaps)
                            continue;

                        blockBoxes.push_back(box);
                        BuildingLot lot;
                        lot.Id = naturalPark
                            ? 0x80000000u | (block.Id << 16u) | static_cast<std::uint32_t>(blockBoxes.size() - 1)
                            : nextLotId++;
                        lot.BlockId = block.Id;
                        lot.Zone = block.Zone;
                        lot.Footprint = box;
                        lot.FrontagePoint = p0 + tangent * (cursor + box.HalfWidth);
                        lot.FrontageAngleRadians = frontageAngle;
                        if (block.Zone != ZoneType::Park)
                            output.Lots.push_back(lot);
                        placed = true;
                        break;
                    }

                    cursor += lotWidth + params.SetbackSide * (placed ? 1.0f : 0.75f);
                }
            }
        }

        output.Blocks.push_back(std::move(block));
    }

    return output;
}

bool VerifyLotsOverlapFree(const std::vector<BuildingLot>& lots, float tolerance)
{
    const float tol = std::max(0.0f, tolerance);
    for (std::size_t i = 0; i < lots.size(); ++i)
    {
        for (std::size_t j = i + 1; j < lots.size(); ++j)
        {
            if (DoOrientedBoxesOverlap(lots[i].Footprint, lots[j].Footprint, tol))
                return false;
        }
    }
    return true;
}

} // namespace GameEngine::ProcgenCities
