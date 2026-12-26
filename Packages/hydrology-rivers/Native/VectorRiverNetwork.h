#pragma once

#include "HydrologySolver.h"
#include "Mathematics/Vector2.h"

#include <cstdint>
#include <vector>

namespace GameEngine::HydrologyRivers
{

enum class ValleyProfile : std::uint8_t
{
    VShaped = 0,
    UShaped = 1,
    Terraced = 2
};

struct RiverParams
{
    float StreamThresholdArea = 1800.0f;
    float WidthScale = 0.28f;
    float MinWidth = 1.5f;
    float MaxWidth = 28.0f;
    std::uint32_t SmoothIterations = 2;
    std::uint32_t MeanderIterations = 8;
    float MeanderRate = 0.35f;
    float ConfinementHalfWidth = 24.0f;
    float CutoffDistanceRatio = 1.15f;
    float CarveDepth = 6.0f;
    float ValleyWidthMultiplier = 2.6f;
    ValleyProfile Profile = ValleyProfile::VShaped;

    bool operator==(const RiverParams&) const = default;
    void Sanitize();
};

struct RiverVertex
{
    Mathematics::Vector2 Position = Mathematics::Vector2(0.0f, 0.0f);
    float Elevation = 0.0f;
    float Discharge = 0.0f;
    float Width = 1.5f;
    float Curvature = 0.0f;
    float ConfinementOffset = 0.0f;
};

struct RiverPolyline
{
    std::uint32_t Id = 0;
    std::uint32_t StrahlerOrder = 1;
    std::int32_t DownstreamRiverId = -1;
    std::vector<RiverVertex> Vertices;
    std::vector<Mathematics::Vector2> InitialCenterline;
    float Length = 0.0f;
    std::uint32_t CutoffCount = 0;
    float MaxLateralDisplacement = 0.0f;
};

struct RiverNetworkResult
{
    std::vector<RiverPolyline> Rivers;
    std::uint32_t MaxStrahlerOrder = 0;
    std::uint32_t TotalCutoffs = 0;
    float TotalLength = 0.0f;
    float CarvedVolume = 0.0f;
    float MaxWidth = 0.0f;
};

const char* ValleyProfileLabel(ValleyProfile profile);
RiverNetworkResult ExtractVectorRivers(const HydrologyResult& hydrology, const RiverParams& params);
void MigrateRiverMeanders(RiverNetworkResult& network, const RiverParams& params);
Heightfield CarveRiverValleys(const Heightfield& terrain,
                              const RiverNetworkResult& network,
                              const RiverParams& params,
                              float* outCarvedVolume = nullptr);

} // namespace GameEngine::HydrologyRivers
