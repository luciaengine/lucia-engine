#include "ProcgenCitiesPipeline.h"

namespace GameEngine::ProcgenCities
{

CitySettings DowntownSample()
{
    CitySettings settings;
    settings.RaceCircuit = true;
    settings.Roads.WorldRadius = 110.0f;
    settings.Roads.StreetBend = 0.54f;
    settings.Roads.StepSize = 17.0f;
    settings.Roads.HighwaySpacing = 56.0f;
    settings.Roads.LocalSpacing = 28.0f;
    settings.Roads.RadialBlend = 0.4f;
    settings.Roads.SnapRadius = 4.0f;
    settings.Roads.MaxHighwayNodes = 500;
    settings.Roads.MaxLocalNodes = 1200;
    settings.Lots.MinLotWidth = 5.0f;
    settings.Lots.MinLotDepth = 5.0f;
    settings.Lots.MaxLotWidth = 10.0f;
    settings.Lots.MaxLotDepth = 10.0f;
    settings.Buildings.PodiumSetback = 0.3f;
    settings.Buildings.CrownSetback = 0.5f;
    settings.Buildings.BayWidth = 2.4f;
    return settings;
}

CitySettings HighRiseSample()
{
    auto boulevard = DowntownSample();
    boulevard.Roads.StreetBend = 0.2f;
    boulevard.Roads.GridAngleDegrees = 0.0f;
    boulevard.Roads.RadialBlend = 0.08f;
    boulevard.Roads.HighwaySpacing = 70.0f;
    boulevard.Roads.LocalSpacing = 35.0f;
    boulevard.Lots.CommercialRadiusRatio = 0.72f;
    boulevard.Buildings.CommercialMinFloors = 8;
    boulevard.Buildings.CommercialMaxFloors = 20;
    return boulevard;
}

CitySettings GardenSample()
{
    auto garden = DowntownSample();
    garden.Roads.StreetBend = 0.82f;
    garden.Roads.GridAngleDegrees = 32.0f;
    garden.Roads.RadialBlend = 0.68f;
    garden.Roads.LocalSpacing = 32.0f;
    garden.Lots.CommercialRadiusRatio = 0.18f;
    garden.Lots.ParkAreaThreshold = 350.0f;
    garden.Buildings.ResidentialMaxFloors = 3;
    garden.RaceCircuit = false;
    return garden;
}

CitySettings CircuitSample(CircuitStyle style)
{
    auto settings = style == CircuitStyle::CityCircuit ? HighRiseSample() : DowntownSample();
    settings.Circuit = style;
    settings.Seed += static_cast<std::uint32_t>(style);
    switch (style)
    {
    case CircuitStyle::RaceTrack:
        settings.Roads.WorldRadius = 154.0f;
        settings.Lanes.LaneWidth = 3.8f;
        settings.TreeCoverage = 0.18f;
        break;
    case CircuitStyle::CityCircuit:
        settings.TreeCoverage = 0.0f;
        settings.Buildings.CommercialMinFloors = 4;
        settings.Buildings.CommercialMaxFloors = 14;
        break;
    case CircuitStyle::Countryside:
        settings.Roads.WorldRadius = 200.0f;
        settings.Lanes.HighwayLanesPerDirection = 1;
        settings.TreeCoverage = 0.32f;
        break;
    case CircuitStyle::Forest:
        settings.Roads.WorldRadius = 168.0f;
        settings.Lanes.HighwayLanesPerDirection = 1;
        settings.TreeCoverage = 1.0f;
        break;
    case CircuitStyle::Downtown:
        break;
    }
    return settings;
}

namespace
{
void AddStreetFronts(CityGenerationResult& city, const CitySettings& settings)
{
    const auto& lanes = settings.Lanes;
    // Build a second skyline across the race course from the inner city.
    const float setback = std::max(4.5f, lanes.LaneWidth * lanes.HighwayLanesPerDirection) + 9.0f;
    std::size_t sample = 0;
    for (const auto& segment : city.Roads.Segments)
    {
        if (!segment.Circuit || sample++ % 5 != 0)
            continue;
        const auto& node = city.Roads.Nodes[segment.StartNode];
        for (bool inside : {false, true})
        {
            if (inside && sample % 2 == 0)
                continue;
            BuildingLot lot;
            lot.Id = 0x40000000u + static_cast<std::uint32_t>(sample * 2) + (inside ? 1u : 0u);
            lot.Zone = sample % 3 == 0 ? ZoneType::Residential : ZoneType::Commercial;
            const auto outward = node.CircuitRight * (inside ? -1.0f : 1.0f);
            lot.Footprint.AxisV = outward;
            lot.Footprint.AxisU = PerpRight(outward);
            lot.Footprint.HalfWidth = 6.8f;
            lot.Footprint.HalfDepth = 5.0f;
            lot.Footprint.Center = node.Position + outward * setback;
            lot.FrontagePoint = lot.Footprint.Center - outward * 5.0f;
            lot.FrontageAngleRadians = std::atan2(outward.y, outward.x);
            if (inside && std::any_of(city.Roads.Segments.begin(), city.Roads.Segments.end(), [&](const RoadSegment& road) {
                    if (road.Circuit)
                        return false;
                    const auto a = city.Roads.Nodes[road.StartNode].Position;
                    const auto b = city.Roads.Nodes[road.EndNode].Position;
                    const auto direction = NormalizeOr2(b - a, {1, 0});
                    const float along = std::clamp(Dot2(lot.Footprint.Center - a, direction), 0.0f, Length2(b - a));
                    return Distance2(lot.Footprint.Center, a + direction * along) < setback + 2.0f;
                }))
                continue;
            if (std::any_of(city.BlocksAndLots.Lots.begin(), city.BlocksAndLots.Lots.end(),
                            [&](const BuildingLot& other) { return DoOrientedBoxesOverlap(lot.Footprint, other.Footprint); }))
                continue;
            CityBlock block;
            block.Id = static_cast<std::uint32_t>(city.BlocksAndLots.Blocks.size());
            block.Zone = lot.Zone;
            block.Centroid = lot.Footprint.Center;
            block.OuterBoundary = lot.Footprint.GetCorners();
            block.InsetBoundary = block.OuterBoundary;
            block.Area = PolygonSignedArea(block.OuterBoundary);
            for (std::size_t i = 0; i < settings.Lots.PinCount; ++i)
            {
                const auto& pin = settings.Lots.Pins[i];
                if (PointInPolygon(block.OuterBoundary, {pin.X, pin.Z}))
                {
                    block.Zone = pin.Zone;
                    block.ZonedByUser = true;
                }
            }
            lot.Zone = block.Zone;
            lot.BlockId = block.Id;
            city.BlocksAndLots.Blocks.push_back(std::move(block));
            if (lot.Zone != ZoneType::Park)
                city.BlocksAndLots.Lots.push_back(lot);
        }
    }
}
} // namespace

CityGenerationResult GenerateCityPipeline(
    const CitySettings& rawSettings,
    const TerrainQuery& terrain)
{
    CitySettings settings = rawSettings;
    settings.Sanitize();

    CityGenerationResult result;
    if (!settings.TrackOnly() || terrain)
        result.Roads = GenerateRoadNetwork(settings.Roads, settings.Seed, terrain);
    // A wide boulevard must reserve its actual carriageway before packing lots.
    settings.Lots.HighwayHalfWidth = std::max(settings.Lots.HighwayHalfWidth,
        settings.Lanes.LaneWidth * settings.Lanes.HighwayLanesPerDirection - settings.Lots.SetbackFront + 0.5f);
    settings.Lots.LocalHalfWidth = std::max(settings.Lots.LocalHalfWidth,
        settings.Lanes.LaneWidth * settings.Lanes.LocalLanesPerDirection - settings.Lots.SetbackFront + 0.5f);
    result.BlocksAndLots = GenerateBlocksAndLots(result.Roads, settings.Lots, settings.Seed, terrain);
    // The analytical height field guides zoning only. Standalone buildings sit at grade.
    if (!terrain)
    {
        for (auto& node : result.Roads.Nodes)
            node.Elevation = 0.0f;
        if (settings.RaceCircuit)
        {
            AddRaceCircuit(result.Roads, settings.Roads.WorldRadius, settings.Circuit);
            if (settings.Circuit == CircuitStyle::CityCircuit)
                AddStreetFronts(result, settings);
        }
    }
    result.Lanes = GenerateLaneGraph(result.Roads, settings.Lanes);
    result.Buildings = GenerateBuildingsForLots(result.BlocksAndLots.Lots, settings.Buildings, settings.Seed);
    result.QuadGrid = GenerateIrregularQuadGrid(settings.QuadGrid, settings.Seed);
    result.Modular = AssembleModularStructure(settings.Modular, settings.Seed);

    CityMetrics& m = result.Metrics;
    m.RoadNodes = result.Roads.Nodes.size();
    m.RoadSegments = result.Roads.Segments.size();
    m.Intersections = result.Roads.CountIntersections();
    m.Blocks = result.BlocksAndLots.Blocks.size();
    for (const CityBlock& block : result.BlocksAndLots.Blocks)
    {
        if (block.Zone == ZoneType::Commercial)
            ++m.CommercialBlocks;
        else if (block.Zone == ZoneType::Park)
            ++m.ParkBlocks;
        else
            ++m.ResidentialBlocks;
    }
    m.Lots = result.BlocksAndLots.Lots.size();
    m.Lanes = result.Lanes.Lanes.size();
    m.TurnConnectors = result.Lanes.Connectors.size();
    m.StopBars = result.Lanes.StopBars.size();
    m.Crosswalks = result.Lanes.Crosswalks.size();
    m.Buildings = result.Buildings.size();
    for (const GeneratedBuilding& building : result.Buildings)
        m.BuildingTriangles += building.Mesh.TriangleTags.size();
    m.QuadGridVertices = result.QuadGrid.Vertices.size();
    m.QuadGridFaces = result.QuadGrid.Quads.size();
    m.QuadMeanAngleErrorDeg = result.QuadGrid.RelaxedQuality.MeanAngleErrorDegrees;
    m.ModularPieces = result.Modular.Pieces.size();
    m.ModularOccupiedVoxels = result.Modular.OccupiedVoxels.size();

    return result;
}

} // namespace GameEngine::ProcgenCities
