#pragma once

#include "ProcgenCitiesTypes.h"
#include "RoadNetwork.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenCities
{

struct Lane
{
    std::uint32_t Id = 0;
    std::uint32_t SegmentId = 0;
    std::uint32_t FromNode = 0;
    std::uint32_t ToNode = 0;
    int LaneIndex = 0; // 0 = innermost next to centerline
    RoadTier Tier = RoadTier::Local;
    bool ForwardDirection = true;
    float Width = 3.2f;
    Mathematics::Vector2 StartPos;
    Mathematics::Vector2 EndPos;
    Mathematics::Vector2 Direction{1.0f, 0.0f};
};

struct TurnConnector
{
    std::uint32_t Id = 0;
    std::uint32_t NodeId = 0;
    std::uint32_t FromLaneId = 0;
    std::uint32_t ToLaneId = 0;
    TurnKind Kind = TurnKind::Straight;
    int Priority = 0; // Higher value yields right-of-way (highway > local)
    std::vector<Mathematics::Vector2> Polyline;
};

struct StopBarMarker
{
    std::uint32_t LaneId = 0;
    std::uint32_t NodeId = 0;
    Mathematics::Vector2 Position;
    Mathematics::Vector2 Normal;
    float Width = 3.2f;
};

struct CrosswalkMarker
{
    std::uint32_t NodeId = 0;
    std::uint32_t SegmentId = 0;
    Mathematics::Vector2 Center;
    Mathematics::Vector2 Tangent;
    float Width = 2.4f;
    float Span = 6.0f;
};

struct LaneGraph
{
    std::vector<Lane> Lanes;
    std::vector<TurnConnector> Connectors;
    std::vector<StopBarMarker> StopBars;
    std::vector<CrosswalkMarker> Crosswalks;
};

// Derives directed lanes, junction turn connectors, priorities, stop bars, and crosswalk markers from a road graph.
LaneGraph GenerateLaneGraph(const RoadGraph& roadGraph, const LaneGraphParams& params);

} // namespace GameEngine::ProcgenCities
