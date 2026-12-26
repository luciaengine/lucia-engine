#pragma once

#include "BlockLotFiller.h"
#include "BuildingGrammar.h"
#include "IrregularQuadGrid.h"
#include "LaneGraph.h"
#include "ModularAssembly.h"
#include "ProcgenCitiesTypes.h"
#include "RoadNetwork.h"

#include <vector>

namespace GameEngine::ProcgenCities
{

CitySettings DowntownSample();
CitySettings HighRiseSample();
CitySettings GardenSample();
CitySettings CircuitSample(CircuitStyle style);

struct CityGenerationResult
{
    RoadGraph Roads;
    BlockLotResult BlocksAndLots;
    LaneGraph Lanes;
    std::vector<GeneratedBuilding> Buildings;
    IrregularQuadMesh QuadGrid;
    ModularAssemblyResult Modular;
    CityMetrics Metrics;
};

// Executes the complete clean-room procedural city pipeline and populates summary metrics.
CityGenerationResult GenerateCityPipeline(
    const CitySettings& settings,
    const TerrainQuery& terrain = {});

} // namespace GameEngine::ProcgenCities
