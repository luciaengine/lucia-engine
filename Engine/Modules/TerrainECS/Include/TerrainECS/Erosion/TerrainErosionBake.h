#pragma once

#include "TerrainECS/Erosion/HydraulicErosion.h"
#include "Types/Types.h"

#include <string>

namespace GameEngine::Components
{
struct Terrain;
}

namespace GameEngine::TerrainECS
{

class TerrainService;

struct TerrainErosionApplyResult
{
    bool Applied = false;
    Erosion::ErosionMetrics Metrics{};
    std::string Message;
};

/// Runs deterministic hydraulic + thermal erosion on a planar whole-map terrain's CPU heightfield,
/// optionally blending sediment deposit into Dirt (slot 2) and high flow accumulation into Rock (slot 1),
/// then marks heightfield and splatmap dirty so rendering and physics colliders rebuild.
TerrainErosionApplyResult ApplyErosionToWholeMapTerrain(
    TerrainService& service,
    const Components::Terrain& terrain,
    const Erosion::HydraulicErosionParams& hydraulic,
    const Erosion::ThermalErosionParams& thermal,
    bool paintSplatFromErosion = true);

} // namespace GameEngine::TerrainECS
