#include "ProcgenCitiesPipeline.h"

namespace GameEngine::ProcgenCities
{

CityGenerationResult GenerateCityPipeline(
    const CitySettings& rawSettings,
    const TerrainQuery& terrain)
{
    CitySettings settings = rawSettings;
    settings.Sanitize();

    CityGenerationResult result;
    result.Roads = GenerateRoadNetwork(settings.Roads, settings.Seed, terrain);
    result.BlocksAndLots = GenerateBlocksAndLots(result.Roads, settings.Lots, settings.Seed, terrain);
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
