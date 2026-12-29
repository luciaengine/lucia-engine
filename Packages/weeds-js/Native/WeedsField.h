#pragma once

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "WeedsCatalog.h"

#include <cstdint>
#include <vector>

namespace GameEngine::WeedsJs
{

// LCG matching upstream src/seed.js random().
class SeedRng
{
public:
    explicit constexpr SeedRng(uint32_t seed) noexcept : m_State(seed) {}

    constexpr float Next() noexcept
    {
        m_State = m_State * 1664525u + 1013904223u;
        return static_cast<float>(m_State) / 4294967296.0f;
    }

    constexpr uint32_t NextU32() noexcept
    {
        m_State = m_State * 1664525u + 1013904223u;
        return m_State;
    }

private:
    uint32_t m_State = 1u;
};

// Signed 2D cell hash matching upstream src/seed.js cellSeed().
uint32_t CellSeed(uint32_t seed, int32_t x, int32_t z) noexcept;

// Smooth 2D value noise in [-1, 1] matching upstream src/cultivation.js.
float CultivationNoise(float x, float z, uint32_t seed) noexcept;

// 3D metric value noise in [0, 1] matching upstream src/surface-field.js.
float SurfaceNoise3D(uint32_t seed, float x, float y, float z) noexcept;

struct FieldPatternSample
{
    float Fertility = 0.5f;
    float Headland = 0.0f;
    float Wheel = 0.0f;
    float Density = 1.0f;
    float Height = 1.0f;
    float MaturityOffset = 0.0f;
    float Lodging = 0.0f;
    float BearingRad = 0.38f;
};

FieldPatternSample SampleFieldPattern(float x,
                                      float z,
                                      uint32_t seed,
                                      float extent,
                                      const CultivationParams& params) noexcept;

// Wind state matching upstream src/foliage.js createGrassWind() and gustNode().
struct WindState
{
    float VelX = 0.93f;
    float VelZ = 0.36f;
    float OffsetX = 0.0f;
    float OffsetZ = 0.0f;
    float GustScale = 1.0f;

    void Advance(float deltaSeconds, float targetX, float targetZ) noexcept;
    float SampleGust(float worldX, float worldZ, float lag = 0.14f, float ripple = 1.0f) const noexcept;
    Mathematics::Vector2 DirectionNormalized() const noexcept;
    float Strength() const noexcept;
};

struct MarginSample
{
    float Poppy = 0.0f;
    float Cornflower = 0.0f;
    float Chamomile = 0.0f;
    float Moisture = 0.43f;
    float Disturbance = 0.56f;
    float Distance = 0.0f;
};

// Wildflower strip habitat sampler matching upstream src/habitat.js createMarginProfile().
MarginSample SampleMarginHabitat(float x,
                                 float z,
                                 uint32_t seed,
                                 float width = 2.8f,
                                 float moisture = 0.43f,
                                 float disturbance = 0.56f) noexcept;

enum class PlacementKind : uint8_t
{
    GrassClump = 0,
    CropPlant,
    VineStock,
    VinePost,
    Poppy,
    Cornflower,
    Chamomile,
    TallGrassClump,
    SurfaceTuft,
};

struct PlantPlacement
{
    Mathematics::Vector3 Position{};
    float YawRad = 0.0f;
    float HeightScale = 1.0f;
    float WidthScale = 1.0f;
    float AgeBias = 0.5f;
    float Lodging = 0.0f;
    float LodgingBearingRad = 0.0f;
    float LayX = 0.0f;
    float LayZ = 0.0f;
    float ClumpCore = 0.0f;
    PlacementKind Kind = PlacementKind::GrassClump;
};

struct FieldPlacementParams
{
    uint32_t Seed = 713u;
    FieldMode Mode = FieldMode::Grass;
    GrassStyle Grass = GrassStyle::Meadow;
    int32_t SpeciesIndex = 0;
    VineyardTraining Training = VineyardTraining::SingleArch;
    CultivationStyle Cultivation = CultivationStyle::Rows;
    SurfaceKind Surface = SurfaceKind::CushionMoss;
    float Extent = 6.0f;
    float RowSpacing = 0.0f; // 0 = profile default
    float Spacing = 0.0f;    // 0 = profile default
    float Jitter = 0.35f;
    float Clumping = 0.66f;
    float FlowerDensity = 1.0f;
    int32_t MaxInstances = 512;
};

std::vector<PlantPlacement> GenerateFieldPlacements(const FieldPlacementParams& params);

} // namespace GameEngine::WeedsJs
