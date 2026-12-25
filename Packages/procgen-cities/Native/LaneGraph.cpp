#include "LaneGraph.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace GameEngine::ProcgenCities
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

TurnKind ClassifyTurn(const Mathematics::Vector2& incomingDir, const Mathematics::Vector2& outgoingDir)
{
    const float d = std::clamp(Dot2(incomingDir, outgoingDir), -1.0f, 1.0f);
    const float c = Cross2(incomingDir, outgoingDir);
    const float angle = std::atan2(c, d);
    if (std::fabs(angle) < kPi * 0.25f)
        return TurnKind::Straight;
    if (std::fabs(angle) > kPi * 0.78f)
        return TurnKind::UTurn;
    return angle > 0.0f ? TurnKind::Left : TurnKind::Right;
}

std::vector<Mathematics::Vector2> SampleQuadraticBezier(
    const Mathematics::Vector2& p0,
    const Mathematics::Vector2& p1,
    const Mathematics::Vector2& p2,
    int samples)
{
    const int count = std::max(2, samples);
    std::vector<Mathematics::Vector2> pts;
    pts.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1);
        const float inv = 1.0f - t;
        pts.push_back(p0 * (inv * inv) + p1 * (2.0f * inv * t) + p2 * (t * t));
    }
    return pts;
}

} // namespace

