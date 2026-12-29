#pragma once

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace GameEngine::WeedsJs
{

enum class FieldMode : uint8_t
{
    Grass = 0,
    RowCrop,
    Vineyard,
    Wildflowers,
    TallGrass,
    SurfaceCover,
    Count
};

enum class GrassStyle : uint8_t
{
    Meadow = 0,
    Painterly,
    Lawn,
    Count
};

enum class VineyardTraining : uint8_t
{
    SingleArch = 0,
    DoubleArch,
    Lyre,
    Count
};

enum class Season : uint8_t
{
    Peak = 0,
    Spring,
    Summer,
    Autumn,
    Winter,
    Count
};

enum class CultivationStyle : uint8_t
{
    Rows = 0,
    Broadcast,
    Tramlines,
    Storm,
    Uneven,
    Count
};

enum class SurfaceKind : uint8_t
{
    CushionMoss = 0,
    FeatherMoss,
    StarMoss,
    SilverLichen,
    GoldenLichen,
    ReindeerLichen,
    Count
};

enum class SpeciesGroup : uint8_t
{
    Grass = 0,
    Crop,
    TallGrass,
    Flower,
    Understory,
    Vineyard,
    WildPlant,
    Surface,
    Count
};

struct RgbColor
{
    float R = 0.3f;
    float G = 0.55f;
    float B = 0.2f;

    constexpr RgbColor() = default;
    constexpr RgbColor(float r, float g, float b) : R(r), G(g), B(b) {}

    static constexpr RgbColor FromHex(uint32_t hex) noexcept
    {
        return RgbColor(
            static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
            static_cast<float>((hex >> 8) & 0xFFu) / 255.0f,
            static_cast<float>(hex & 0xFFu) / 255.0f);
    }

    constexpr RgbColor Lerp(const RgbColor& other, float t) const noexcept
    {
        return RgbColor(R + (other.R - R) * t, G + (other.G - G) * t, B + (other.B - B) * t);
    }
};

struct PlantProfile
{
    const char* Id = "";
    const char* Label = "";
    const char* ScientificName = "";
    SpeciesGroup Group = SpeciesGroup::Crop;
    float Height = 0.5f;
    float RowSpacing = 0.25f;
    float Spacing = 0.15f;
    float Clearance = 0.05f;
    float Flex = 0.3f;
    float DetailDist = 3.0f;
    float MidDist = 7.0f;
    float CutHeight = 0.022f;
    float Clumping = 0.0f;
    float SeedHeads = 0.0f;
    uint32_t FreshHex = 0x5F9738u;
    uint32_t DryHex = 0xCDAF57u;
    uint32_t RootHex = 0x1B3C27u;
    uint32_t BloomHex = 0x000000u;
    bool Blooms = false;
    bool Annual = false;
    bool Evergreen = false;
    bool Basal = false;
    bool SpringOnly = false;
    bool Dormant = false;
    bool Floating = false;
    bool Submerged = false;
};

struct SurfaceProfile
{
    const char* Id = "";
    const char* Label = "";
    uint32_t LowHex = 0x214618u;
    uint32_t HighHex = 0xACC948u;
    uint32_t DryHex = 0x8C7139u;
    float Height = 0.03f;
    float Speed = 0.8f;
    float Thirst = 0.4f;
};

struct VineyardLayoutResult
{
    VineyardTraining Training = VineyardTraining::SingleArch;
    float RowSpacing = 2.25f;
    float Spacing = 1.1f;
    int32_t VinesPerBay = 3;
    float Span = 3.3f;
    float HeadHeight = 0.70f;
    float PostHeight = 1.66f;
    float LyreTiltRad = 0.0f;
};

struct CultivationParams
{
    bool Broadcast = false;
    float Gaps = 0.0f;
    float Ripening = 0.0f;
    float Lodging = 0.0f;
    float BearingRad = 0.38f;
    float Tramlines = 0.0f;
    float Headland = 0.0f;
};

const char* FieldModeLabel(FieldMode mode) noexcept;
const char* GrassStyleLabel(GrassStyle style) noexcept;
const char* VineyardTrainingLabel(VineyardTraining training) noexcept;
const char* SeasonLabel(Season season) noexcept;
const char* CultivationStyleLabel(CultivationStyle style) noexcept;
const char* SurfaceKindLabel(SurfaceKind kind) noexcept;

std::span<const PlantProfile> GetPlantCatalog() noexcept;
std::span<const SurfaceProfile> GetSurfaceCatalog() noexcept;

const PlantProfile* FindPlantProfile(std::string_view id) noexcept;
const PlantProfile& GetPlantProfileByIndex(int32_t index) noexcept;
int32_t GetCropCatalogCount() noexcept;
const PlantProfile& GetGrassProfile(GrassStyle style) noexcept;
const SurfaceProfile& GetSurfaceProfile(SurfaceKind kind) noexcept;

CultivationParams GetCultivationParams(CultivationStyle style) noexcept;

VineyardLayoutResult ComputeVineyardLayout(VineyardTraining training,
                                           float rowSpacingOverride = 0.0f,
                                           float spacingOverride = 0.0f,
                                           float density = 1.0f) noexcept;

// Seasonal rules matching upstream src/seasons.js.
bool IsSpeciesInSeason(const PlantProfile& profile, Season season) noexcept;
float SeasonalDrying(Season season) noexcept;
float WinterLeafRetention(const PlantProfile& profile) noexcept;
float WinterFruitRetention(std::string_view id) noexcept;

} // namespace GameEngine::WeedsJs
