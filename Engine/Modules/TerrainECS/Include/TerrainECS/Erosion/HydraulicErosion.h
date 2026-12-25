// SPDX-License-Identifier: MIT

#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

#include <span>

namespace GameEngine::TerrainECS::Erosion
{

// Mutable view over a contiguous row-major heightfield grid (index = z * Width + x).
struct HeightfieldView
{
    std::span<float32> Heights;
    uint32 Width = 0;
    uint32 Height = 0;
    float32 CellSpacing = 1.0f;

    bool IsValid() const
    {
        return Width >= 2u && Height >= 2u && CellSpacing > 0.0f &&
               Heights.size() == static_cast<size_t>(Width) * static_cast<size_t>(Height);
    }
};

// Optional diagnostic/mask outputs written by hydraulic erosion.
// Both arrays are resized to Width * Height and zero-filled at the start of simulation.
struct ErosionOutputMaps
{
    // Accumulated water volume passing through each cell for river and moisture masking.
    Vector<float32> FlowAccumulation;
    // Cumulative sediment deposited onto each cell during erosion.
    Vector<float32> SedimentDeposit;
};

// Parameters for particle-droplet hydraulic erosion.
struct HydraulicErosionParams
{
    uint32 Seed = 1337u;
    uint32 DropletCount = 50000u;
    uint32 MaxLifetime = 64u;
    uint32 ErosionRadius = 3u;

    // Direction smoothing in [0, 1]. Higher values make droplets turn more slowly.
    float32 Inertia = 0.05f;
    // Scales sediment carrying capacity proportional to speed * slope * water.
    float32 SedimentCapacityFactor = 2.0f;
    // Floor on effective slope so droplets keep a small carrying capacity on near-flat ground.
    float32 MinSlope = 0.01f;
    // Fraction of excess capacity eroded from the terrain per step in [0, 1].
    float32 ErodeSpeed = 0.05f;
    // Fraction of excess sediment deposited onto the terrain per step in [0, 1].
    float32 DepositSpeed = 0.05f;
    // Fraction of water evaporated per step in [0, 1].
    float32 EvaporateSpeed = 0.02f;
    float32 Gravity = 4.0f;
    float32 InitialWater = 1.0f;
    float32 InitialSpeed = 1.0f;
    // Terminal droplet speed cap to prevent runaway capacity on tall steep slopes.
    // 0 disables the cap.
    float32 MaxSpeed = 4.0f;

    // When true, droplets clamp at grid boundaries and stop on impact rather than leaving the domain.
    bool ClampToBounds = true;
    // When true, sediment still carried when a droplet terminates is deposited back onto the terrain
    // so evaporation never deletes terrain mass.
    bool DepositRemainingSediment = true;
};

// Parameters for iterative thermal (talus angle-of-repose) erosion.
struct ThermalErosionParams
{
    uint32 Iterations = 50u;
    // Maximum stable surface slope angle in degrees before material slips downslope.
    float32 TalusAngleDegrees = 35.0f;
    // Relaxation fraction applied per iteration in (0, 1].
    float32 Strength = 0.5f;
    // Includes diagonal neighbors (scaled by sqrt(2) distance) to prevent diamond grid artifacts.
    bool UseDiagonalNeighbors = true;
};

// Mass-conservation and slope diagnostics returned by erosion passes.
struct ErosionMetrics
{
    float64 TotalMassBefore = 0.0;
    float64 TotalMassAfter = 0.0;
    float64 TotalMassDelta = 0.0;
    float64 TotalMassEroded = 0.0;
    float64 TotalSedimentDeposited = 0.0;
    float32 MaxSlopeBefore = 0.0f;
    float32 MaxSlopeAfter = 0.0f;
    float32 PeakSedimentDeposited = 0.0f;
    uint32 DropletsSimulated = 0;
    uint32 ThermalIterationsRun = 0;
};

// Computes total summed terrain mass (sum of all cell heights) in double precision.
float64 ComputeTotalMass(const HeightfieldView& field);

// Computes maximum adjacent neighbor slope (|deltaH| / distance) across the heightfield.
float32 ComputeMaxSlope(const HeightfieldView& field, bool useDiagonalNeighbors = true);

// Evaluates the bilinear surface gradient (dH/dX, dH/dZ) in height-per-world-unit at grid coordinates.
Mathematics::Vector2 ComputeHeightfieldGradient(const HeightfieldView& field,
                                                float32 gridX,
                                                float32 gridZ);

// Runs deterministic particle-droplet hydraulic erosion with normalized circular brush weights.
ErosionMetrics ApplyHydraulicErosion(HeightfieldView& field,
                                     const HydraulicErosionParams& params,
                                     ErosionOutputMaps* outMaps = nullptr);

// Runs iterative synchronous thermal talus relaxation toward the configured angle of repose.
ErosionMetrics ApplyThermalErosion(HeightfieldView& field,
                                   const ThermalErosionParams& params);

// Runs hydraulic erosion followed by thermal talus relaxation, reporting combined mass/slope metrics.
ErosionMetrics ApplyCombinedErosion(HeightfieldView& field,
                                    const HydraulicErosionParams& hydraulicParams,
                                    const ThermalErosionParams& thermalParams,
                                    ErosionOutputMaps* outMaps = nullptr);

} // namespace GameEngine::TerrainECS::Erosion
