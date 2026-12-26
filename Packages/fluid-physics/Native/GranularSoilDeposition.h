#pragma once

#include "Mathematics/Vector3.h"

#include <cstdint>
#include <vector>

namespace GameEngine::FluidPhysics
{

enum class SoilMaterial : std::uint8_t
{
    Air = 0,
    Soil = 1,
    Bedrock = 2,
};

struct SoilDepositionParameters
{
    int Nx = 24;
    int Ny = 24;
    int Nz = 24;
    float VoxelSize = 0.25f;
    float AngleOfReposeDeg = 35.0f;
    int ReposeCheckRadius = 4;
    float ReposeToleranceVoxels = 0.55f;
    bool PreventNeedleSpikes = true;
    int MaxAvalancheSteps = 64;
};

struct SoilColumnCache
{
    int TopSolidY = -1;       // Highest non-air voxel y, or -1 if empty column.
    int LowestAirY = 0;       // Lowest air voxel y, or Ny if completely solid.
    int AirVoxelCount = 0;    // Cached count of air voxels in the column.
};

struct SoilDiagnostics
{
    std::size_t SoilVoxelCount = 0;
    std::size_t BedrockVoxelCount = 0;
    int MaxHeight = -1;
    int NeedleSpikeCount = 0;
    int FloatingSoilCount = 0;
    float EstimatedSlopeDeg = 0.0f;
    bool ColumnCacheValid = true;
};

// Source-anchored angle-of-repose voxel soil deposition solver with local per-column
// air-column caching. Prevents isolated needle spikes and guarantees every deposited
// soil voxel rests on solid support below.
class GranularSoilDeposition
{
public:
    explicit GranularSoilDeposition(const SoilDepositionParameters& params = {});

    void Configure(const SoilDepositionParameters& params);
    const SoilDepositionParameters& GetParameters() const { return m_Params; }

    void Clear(bool keepBedrock = false);
    void SetMaterial(int x, int y, int z, SoilMaterial material);
    SoilMaterial GetMaterial(int x, int y, int z) const;

    // Fills [0, height) across the domain with flat bedrock.
    void FillBedrockFloor(int height);

    // Deposits a single grain anchored at (sourceX, sourceZ). Returns true if placed.
    // Writes the final placed voxel coordinate if outPlaced is provided.
    bool DepositGrain(int sourceX, int sourceZ, int* outX = nullptr, int* outY = nullptr, int* outZ = nullptr);

    // Deposits multiple grains anchored at (sourceX, sourceZ). Returns count actually placed.
    int DepositFromSource(int sourceX, int sourceZ, int count);

    // Removes the top soil voxel in (x, z) if present (leaves bedrock untouched).
    bool ExcavateTopSoil(int x, int z);

    // Relaxes any steep overhangs/needles across the grid via steepest-descent slumping.
    int RelaxAvalanche(int maxIterations = 64);

    // Per-column air-column cache access & verification.
    const SoilColumnCache& GetColumnCache(int x, int z) const;
    int GetTopSolidY(int x, int z) const;
    bool VerifyColumnCache() const;

    // Structural diagnostics.
    int CountNeedleSpikes() const;
    int CountFloatingSoilVoxels() const;
    float EstimateSlopeAngleFromSourceDeg(int sourceX, int sourceZ) const;
    SoilDiagnostics ComputeDiagnostics(int sourceX, int sourceZ) const;

    Mathematics::Vector3 VoxelToWorld(int x, int y, int z) const;

private:
    std::size_t VoxelIndex(int x, int y, int z) const;
    std::size_t ColumnIndex(int x, int z) const;
    bool IsInside(int x, int y, int z) const;
    bool IsInsideXZ(int x, int z) const;

    void UpdateColumnCache(int x, int z);
    void RebuildAllColumnCaches();

    // Evaluates the worst repose violation if a grain were placed at (x, y, z).
    // If violated, outputs the preferred downhill neighbor direction (bestX, bestZ).
    bool FindSteepestReposeViolation(int sourceX, int sourceZ, int x, int z, int candidateY,
                                     int& outNextX, int& outNextZ) const;

    SoilDepositionParameters m_Params{};
    float m_TanRepose = 0.7002f;
    std::vector<SoilMaterial> m_Voxels;
    std::vector<SoilColumnCache> m_ColumnCache;
};

} // namespace GameEngine::FluidPhysics
