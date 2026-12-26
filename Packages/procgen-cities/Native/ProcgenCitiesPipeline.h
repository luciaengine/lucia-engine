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

struct CityPreset
{
    const char* Key;
    const char* Label;
    const char* Description;
    CircuitStyle Circuit;
    RoadSurface Surface;
};

inline constexpr std::array kCityPresets{
    CityPreset{"Downtown", "Downtown", "Curved streets and a perimeter race loop", CircuitStyle::Downtown, RoadSurface::Asphalt},
    CityPreset{"HighRise", "High-rise", "Commercial towers and broad avenues", CircuitStyle::Downtown, RoadSurface::Concrete},
    CityPreset{"CityCircuit", "City Circuit", "Close street walls and four city entrances", CircuitStyle::CityCircuit, RoadSurface::Race},
    CityPreset{"Midtown", "Midtown Mile", "Angled boulevards and a sweeping city loop", CircuitStyle::Midtown, RoadSurface::Asphalt},
    CityPreset{"RaceTrack", "Race Track", "Short speedway with a grandstand", CircuitStyle::RaceTrack, RoadSurface::Race},
    CityPreset{"Parkland", "Parkland GP", "Fast straights and offset chicanes", CircuitStyle::RaceTrack, RoadSurface::Race},
    CityPreset{"Airfield", "Airfield GP", "Linked esses on a wide open course", CircuitStyle::RaceTrack, RoadSurface::Concrete},
    CityPreset{"Valley", "Valley Ring", "Three long acceleration zones", CircuitStyle::RaceTrack, RoadSurface::Race},
    CityPreset{"Endurance", "Endurance Park", "Long straights and a technical infield", CircuitStyle::RaceTrack, RoadSurface::Race},
    CityPreset{"Countryside", "Countryside", "Sweeping bends through fenced meadows", CircuitStyle::Countryside, RoadSurface::Worn},
    CityPreset{"Forest", "Forest", "A narrow route beneath evergreens", CircuitStyle::Forest, RoadSurface::Asphalt},
    CityPreset{"Quarry", "Quarry Bend", "Rocky verges around a deep hairpin", CircuitStyle::Forest, RoadSurface::Gravel},
    CityPreset{"Orchard", "Orchard Road", "A short loop through harvest fields", CircuitStyle::Countryside, RoadSurface::Dirt},
    CityPreset{"PineRun", "Pine Run", "Wooded switchbacks and a long return", CircuitStyle::Forest, RoadSurface::Worn},
    CityPreset{"Garden", "Garden", "Low-rise homes and neighborhood parks", CircuitStyle::Downtown, RoadSurface::Pavers},
    CityPreset{"OldTown", "Old Town", "Tight lanes and small residential blocks", CircuitStyle::Downtown, RoadSurface::Pavers},
    CityPreset{"Market", "Market Quarter", "Compact shops on a rotated grid", CircuitStyle::Downtown, RoadSurface::Worn},
    CityPreset{"Civic", "Civic Center", "Office blocks on a formal axis", CircuitStyle::Downtown, RoadSurface::Concrete},
    CityPreset{"WestEnd", "West End", "Large residential blocks and winding roads", CircuitStyle::Downtown, RoadSurface::Asphalt},
    CityPreset{"Greenbelt", "Greenbelt", "A leafy district with extra park space", CircuitStyle::Downtown, RoadSurface::Pavers},
    CityPreset{"DrawnCity", "Drawn City", "Freehand loop with four city entrances", CircuitStyle::Downtown, RoadSurface::Asphalt},
    CityPreset{"EditedCity", "Edited City", "The same loop with a wider east bend", CircuitStyle::Downtown, RoadSurface::Asphalt},
    CityPreset{"DrawnTrack", "Drawn Track", "A long course with two sweeping bends", CircuitStyle::RaceTrack, RoadSurface::Race},
    CityPreset{"RidgePass", "Ridge Pass", "Banked corners, hillside cuts and tunnels", CircuitStyle::RaceTrack, RoadSurface::Race},
};
static_assert(kCityPresets.size() == static_cast<std::size_t>(CityPlan::Count));

CitySettings LoadCityPlan(CityPlan plan);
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
