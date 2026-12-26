#include "ProcgenCitiesPipeline.h"

namespace GameEngine::ProcgenCities
{

CitySettings DowntownSample()
{
    CitySettings settings;
    settings.RaceCircuit = true;
    settings.Roads.WorldRadius = 110.0f;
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

CityGenerationResult GenerateCityPipeline(
    const CitySettings& rawSettings,
    const TerrainQuery& terrain)
{
    CitySettings settings = rawSettings;
    settings.Sanitize();

    CityGenerationResult result;
    result.Roads = GenerateRoadNetwork(settings.Roads, settings.Seed, terrain);
    result.BlocksAndLots = GenerateBlocksAndLots(result.Roads, settings.Lots, settings.Seed, terrain);
    // The analytical height field guides zoning only. Standalone buildings sit at grade.
    if (!terrain)
    {
        for (auto& node : result.Roads.Nodes)
            node.Elevation = 0.0f;
        if (settings.RaceCircuit)
            AddRaceCircuit(result.Roads, settings.Roads.WorldRadius);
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
