#pragma once

#include "ProcgenCitiesTypes.h"
#include "RoadNetwork.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenCities
{

struct CityBlock
{
    std::uint32_t Id = 0;
    std::vector<Mathematics::Vector2> OuterBoundary; // Raw planar cycle (CCW)
    std::vector<Mathematics::Vector2> InsetBoundary; // Set back by road half-widths (CCW)
    Mathematics::Vector2 Centroid;
    float Area = 0.0f;
    bool ZonedByUser = false;
    ZoneType Zone = ZoneType::Residential;
};

struct BuildingLot
{
    std::uint32_t Id = 0;
    std::uint32_t BlockId = 0;
    ZoneType Zone = ZoneType::Residential;
    OrientedBox2D Footprint;
    Mathematics::Vector2 FrontagePoint;
    float FrontageAngleRadians = 0.0f;
};

struct BlockLotResult
{
    std::vector<CityBlock> Blocks;
    std::vector<BuildingLot> Lots;
};

// Traces planar interior faces from a road graph, insets blocks, assigns zones, and packs non-overlapping lots.
BlockLotResult GenerateBlocksAndLots(
    const RoadGraph& roadGraph,
    const BlockLotParams& params,
    std::uint32_t seed,
    const TerrainQuery& terrain = {});

// Utility to verify no two generated building lots overlap (used by validators and tests).
bool VerifyLotsOverlapFree(const std::vector<BuildingLot>& lots, float tolerance = 0.02f);

} // namespace GameEngine::ProcgenCities
