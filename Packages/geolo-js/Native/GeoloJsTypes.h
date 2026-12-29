#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::GeoloJs
{

enum class Lithology : uint8_t
{
    Sandstone = 0,
    Gohrisch = 1,
    Limestone = 2,
    Granite = 3,
    Basalt = 4,
    Concretion = 5,
    Badland = 6,
    Karst = 7,
    Tufa = 8,
    Count
};

enum class GeoloMode : uint8_t
{
    Outcrop = 0,
    Stone = 1,
    GravelCluster = 2,
    Basalt = 3,
    Hoodoo = 4,
    Arch = 5,
    Concretion = 6,
    Tsingy = 7,
    Tufa = 8,
    Landform = 9,
    Count
};

enum class StoneKind : uint8_t
{
    Field = 0,
    Boulder = 1,
    Slab = 2,
    Talus = 3,
    Pebble = 4,
    Chip = 5,
    Menhir = 6,
    Capstone = 7,
    Drum = 8,
    Count
};

enum class OutcropForm : uint8_t
{
    Wall = 0,
    Shelf = 1,
    Pillar = 2,
    Alcove = 3,
    Count
};

enum class BasaltForm : uint8_t
{
    Organ = 0,
    Rosette = 1,
    Causeway = 2,
    Count
};

enum class HoodooForm : uint8_t
{
    Spires = 0,
    Goblins = 1,
    Chimneys = 2,
    Mushroom = 3,
    Count
};

enum class ArchForm : uint8_t
{
    Gate = 0,
    Bridge = 1,
    SeaArch = 2,
    Count
};

enum class ConcretionForm : uint8_t
{
    Whole = 0,
    Split = 1,
    Trovant = 2,
    Count
};

enum class TsingyForm : uint8_t
{
    Corridor = 0,
    Maze = 1,
    Blade = 2,
    Count
};

enum class TufaForm : uint8_t
{
    Lump = 0,
    Pillar = 1,
    Ledge = 2,
    Count
};

enum class LandformVariant : uint8_t
{
    Fold = 0,
    Tafoni = 1,
    GraniteTor = 2,
    Talus = 3,
    Pavement = 4,
    Mesa = 5,
    SeaStack = 6,
    RocheMoutonnee = 7,
    Potholes = 8,
    Count
};

enum class SurfaceType : uint8_t
{
    Gneiss = 0,
    Slate = 1,
    Marble = 2,
    Feldspar = 3,
    Dune = 4,
    Travertine = 5,
    Lava = 6,
    Conglomerate = 7,
    Laterite = 8,
    Varnish = 9,
    Count
};

enum class LodTier : uint8_t
{
    Near = 0,
    Mid = 1,
    Far = 2,
    Count
};

struct LithologySpec
{
    const char* Key;
    const char* Label;
    std::array<float, 3> Color;
    float Roughness;
    float TileMeters;
};

inline constexpr std::array<LithologySpec, static_cast<std::size_t>(Lithology::Count)> kLithologySpecs{{
    {"sandstone", "Red Sandstone", {0.301f, 0.143f, 0.098f}, 0.91f, 1.20f},
    {"gohrisch", "Elbe Sandstone", {0.166f, 0.152f, 0.133f}, 0.94f, 1.58f},
    {"limestone", "Limestone", {0.394f, 0.371f, 0.307f}, 0.84f, 1.10f},
    {"granite", "Granite", {0.246f, 0.235f, 0.213f}, 0.83f, 1.15f},
    {"basalt", "Basalt", {0.096f, 0.113f, 0.137f}, 0.82f, 1.30f},
    {"concretion", "Concretion", {0.262f, 0.243f, 0.207f}, 0.90f, 1.10f},
    {"badland", "Badland Silt", {0.352f, 0.262f, 0.190f}, 0.95f, 1.40f},
    {"karst", "Karst Limestone", {0.226f, 0.235f, 0.238f}, 0.88f, 1.20f},
    {"tufa", "Tufa", {0.300f, 0.278f, 0.226f}, 0.96f, 0.90f},
}};

struct SurfaceSpec
{
    const char* Key;
    const char* Label;
    float TileMeters;
    Lithology BaseRock;
};

inline constexpr std::array<SurfaceSpec, static_cast<std::size_t>(SurfaceType::Count)> kSurfaceSpecs{{
    {"gneiss", "Banded Gneiss", 1.62f, Lithology::Granite},
    {"slate", "Blue Slate", 1.24f, Lithology::Limestone},
    {"marble", "Veined Marble", 1.74f, Lithology::Limestone},
    {"feldspar", "Rose Granite", 0.68f, Lithology::Granite},
    {"dune", "Dune Sandstone", 1.95f, Lithology::Sandstone},
    {"travertine", "Travertine", 1.16f, Lithology::Limestone},
    {"lava", "Vesicular Basalt", 0.84f, Lithology::Granite},
    {"conglomerate", "Conglomerate", 1.38f, Lithology::Sandstone},
    {"laterite", "Laterite", 1.02f, Lithology::Sandstone},
    {"varnish", "Desert Varnish", 1.82f, Lithology::Sandstone},
}};

inline const LithologySpec& GetLithologySpec(Lithology rock) noexcept
{
    const auto idx = static_cast<std::size_t>(rock);
    return kLithologySpecs[idx < kLithologySpecs.size() ? idx : 0u];
}

inline const char* GeoloModeLabel(GeoloMode mode) noexcept
{
    switch (mode)
    {
    case GeoloMode::Outcrop: return "Bedrock Outcrop";
    case GeoloMode::Stone: return "Single Stone";
    case GeoloMode::GravelCluster: return "Gravel & Cobble Bed";
    case GeoloMode::Basalt: return "Basalt Columns";
    case GeoloMode::Hoodoo: return "Hoodoo Towers";
    case GeoloMode::Arch: return "Natural Arch";
    case GeoloMode::Concretion: return "Concretion";
    case GeoloMode::Tsingy: return "Tsingy Karst";
    case GeoloMode::Tufa: return "Tufa Formation";
    case GeoloMode::Landform: return "Landform";
    case GeoloMode::Count: break;
    }
    return "Bedrock Outcrop";
}

inline const char* StoneKindLabel(StoneKind kind) noexcept
{
    switch (kind)
    {
    case StoneKind::Field: return "Field Stone";
    case StoneKind::Boulder: return "Stratified Boulder";
    case StoneKind::Slab: return "Fractured Slab";
    case StoneKind::Talus: return "Talus Block";
    case StoneKind::Pebble: return "River Cobble";
    case StoneKind::Chip: return "Gravel Chip";
    case StoneKind::Menhir: return "Standing Menhir";
    case StoneKind::Capstone: return "Capstone";
    case StoneKind::Drum: return "Basalt Drum";
    case StoneKind::Count: break;
    }
    return "Stratified Boulder";
}

inline const char* LodTierLabel(LodTier tier) noexcept
{
    switch (tier)
    {
    case LodTier::Near: return "Near";
    case LodTier::Mid: return "Mid";
    case LodTier::Far: return "Far";
    case LodTier::Count: break;
    }
    return "Mid";
}

inline const char* VariantLabelForMode(GeoloMode mode, uint8_t variant) noexcept
{
    switch (mode)
    {
    case GeoloMode::Outcrop:
        switch (static_cast<OutcropForm>(variant % static_cast<uint8_t>(OutcropForm::Count)))
        {
        case OutcropForm::Wall: return "Cliff Wall";
        case OutcropForm::Shelf: return "Ledge Shelf";
        case OutcropForm::Pillar: return "Pillar";
        case OutcropForm::Alcove: return "Alcove";
        case OutcropForm::Count: break;
        }
        break;
    case GeoloMode::Stone:
        return StoneKindLabel(static_cast<StoneKind>(variant % static_cast<uint8_t>(StoneKind::Count)));
    case GeoloMode::Basalt:
        switch (static_cast<BasaltForm>(variant % static_cast<uint8_t>(BasaltForm::Count)))
        {
        case BasaltForm::Organ: return "Organ Pipes";
        case BasaltForm::Rosette: return "Rosette";
        case BasaltForm::Causeway: return "Causeway";
        case BasaltForm::Count: break;
        }
        break;
    case GeoloMode::Hoodoo:
        switch (static_cast<HoodooForm>(variant % static_cast<uint8_t>(HoodooForm::Count)))
        {
        case HoodooForm::Spires: return "Spires";
        case HoodooForm::Goblins: return "Goblins";
        case HoodooForm::Chimneys: return "Fairy Chimneys";
        case HoodooForm::Mushroom: return "Mushroom";
        case HoodooForm::Count: break;
        }
        break;
    case GeoloMode::Arch:
        switch (static_cast<ArchForm>(variant % static_cast<uint8_t>(ArchForm::Count)))
        {
        case ArchForm::Gate: return "Rock Gate";
        case ArchForm::Bridge: return "Natural Bridge";
        case ArchForm::SeaArch: return "Sea Arch";
        case ArchForm::Count: break;
        }
        break;
    case GeoloMode::Concretion:
        switch (static_cast<ConcretionForm>(variant % static_cast<uint8_t>(ConcretionForm::Count)))
        {
        case ConcretionForm::Whole: return "Whole Boulder";
        case ConcretionForm::Split: return "Split Septarian";
        case ConcretionForm::Trovant: return "Trovant";
        case ConcretionForm::Count: break;
        }
        break;
    case GeoloMode::Tsingy:
        switch (static_cast<TsingyForm>(variant % static_cast<uint8_t>(TsingyForm::Count)))
        {
        case TsingyForm::Corridor: return "Corridor";
        case TsingyForm::Maze: return "Maze";
        case TsingyForm::Blade: return "Single Blade";
        case TsingyForm::Count: break;
        }
        break;
    case GeoloMode::Tufa:
        switch (static_cast<TufaForm>(variant % static_cast<uint8_t>(TufaForm::Count)))
        {
        case TufaForm::Lump: return "Lump";
        case TufaForm::Pillar: return "Pillar";
        case TufaForm::Ledge: return "Ledge";
        case TufaForm::Count: break;
        }
        break;
    case GeoloMode::Landform:
        switch (static_cast<LandformVariant>(variant % static_cast<uint8_t>(LandformVariant::Count)))
        {
        case LandformVariant::Fold: return "Folded Beds";
        case LandformVariant::Tafoni: return "Honeycomb Tafoni";
        case LandformVariant::GraniteTor: return "Granite Tor";
        case LandformVariant::Talus: return "Talus Fan";
        case LandformVariant::Pavement: return "Limestone Pavement";
        case LandformVariant::Mesa: return "Desert Mesa";
        case LandformVariant::SeaStack: return "Sea Stack";
        case LandformVariant::RocheMoutonnee: return "Ice-Carved Slope";
        case LandformVariant::Potholes: return "Glacial Potholes";
        case LandformVariant::Count: break;
        }
        break;
    case GeoloMode::GravelCluster:
        return "Scattered Bed";
    case GeoloMode::Count:
        break;
    }
    return "Default";
}

inline uint8_t VariantCountForMode(GeoloMode mode) noexcept
{
    switch (mode)
    {
    case GeoloMode::Outcrop: return static_cast<uint8_t>(OutcropForm::Count);
    case GeoloMode::Stone: return static_cast<uint8_t>(StoneKind::Count);
    case GeoloMode::GravelCluster: return 1u;
    case GeoloMode::Basalt: return static_cast<uint8_t>(BasaltForm::Count);
    case GeoloMode::Hoodoo: return static_cast<uint8_t>(HoodooForm::Count);
    case GeoloMode::Arch: return static_cast<uint8_t>(ArchForm::Count);
    case GeoloMode::Concretion: return static_cast<uint8_t>(ConcretionForm::Count);
    case GeoloMode::Tsingy: return static_cast<uint8_t>(TsingyForm::Count);
    case GeoloMode::Tufa: return static_cast<uint8_t>(TufaForm::Count);
    case GeoloMode::Landform: return static_cast<uint8_t>(LandformVariant::Count);
    case GeoloMode::Count: break;
    }
    return 1u;
}

struct TopologyAudit
{
    uint32_t Vertices = 0u;
    uint32_t Triangles = 0u;
    uint32_t BoundaryEdges = 0u;
    uint32_t NonManifoldEdges = 0u;
    uint32_t WindingConflicts = 0u;
    uint32_t DegenerateTriangles = 0u;
    double SignedVolume = 0.0;

    bool IsWatertight() const noexcept
    {
        return Triangles > 0u && BoundaryEdges == 0u && NonManifoldEdges == 0u &&
               WindingConflicts == 0u && SignedVolume > 0.0;
    }
};

struct GeoloMeshData
{
    std::vector<float> Positions;     // xyz triples
    std::vector<float> Normals;       // xyz triples
    std::vector<float> Colors;        // linear rgb triples
    std::vector<float> RockPositions; // optional original bedding xyz triples
    std::vector<float> Pigment;       // optional per-vertex linear rgb multiplier
    std::vector<uint32_t> Indices;
    Lithology Rock = Lithology::Sandstone;
    std::array<float, 3> MinBounds{0.0f, 0.0f, 0.0f};
    std::array<float, 3> MaxBounds{0.0f, 0.0f, 0.0f};
    TopologyAudit Audit{};

    std::size_t VertexCount() const noexcept { return Positions.size() / 3u; }
    std::size_t TriangleCount() const noexcept { return Indices.size() / 3u; }
    bool IsValid() const noexcept { return VertexCount() > 0u && TriangleCount() > 0u; }
};

struct GravelTileData
{
    uint32_t Resolution = 0u;
    float TileMeters = 1.0f;
    Lithology Rock = Lithology::Sandstone;
    std::vector<uint8_t> Albedo;  // RGBA
    std::vector<uint8_t> Normals; // RGBA tangent-space
};

struct SurfaceTileData
{
    SurfaceType Type = SurfaceType::Gneiss;
    uint32_t Size = 0u;
    float TileMeters = 1.0f;
    std::vector<uint8_t> Albedo;          // RGBA
    std::vector<uint8_t> NormalRoughness; // RG normal, B roughness, A normalized height
    std::array<float, 2> HeightRangeMeters{0.0f, 0.0f};
};

inline float ClampFinite(float v, float lo, float hi, float fallback) noexcept
{
    if (!std::isfinite(v))
        return fallback;
    return std::clamp(v, lo, hi);
}

} // namespace GameEngine::GeoloJs
