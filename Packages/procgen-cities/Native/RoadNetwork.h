#pragma once

#include "ProcgenCitiesTypes.h"

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace GameEngine::ProcgenCities
{

struct RoadNode
{
    std::uint32_t Id = 0;
    Mathematics::Vector2 Position;
    float Elevation = 0.0f;
    float CrossSlope = 0.0f; // Rise per meter toward CircuitRight.
    float CutDepth = 0.0f;
    bool IsIntersection = false;
    std::vector<std::uint32_t> SegmentIds;
    Mathematics::Vector2 CircuitRight{0.0f, 0.0f};
};

struct RoadSegment
{
    std::uint32_t Id = 0;
    std::uint32_t StartNode = 0;
    std::uint32_t EndNode = 0;
    RoadTier Tier = RoadTier::Local;
    bool OneWay = false;
    bool Circuit = false;
    bool Tunnel = false;
};

struct RoadGraph
{
    std::vector<RoadNode> Nodes;
    std::vector<RoadSegment> Segments;

    void Clear();
    bool ValidateConnectivity() const;
    std::size_t CountIntersections() const;
};

struct TerrainSample
{
    float Height = 0.0f;
    float Slope = 0.0f; // Rise/run magnitude >= 0
};

using TerrainQuery = std::function<TerrainSample(const Mathematics::Vector2&)>;

struct TensorFieldSample
{
    Mathematics::Vector2 MajorDirection{1.0f, 0.0f};
    Mathematics::Vector2 MinorDirection{0.0f, 1.0f};
    float Density = 1.0f;
};

// Blended grid + radial tensor field guiding highway and local street streamlines.
TensorFieldSample EvaluateTensorField(
    const Mathematics::Vector2& position,
    const RoadFieldParams& params,
    const TerrainQuery& terrain = {});

// Default gentle analytical terrain (flat town basin with mild hills outside radius).
TerrainSample DefaultTerrainQuery(const Mathematics::Vector2& position);

// Grows a snapped, planarized road graph (highways + local grid streets) avoiding water and steep slopes.
RoadGraph GenerateRoadNetwork(
    const RoadFieldParams& params,
    std::uint32_t seed,
    const TerrainQuery& terrain = {});

// Edit in world XZ. The saved spline scales with the course size.
TrackSpline EditableTrack(const CitySettings& settings);
TrackSpline FitTrackStroke(const std::vector<Mathematics::Vector2>& stroke, const CitySettings& settings);
std::vector<Mathematics::Vector2> SampleTrack(const TrackSpline& spline, std::size_t count);
std::string_view CheckTrack(const TrackSpline& spline, const CitySettings& settings);
void SmoothTrack(TrackSpline& spline);
bool SplitTrackBend(TrackSpline& spline, std::size_t index, float t);

float RidgeHeight(const Mathematics::Vector2& position);
void AddRaceCircuit(RoadGraph& graph, const CitySettings& settings, const TerrainQuery& terrain = {});

// Splits crossing segments and snaps/merges close nodes within snapRadius.
void SnapAndSplitIntersections(RoadGraph& graph, float snapRadius);

} // namespace GameEngine::ProcgenCities
