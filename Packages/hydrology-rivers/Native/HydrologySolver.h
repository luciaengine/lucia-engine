#pragma once

#include <cstdint>
#include <vector>

namespace GameEngine::HydrologyRivers
{

enum class BasinPreset : std::uint8_t
{
    MountainValley = 0,
    TwinLakes = 1,
    AridPlateau = 2
};

enum class LakeClassification : std::uint8_t
{
    DryBasin = 0,
    EndorheicLake = 1,
    SpillingLake = 2
};

struct Heightfield
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    float CellSize = 10.0f;
    std::vector<float> Elevations;

    Heightfield() = default;
    Heightfield(std::uint32_t width, std::uint32_t height, float cellSize = 10.0f, float fillElevation = 0.0f);

    bool IsValid() const;
    std::size_t CellCount() const;
    std::size_t Index(std::uint32_t x, std::uint32_t y) const;
    float& At(std::uint32_t x, std::uint32_t y);
    const float& At(std::uint32_t x, std::uint32_t y) const;
    float SampleBilinear(float gridX, float gridY) const;
    void Sanitize();
};

struct HydrologyParams
{
    float AnnualRunoff = 0.85f;
    float AnnualEvaporation = 1.10f;
    float MinDepressionDepth = 0.05f;
    float FillEpsilon = 1e-4f;

    bool operator==(const HydrologyParams&) const = default;
    void Sanitize();
};

struct DepressionBasin
{
    std::uint32_t BasinId = 0;
    std::uint32_t LowestCell = 0;
    std::uint32_t SpillCell = 0;
    std::int32_t DownstreamBasinId = -1;
    float FloorElevation = 0.0f;
    float SpillElevation = 0.0f;
    float EquilibriumWaterLevel = 0.0f;
    float CatchmentArea = 0.0f;
    float MaxSurfaceArea = 0.0f;
    float EquilibriumSurfaceArea = 0.0f;
    float InflowVolume = 0.0f;
    float MaxEvaporationVolume = 0.0f;
    float EvaporationLoss = 0.0f;
    float SpillOverflow = 0.0f;
    float LakeVolume = 0.0f;
    std::vector<std::uint32_t> Cells;
    LakeClassification Classification = LakeClassification::DryBasin;
};

struct HydrologyResult
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    float CellSize = 10.0f;
    std::vector<float> OriginalElevations;
    std::vector<float> ExactFilledElevations;
    std::vector<float> FilledElevations;
    std::vector<std::int32_t> FlowDirection;
    std::vector<std::uint32_t> TopologicalOrder;
    std::vector<float> AccumulationArea;
    std::vector<float> Discharge;
    std::vector<float> WaterSurface;
    std::vector<std::int32_t> BasinMap;
    std::vector<DepressionBasin> Basins;

    std::uint32_t SpillingLakeCount = 0;
    std::uint32_t EndorheicLakeCount = 0;
    std::uint32_t DryBasinCount = 0;
    float MaxDischarge = 0.0f;
    float TotalRunoffProduced = 0.0f;
    float TotalBorderOutflow = 0.0f;
    float TotalEvaporationLoss = 0.0f;

    bool IsValid() const;
    bool IsCycleFree() const;
    bool RoutesAllCellsToBorder() const;
};

const char* BasinPresetLabel(BasinPreset preset);
const char* LakeClassificationLabel(LakeClassification classification);
Heightfield GenerateBasinPreset(BasinPreset preset,
                                std::uint32_t width = 64,
                                std::uint32_t height = 64,
                                float cellSize = 10.0f);
HydrologyResult SolveHydrology(const Heightfield& terrain, const HydrologyParams& params);

} // namespace GameEngine::HydrologyRivers
