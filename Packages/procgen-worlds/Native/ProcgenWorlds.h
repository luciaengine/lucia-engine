#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace GameEngine::ProcgenWorlds
{

// Clean-room numeric sanitization and deterministic multi-octave noise helpers.
float SanitizeFloat(float value, float fallback = 0.0f);
float SampleFbm2D(float x, float y, std::uint32_t seed, int octaves = 5, float lacunarity = 2.0f, float gain = 0.5f);
float SampleFbm3D(const Mathematics::Vector3& position,
                  std::uint32_t seed,
                  int octaves = 5,
                  float lacunarity = 2.0f,
                  float gain = 0.5f);

// ============================================================================
// 1. World Map Generation (continents, climate fields, biomes, Voronoi, rivers)
// ============================================================================

enum class WorldBiome : std::uint8_t
{
    Ocean = 0,
    Coast = 1,
    Tundra = 2,
    Taiga = 3,
    Temperate = 4,
    Desert = 5,
    Rainforest = 6,
    Alpine = 7
};

std::string_view WorldBiomeLabel(WorldBiome biome);
ColorLinear WorldBiomeColor(WorldBiome biome);

struct WorldMapParams
{
    std::uint32_t Seed = 1337u;
    std::uint32_t Width = 64u;
    std::uint32_t Height = 40u;
    std::uint32_t RegionCount = 12u;
    std::uint32_t RiverCount = 6u;
    int Octaves = 5;
    float NoiseFrequency = 2.4f;
    float RadialFalloff = 0.72f;
    float SeaLevel = 0.44f;
    float MoistureFrequency = 2.8f;

    bool operator==(const WorldMapParams&) const = default;
    void Sanitize();
};

struct VoronoiRegion
{
    std::uint32_t Id = 0u;
    Mathematics::Vector2 Site;
    Mathematics::Vector2 Centroid;
    std::uint32_t CellCount = 0u;
    bool IsLand = false;
    std::vector<std::uint32_t> Neighbors;
};

struct RiverPath
{
    std::vector<Mathematics::Vector2> Points;
    std::uint32_t SourceIndex = 0u;
    std::uint32_t MouthIndex = 0u;
    float PeakElevation = 0.0f;
};

struct WorldMapData
{
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    std::vector<float> Elevation;
    std::vector<float> Moisture;
    std::vector<float> Temperature;
    std::vector<WorldBiome> Biomes;
    std::vector<std::uint32_t> RegionIds;
    std::vector<std::uint32_t> LandRegionIds; // 0 for ocean, Voronoi region Id (1..N) for land.
    std::vector<float> FlowAccumulation;
    std::vector<VoronoiRegion> Regions;
    std::vector<RiverPath> Rivers;

    bool IsValid() const;
    std::uint32_t CellIndex(std::uint32_t x, std::uint32_t y) const { return y * Width + x; }
    float GetOceanFraction() const;
    float GetLandFraction() const;
    std::uint32_t CountBiome(WorldBiome biome) const;
    std::uint32_t CountDistinctBiomes() const;
};

WorldBiome ClassifyWorldBiome(float elevation, float moisture, float temperature, float seaLevel);
WorldMapData GenerateWorldMap(const WorldMapParams& params = {});

// ============================================================================
// 2. Procedural Planets (seamless 3D spherical noise on subdivided icosphere)
// ============================================================================

enum class PlanetBiome : std::uint8_t
{
    Ocean = 0,
    Coast = 1,
    IceCap = 2,
    Tundra = 3,
    Taiga = 4,
    Temperate = 5,
    Desert = 6,
    Rainforest = 7,
    Alpine = 8
};

std::string_view PlanetBiomeLabel(PlanetBiome biome);
ColorLinear PlanetBiomeColor(PlanetBiome biome);

struct PlanetParams
{
    std::uint32_t Seed = 2027u;
    int Subdivisions = 3;
    int Octaves = 5;
    float NoiseFrequency = 2.1f;
    float SeaLevel = 0.48f;
    float PolarIceLatitude = 0.78f;
    float IceTemperatureThreshold = 0.16f;
    bool SolveSeaLevelForOceanFraction = true;
    float TargetOceanFraction = 0.65f;

    bool operator==(const PlanetParams&) const = default;
    void Sanitize();
};

struct PlanetSample
{
    float Elevation = 0.0f;
    float Moisture = 0.0f;
    float Temperature = 0.0f;
    PlanetBiome Biome = PlanetBiome::Ocean;
    bool IsOcean = true;
    bool IsPolarCap = false;
};

struct PlanetTriangle
{
    std::uint32_t A = 0u;
    std::uint32_t B = 0u;
    std::uint32_t C = 0u;
};

struct ProceduralPlanetData
{
    std::vector<Mathematics::Vector3> Directions;
    std::vector<float> Radii;
    std::vector<float> Elevation;
    std::vector<float> Moisture;
    std::vector<float> Temperature;
    std::vector<PlanetBiome> Biomes;
    std::vector<PlanetTriangle> Triangles;
    float ResolvedSeaLevel = 0.48f;
    float OceanFraction = 0.0f;
    float IceCapFraction = 0.0f;
    float MaxSeamDelta = 0.0f;

    bool IsValid() const;
    std::uint32_t CountBiome(PlanetBiome biome) const;
};

PlanetBiome ClassifyPlanetBiome(float elevation,
                                float moisture,
                                float temperature,
                                float absLatitude,
                                float seaLevel,
                                float polarIceLatitude,
                                float iceTemperatureThreshold);
PlanetSample SamplePlanetDirection(const Mathematics::Vector3& direction,
                                   const PlanetParams& params,
                                   float seaLevelOverride = -1.0f);
float MeasurePlanetSeamMaxDelta(const PlanetParams& params, std::uint32_t latitudeSteps = 16u);
ProceduralPlanetData GenerateProceduralPlanet(const PlanetParams& params = {});

// ============================================================================
// 3. Map Border Rendering (Jump Flood Algorithm border SDF)
// ============================================================================

struct BorderSdfParams
{
    float OutlineWidth = 1.5f;
    float FeatherWidth = 0.75f;
    float MaxDistance = 24.0f;
    bool EightConnectedBoundary = false;
    bool IncludeRefinementPass = true;
    bool TreatZeroAsUnclaimed = true;

    bool operator==(const BorderSdfParams&) const = default;
    void Sanitize();
};

struct BorderSeedCoord
{
    std::int32_t X = -1;
    std::int32_t Y = -1;

    bool IsValid() const { return X >= 0 && Y >= 0; }
};

struct BorderSdfField
{
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    std::vector<std::uint8_t> IsBorderSeed;
    std::vector<BorderSeedCoord> NearestSeed;
    std::vector<float> UnsignedDistance;
    std::vector<float> SignedDistance;
    std::uint32_t FloodPasses = 0u;
    std::uint32_t SeedCount = 0u;

    bool IsValid() const;
    std::uint32_t CellIndex(std::uint32_t x, std::uint32_t y) const { return y * Width + x; }
    float SampleSignedDistance(float x, float y) const;
    float EvaluateOutlineAlpha(std::uint32_t x, std::uint32_t y, float outlineWidth, float featherWidth) const;
};

float ComputeBorderOutlineAlpha(float distanceToBorder, float outlineWidth, float featherWidth);
BorderSdfField ComputeBorderSdfJumpFlood(const std::uint32_t* territoryIds,
                                         std::uint32_t width,
                                         std::uint32_t height,
                                         const BorderSdfParams& params = {});
BorderSdfField ComputeBorderSdfBruteForce(const std::uint32_t* territoryIds,
                                          std::uint32_t width,
                                          std::uint32_t height,
                                          const BorderSdfParams& params = {});

// ============================================================================
// 4. Map Label Placement (pole of inaccessibility, curved baseline, overlap fit)
// ============================================================================

struct LabelPlacementParams
{
    float MinBorderMargin = 1.25f;
    float BaseFontScale = 1.0f;
    float MinFontScale = 0.45f;
    float MaxCurvature = 0.22f;
    float LabelAspectRatio = 3.2f;
    float CollisionPadding = 0.75f;
    bool AllowCurvedBaselines = true;
    bool AvoidOverlaps = true;

    bool operator==(const LabelPlacementParams&) const = default;
    void Sanitize();
};

struct MapLabelPlacement
{
    std::uint32_t TerritoryId = 0u;
    Mathematics::Vector2 Center;
    float AngleRadians = 0.0f;
    float Curvature = 0.0f;
    float FontScaleFit = 1.0f;
    float PoleRadius = 0.0f;
    Mathematics::Vector2 BaselineP0;
    Mathematics::Vector2 BaselineP1;
    Mathematics::Vector2 BaselineP2;
    float EstimatedWidth = 0.0f;
    float EstimatedHeight = 0.0f;
    float MinBorderClearance = 0.0f;
    bool Valid = false;
    bool OverlapsOther = false;
};

struct MapLabelLayoutResult
{
    std::vector<MapLabelPlacement> Placements;
    std::uint32_t ValidCount = 0u;
    std::uint32_t OverlapCount = 0u;
    std::uint32_t OverlapsResolved = 0u;
    float MinCenterSeparation = 0.0f;
};

Mathematics::Vector2 EvaluateLabelBaseline(const MapLabelPlacement& placement, float t);
std::vector<Mathematics::Vector2> SampleLabelBaseline(const MapLabelPlacement& placement,
                                                      std::uint32_t sampleCount = 9u);
MapLabelLayoutResult ComputeMapLabelPlacements(const std::uint32_t* territoryIds,
                                               std::uint32_t width,
                                               std::uint32_t height,
                                               const BorderSdfField& sdf,
                                               const LabelPlacementParams& params = {});

// ============================================================================
// Unified Settings & Live Editor Summary Metrics
// ============================================================================

struct ProcgenWorldsSettings
{
    WorldMapParams WorldMap;
    PlanetParams Planet;
    BorderSdfParams BorderSdf;
    LabelPlacementParams Labels;

    bool operator==(const ProcgenWorldsSettings&) const = default;
    void Sanitize();
};

struct ProcgenSummaryMetrics
{
    float WorldOceanFraction = 0.0f;
    std::uint32_t WorldBiomeCount = 0u;
    std::uint32_t WorldRegionCount = 0u;
    std::uint32_t WorldRiverCount = 0u;
    std::uint32_t PlanetVertexCount = 0u;
    std::uint32_t PlanetTriangleCount = 0u;
    float PlanetOceanFraction = 0.0f;
    float PlanetIceCapFraction = 0.0f;
    float PlanetSeamDelta = 0.0f;
    std::uint32_t BorderSeedCount = 0u;
    std::uint32_t BorderFloodPasses = 0u;
    float BorderMaxErrorVsBruteForce = 0.0f;
    std::uint32_t LabelValidCount = 0u;
    std::uint32_t LabelOverlapCount = 0u;
    float LabelAverageFontScale = 0.0f;
};

ProcgenSummaryMetrics EvaluatePreviewMetrics(const ProcgenWorldsSettings& settings);

} // namespace GameEngine::ProcgenWorlds
