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

namespace
{
// Keep the original freehand anchors in meters. The regular editor solver builds the handles.
CitySettings DrawingExample(CityPlan plan)
{
    static const Mathematics::Vector2 city[] = {
        {204.37002563f, -6.000002861f}, {189.30218506f, 62.407730103f},
        {146.60896301f, 117.31854248f}, {83.792198181f, 148.57545471f},
        {11.793624878f, 154.02818298f}, {-60.269760132f, 137.83349609f},
        {-126.20830536f, 104.38031006f}, {-177.08808899f, 55.230514526f},
        {-197.32977295f, -5.9999985695f}, {-177.08808899f, -67.230506897f},
        {-126.20830536f, -116.3802948f}, {-60.269744873f, -149.83349609f},
        {11.793640137f, -166.02819824f}, {83.792198181f, -160.57546997f},
        {146.60894775f, -129.31854248f}, {189.30218506f, -74.407737732f},
    };
    static const Mathematics::Vector2 course[] = {
        {579.69683838f, -82.833106995f}, {526.61981201f, 109.42205811f},
        {405.8480835f, 265.39599609f}, {228.75198364f, 334.34738159f},
        {54.362285614f, 104.16201782f}, {-192.00788879f, 308.48919678f},
        {-386.53921509f, 256.3727417f}, {-526.01037598f, 126.15072632f},
        {-587.01452637f, -60.421676636f}, {-553.16558838f, -227.79675293f},
        {-418.96166992f, -297.89785767f}, {-227.47666931f, -272.13165283f},
        {-53.936721802f, -100.69570923f}, {195.03149414f, -235.05126953f},
        {395.3727417f, -262.88238525f}, {540.49499512f, -229.09619141f},
    };
    const bool district = plan == CityPlan::DrawnCity || plan == CityPlan::EditedCity;
    auto settings = LoadCityPlan(district ? CityPlan::Downtown : CityPlan::Parkland);
    settings.Plan = plan;
    auto& curve = settings.Track;
    curve.ReferenceRadius = settings.Roads.WorldRadius;
    const auto& anchors = district ? city : course;
    curve.Count = std::size(anchors);
    for (std::size_t i = 0; i < curve.Count; ++i)
        curve.Knots[i].Position = anchors[i];
    if (plan == CityPlan::EditedCity)
        curve.Knots[0].Position = {232.87060547f, -12.785855293f};
    SmoothTrack(curve);
    if (plan == CityPlan::RidgePass)
    {
        settings.Terrain = TrackTerrain::Hills;
        settings.BankDegrees = 6.0f;
    }
    return settings;
}
} // namespace

CitySettings LoadCityPlan(CityPlan plan)
{
    if (plan >= CityPlan::Count)
        return DowntownSample();
    if (plan >= CityPlan::DrawnCity)
        return DrawingExample(plan);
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
        roads.WorldRadius = plan == CityPlan::Endurance ? 220.0f : 205.0f;
        settings.Coverage = {plan == CityPlan::Airfield ? 0.04f : 0.38f, 0.06f, 0.12f, 0.36f};
        break;
    case CityPlan::Quarry:
        roads.WorldRadius = 190.0f;
        settings.Coverage = {0.14f, 0.97f, 0.08f, 0.2f};
        break;
    case CityPlan::PineRun:
        roads.WorldRadius = 210.0f;
        settings.Coverage = {0.88f, 0.54f, 0.95f, 0.8f};
        break;
    case CityPlan::Orchard:
        roads.WorldRadius = 170.0f;
        settings.Coverage = {0.61f, 0.08f, 0.55f, 0.85f};
        break;
    case CityPlan::OldTown:
        roads.WorldRadius = 98.0f;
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
    // Circuit plans keep their authored footprint. Grade the loop after laying out the district.
    const TerrainQuery district = settings.RaceCircuit ? TerrainQuery{} : terrain;
    if (!settings.TrackOnly())
        result.Roads = GenerateRoadNetwork(settings.Roads, settings.Seed, district);
    // A wide boulevard must reserve its actual carriageway before packing lots.
    settings.Lots.HighwayHalfWidth = std::max(settings.Lots.HighwayHalfWidth,
        settings.Lanes.LaneWidth * settings.Lanes.HighwayLanesPerDirection - settings.Lots.SetbackFront + 0.5f);
    settings.Lots.LocalHalfWidth = std::max(settings.Lots.LocalHalfWidth,
        settings.Lanes.LaneWidth * settings.Lanes.LocalLanesPerDirection - settings.Lots.SetbackFront + 0.5f);
    result.BlocksAndLots = GenerateBlocksAndLots(result.Roads, settings.Lots, settings.Seed, district);
    if (!district)
    {
        const auto center = terrain && !settings.TrackOnly() ? terrain({0, 0}).Height : 0.0f;
        for (auto& node : result.Roads.Nodes)
            node.Elevation = center;
        if (settings.RaceCircuit)
        {
            AddRaceCircuit(result.Roads, settings, terrain);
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
