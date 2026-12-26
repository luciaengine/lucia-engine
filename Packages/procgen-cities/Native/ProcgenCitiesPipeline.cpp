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
    boulevard.Plan = CityPlan::HighRise;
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
    garden.Plan = CityPlan::Garden;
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
        settings.Coverage[0] = 0.18f;
        break;
    case CircuitStyle::Midtown:
    case CircuitStyle::CityCircuit:
        settings.Coverage[0] = 0.0f;
        settings.Buildings.CommercialMinFloors = 4;
        settings.Buildings.CommercialMaxFloors = 14;
        break;
    case CircuitStyle::Countryside:
        settings.Roads.WorldRadius = 200.0f;
        settings.Lanes.HighwayLanesPerDirection = 1;
        settings.Coverage[0] = 0.32f;
        break;
    case CircuitStyle::Forest:
        settings.Roads.WorldRadius = 168.0f;
        settings.Lanes.HighwayLanesPerDirection = 1;
        settings.Coverage[0] = 1.0f;
        break;
    case CircuitStyle::Downtown:
        break;
    }
    return settings;
}

CitySettings LoadCityPlan(CityPlan plan)
{
    if (plan >= CityPlan::Count)
        return DowntownSample();
    const auto index = static_cast<std::size_t>(plan);
    const auto& preset = kCityPresets[index];
    auto settings = CircuitSample(preset.Circuit);
    auto& roads = settings.Roads;
    auto& lots = settings.Lots;
    auto& buildings = settings.Buildings;
    if (plan >= CityPlan::Garden)
        settings = GardenSample();
    switch (plan)
    {
    case CityPlan::HighRise:
        settings = HighRiseSample();
        break;
    case CityPlan::Midtown:
        roads.WorldRadius = 135;
        roads.GridAngleDegrees = 38;
        roads.StreetBend = 0.32f;
        lots.CommercialRadiusRatio = 0.48f;
        settings.Coverage = {0.24f, 0.04f, 0.09f, 0.17f};
        break;
    case CityPlan::Parkland:
    case CityPlan::Airfield:
    case CityPlan::Valley:
    case CityPlan::Endurance:
        roads.WorldRadius = plan == CityPlan::Endurance ? 220 : 205;
        settings.Coverage = {plan == CityPlan::Airfield ? 0.04f : 0.38f, 0.06f, 0.12f, 0.36f};
        break;
    case CityPlan::Quarry:
        roads.WorldRadius = 190;
        settings.Coverage = {0.14f, 0.97f, 0.08f, 0.2f};
        break;
    case CityPlan::PineRun:
        roads.WorldRadius = 210;
        settings.Coverage = {0.88f, 0.54f, 0.95f, 0.8f};
        break;
    case CityPlan::Orchard:
        roads.WorldRadius = 170;
        settings.Coverage = {0.61f, 0.08f, 0.55f, 0.85f};
        break;
    case CityPlan::OldTown:
        roads.WorldRadius = 98;
        roads.LocalSpacing = 23;
        roads.HighwaySpacing = 44;
        roads.StreetBend = 0.62f;
        lots.ParkAreaThreshold = 190;
        lots.MinLotWidth = 4;
        lots.MinLotDepth = 4;
        buildings.ResidentialMaxFloors = 4;
        break;
    case CityPlan::Market:
        roads.GridAngleDegrees = 45;
        roads.RadialBlend = 0.1f;
        roads.StreetBend = 0.18f;
        lots.CommercialRadiusRatio = 0.63f;
        roads.LocalSpacing = 36;
        roads.HighwaySpacing = 72;
        lots.ParkAreaThreshold = 230;
        buildings.CommercialMaxFloors = 5;
        buildings.CommercialMinFloors = 2;
        break;
    case CityPlan::Civic:
        settings = HighRiseSample();
        settings.RaceCircuit = false;
        roads.WorldRadius = 125;
        roads.HighwaySpacing = 62;
        roads.StreetBend = 0.03f;
        buildings.CommercialMinFloors = 5;
        buildings.CommercialMaxFloors = 9;
        break;
    case CityPlan::WestEnd:
        roads.WorldRadius = 130;
        roads.RadialBlend = 0.88f;
        roads.LocalSpacing = 40;
        lots.CommercialRadiusRatio = 0.1f;
        lots.ParkAreaThreshold = 390;
        buildings.ResidentialMaxFloors = 2;
        break;
    case CityPlan::Greenbelt:
        roads.WorldRadius = 132;
        roads.GridAngleDegrees = -18;
        roads.StreetBend = 0.46f;
        roads.HighwaySpacing = 65;
        lots.ParkAreaThreshold = 290;
        break;
    default:
        break;
    }
    settings.Plan = plan;
    settings.Seed = plan == CityPlan::WestEnd ? 2144u : 2026u + static_cast<std::uint32_t>(index);
    settings.Surface = preset.Surface;
    settings.Wear = preset.Surface == RoadSurface::Race ? 0.08f :
                    preset.Surface == RoadSurface::Worn ? 0.8f : 0.35f;
    settings.Sanitize();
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
            AddRaceCircuit(result.Roads, settings.Roads.WorldRadius, settings.Circuit, settings.Plan);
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