LaneGraph GenerateLaneGraph(const RoadGraph& roadGraph, const LaneGraphParams& rawParams)
{
    LaneGraphParams params = rawParams;
    params.Sanitize();

    LaneGraph result;
    if (roadGraph.Nodes.empty() || roadGraph.Segments.empty())
        return result;

    std::vector<std::vector<std::uint32_t>> incomingLanes(roadGraph.Nodes.size());
    std::vector<std::vector<std::uint32_t>> outgoingLanes(roadGraph.Nodes.size());

    const float sideSign = params.RightHandTraffic ? 1.0f : -1.0f;

    // 1. Emit directed lanes per road segment.
    for (const RoadSegment& seg : roadGraph.Segments)
    {
        if (seg.StartNode >= roadGraph.Nodes.size() || seg.EndNode >= roadGraph.Nodes.size())
            continue;
        const Mathematics::Vector2 p0 = roadGraph.Nodes[seg.StartNode].Position;
        const Mathematics::Vector2 p1 = roadGraph.Nodes[seg.EndNode].Position;
        const float segLen = Distance2(p0, p1);
        if (segLen < 1e-3f)
            continue;

        const Mathematics::Vector2 forwardDir = (p1 - p0) / segLen;
        const int lanesPerDir = seg.Tier == RoadTier::Highway
            ? params.HighwayLanesPerDirection
            : params.LocalLanesPerDirection;
        const float trim = std::min(params.StopBarOffset, segLen * 0.25f);

        auto addDirectedLane = [&](std::uint32_t fromNode,
                                   std::uint32_t toNode,
                                   const Mathematics::Vector2& fromPos,
                                   const Mathematics::Vector2& toPos,
                                   const Mathematics::Vector2& dir,
                                   bool isForward,
                                   int laneIdx) {
            const Mathematics::Vector2 rightVec = PerpRight(dir) * sideSign;
            const float lateralOffset = (static_cast<float>(laneIdx) + 0.5f) * params.LaneWidth;

            Lane lane;
            lane.Id = static_cast<std::uint32_t>(result.Lanes.size());
            lane.SegmentId = seg.Id;
            lane.FromNode = fromNode;
            lane.ToNode = toNode;
            lane.LaneIndex = laneIdx;
            lane.Tier = seg.Tier;
            lane.ForwardDirection = isForward;
            lane.Width = params.LaneWidth;
            lane.Direction = dir;
            lane.StartPos = fromPos + rightVec * lateralOffset + dir * trim;
            lane.EndPos = toPos + rightVec * lateralOffset - dir * trim;

            incomingLanes[toNode].push_back(lane.Id);
            outgoingLanes[fromNode].push_back(lane.Id);
            result.Lanes.push_back(lane);
        };

        for (int idx = 0; idx < lanesPerDir; ++idx)
        {
            addDirectedLane(seg.StartNode, seg.EndNode, p0, p1, forwardDir, true, idx);
            if (!seg.OneWay)
                addDirectedLane(seg.EndNode, seg.StartNode, p1, p0, forwardDir * -1.0f, false, idx);
        }
    }

    // 2. Emit turn connectors, priority, stop bars, and crosswalk markers at every node.
    for (const RoadNode& node : roadGraph.Nodes)
    {
        const auto& inc = incomingLanes[node.Id];
        const auto& out = outgoingLanes[node.Id];
        if (inc.empty() || out.empty())
            continue;

        bool hasHighway = false;
        for (std::uint32_t laneId : inc)
        {
            if (result.Lanes[laneId].Tier == RoadTier::Highway)
                hasHighway = true;
        }
        const bool isJunction = node.SegmentIds.size() >= 3;

        for (std::uint32_t inId : inc)
        {
            const Lane& inLane = result.Lanes[inId];

            // Lower-priority incoming approaches receive stop-bar markers at junctions.
            if (isJunction && (!hasHighway || inLane.Tier == RoadTier::Local))
            {
                StopBarMarker bar;
                bar.LaneId = inLane.Id;
                bar.NodeId = node.Id;
                bar.Position = inLane.EndPos;
                bar.Normal = inLane.Direction * -1.0f;
                bar.Width = inLane.Width;
                result.StopBars.push_back(bar);
            }

            for (std::uint32_t outId : out)
            {
                const Lane& outLane = result.Lanes[outId];
                if (inLane.SegmentId == outLane.SegmentId && !isJunction)
                    continue;

                const TurnKind kind = ClassifyTurn(inLane.Direction, outLane.Direction);
                if (inLane.SegmentId == outLane.SegmentId && kind == TurnKind::UTurn && node.SegmentIds.size() > 1)
                    continue;

                int priority = 0;
                if (inLane.Tier == RoadTier::Highway && outLane.Tier == RoadTier::Highway)
                    priority = 3;
                else if (inLane.Tier == RoadTier::Highway)
                    priority = 2;
                else if (kind == TurnKind::Straight)
                    priority = 1;

                TurnConnector conn;
                conn.Id = static_cast<std::uint32_t>(result.Connectors.size());
                conn.NodeId = node.Id;
                conn.FromLaneId = inLane.Id;
                conn.ToLaneId = outLane.Id;
                conn.Kind = kind;
                conn.Priority = priority;

                const Mathematics::Vector2 mid = (inLane.EndPos + outLane.StartPos) * 0.5f;
                const Mathematics::Vector2 control = kind == TurnKind::Straight
                    ? mid
                    : node.Position * 0.65f + mid * 0.35f;
                conn.Polyline = SampleQuadraticBezier(
                    inLane.EndPos, control, outLane.StartPos, params.ConnectorCurveSamples);

                result.Connectors.push_back(std::move(conn));
            }
        }

        // Emit crosswalk markers across each incident road arm at 3+ way intersections.
        if (isJunction)
        {
            for (std::uint32_t segId : node.SegmentIds)
            {
                if (segId >= roadGraph.Segments.size())
                    continue;
                const RoadSegment& seg = roadGraph.Segments[segId];
                const std::uint32_t otherNode = seg.StartNode == node.Id ? seg.EndNode : seg.StartNode;
                const Mathematics::Vector2 dirOut = NormalizeOr2(
                    roadGraph.Nodes[otherNode].Position - node.Position,
                    Mathematics::Vector2(1.0f, 0.0f));
                const int lanesPerDir = seg.Tier == RoadTier::Highway
                    ? params.HighwayLanesPerDirection
                    : params.LocalLanesPerDirection;
                const float totalSpan = static_cast<float>(lanesPerDir * (seg.OneWay ? 1 : 2)) * params.LaneWidth;

                CrosswalkMarker marker;
                marker.NodeId = node.Id;
                marker.SegmentId = seg.Id;
                marker.Center = node.Position + dirOut * (params.StopBarOffset * 0.7f);
                marker.Tangent = PerpLeft(dirOut);
                marker.Width = params.CrosswalkWidth;
                marker.Span = totalSpan;
                result.Crosswalks.push_back(marker);
            }
        }
    }

    return result;
}

} // namespace GameEngine::ProcgenCities
