#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace GameEngine::GroundsJs
{

enum class SurfaceFamily : uint8_t
{
    Loose = 0,
    Paved = 1,
    Wood = 2,
    Metal = 3,
    Living = 4,
    Count = 5
};

enum class StepKind : uint8_t
{
    Gravel = 0,
    Mud = 1,
    Grass = 2,
    Soil = 3,
    Stone = 4,
    Wood = 5,
    Metal = 6,
    Asphalt = 7,
    Earth = 8,
    Sand = 9,
    Snow = 10,
    Count = 11
};

enum class ReactiveMaterial : uint8_t
{
    Snow = 0,
    Mud = 1,
    Sand = 2,
    WetSand = 3,
    Count = 4
};

enum class StampKind : uint8_t
{
    Foot = 0,
    Body = 1,
    Tyre = 2,
    Sledge = 3,
    Count = 4
};

enum class QualityTier : uint8_t
{
    Low = 0,
    Medium = 1,
    High = 2,
    Count = 3
};

/// Identifiers for all 58 GroundsJS v0.3.0 procedural surface presets.
enum class GroundSurfaceId : uint8_t
{
    // Core 15 standalone surfaces
    Gravel = 0,
    CartTrack,
    Lawn,
    Bed,
    Slabs,
    Cobbles,
    Planks,
    Floorboards,
    Parquet,
    TreadPlate,
    Asphalt,
    RammedEarth,
    Sand,
    Tilth,
    Snow,

    // Masonry and paved (10)
    WildCobbles,
    Aggregate,
    OldConcrete,
    RoadSlabs,
    Pavers,
    Clinker,
    PolygonSlabs,
    Terrazzo,
    LargeTerrazzo,
    RoadAsphalt,

    // Country and wild ground (11)
    Ballast,
    Pebbles,
    Desert,
    Volcanic,
    ForestFloor,
    ForestTrack,
    Ploughed,
    Sown,
    CrackedClay,
    Slush,
    RuttedIce,

    // Earth studies (16)
    CurledMud,
    WashedSilt,
    IronMud,
    ChurnedLoam,
    DuneTrail,
    SlateScree,
    WindCrust,
    HoneycombRock,
    RainPits,
    LavaRafts,
    AshStripes,
    SaltPan,
    WadiGravel,
    ClayRills,
    HotEarth,
    DryingPool,

    // Ice terrace (1)
    PuddleIce,

    // Streets (3)
    ZebraCrossing,
    TramJunction,
    BrokenAsphalt,

    // Inlays (2)
    Encaustic,
    RomanMosaic,

    Count
};

inline constexpr std::size_t kGroundSurfaceCount = static_cast<std::size_t>(GroundSurfaceId::Count);
static_assert(kGroundSurfaceCount == 58u, "GroundsJS catalog must contain all 58 surfaces.");

struct GroundSurfaceDescriptor
{
    GroundSurfaceId Id = GroundSurfaceId::Snow;
    const char* Name = "";
    const char* Title = "";
    SurfaceFamily Family = SurfaceFamily::Loose;
    StepKind Kind = StepKind::Snow;
    const char* StepMaterial = "snow";
    bool Hard = false;
    float ReliefMeters = 0.01f;
    float SwellAmplitude = 0.01f;
    std::array<float, 3> BaseColorLinear{0.5f, 0.5f, 0.5f};
    float Roughness = 0.85f;
    float Metallic = 0.0f;
    float WetDarkeningPores = 0.5f;
    bool HasStones = false;
    bool HasBlades = false;
    bool HasClods = false;
    ReactiveMaterial RecommendedReactive = ReactiveMaterial::Snow;
};

/// Soil response parameters ported verbatim from GroundsJS src/reactive/terrain.js.
struct SoilParameters
{
    float Depth = 0.46f;
    float Wet = 0.08f;
    float Grip = 0.54f;
    float Drag = 0.76f;
    float Rim = 0.093f;
    float Repose = 3.25f;
    float Flow = 0.089f;
    uint8_t Ticks = 14u;
};

/// Contact stamp input matching GroundsJS src/reactive/stamp.js.
struct StampMark
{
    float X = 0.0f;
    float Z = 0.0f;
    float FromX = 0.0f;
    float FromZ = 0.0f;
    bool HasSweep = false;
    float DirX = 0.0f;
    float DirZ = -1.0f;
    StampKind Kind = StampKind::Foot;
    float Side = 1.0f;
    float Pressure = 1.0f;
    float Impact = 0.0f;
    float Slip = 0.0f;
    float Travel = 0.0f;
    float Width = 0.0f;  // 0 uses shape default
    float Length = 0.0f; // 0 uses shape default
    bool Drag = false;
};

/// Output sample returned by GroundsDeformationField::SampleSurface().
struct GroundSample
{
    float Height = 0.0f;
    float Undisturbed = 0.0f;
    float SinkDepth = 0.0f;
    float Compaction = 0.0f;
    float WaterDepth = 0.0f;
    std::array<float, 3> Normal{0.0f, 1.0f, 0.0f};
    bool Hard = false;
    const char* SurfaceName = "";
    const char* Material = "";
    const char* Kind = "";
    float Cover = 0.0f;
    float Wet = 0.0f;
    float Resistance = 0.0f;
    float Grip = 0.0f;
    float Slide = 0.0f;
};

struct DeformationStats
{
    uint32_t ActiveCells = 0u;
    uint64_t Ticks = 0u;
    uint64_t Stamps = 0u;
    uint64_t Revision = 0u;
    std::size_t MemoryBytes = 0u;
};

inline constexpr const char* GetReactiveMaterialName(ReactiveMaterial material)
{
    switch (material)
    {
    case ReactiveMaterial::Snow: return "snow";
    case ReactiveMaterial::Mud: return "mud";
    case ReactiveMaterial::Sand: return "sand";
    case ReactiveMaterial::WetSand: return "wetSand";
    default: return "snow";
    }
}

inline constexpr const char* GetReactiveMaterialLabel(ReactiveMaterial material)
{
    switch (material)
    {
    case ReactiveMaterial::Snow: return "Snow";
    case ReactiveMaterial::Mud: return "Mud";
    case ReactiveMaterial::Sand: return "Sand";
    case ReactiveMaterial::WetSand: return "Wet Sand";
    default: return "Snow";
    }
}

inline constexpr const char* GetQualityTierLabel(QualityTier tier)
{
    switch (tier)
    {
    case QualityTier::Low: return "Low";
    case QualityTier::Medium: return "Medium";
    case QualityTier::High: return "High";
    default: return "Medium";
    }
}

inline constexpr const char* GetSurfaceFamilyLabel(SurfaceFamily family)
{
    switch (family)
    {
    case SurfaceFamily::Loose: return "Loose";
    case SurfaceFamily::Paved: return "Paved";
    case SurfaceFamily::Wood: return "Wood";
    case SurfaceFamily::Metal: return "Metal";
    case SurfaceFamily::Living: return "Living";
    default: return "Loose";
    }
}

inline constexpr const char* GetStepKindName(StepKind kind)
{
    switch (kind)
    {
    case StepKind::Gravel: return "gravel";
    case StepKind::Mud: return "mud";
    case StepKind::Grass: return "grass";
    case StepKind::Soil: return "soil";
    case StepKind::Stone: return "stone";
    case StepKind::Wood: return "wood";
    case StepKind::Metal: return "metal";
    case StepKind::Asphalt: return "asphalt";
    case StepKind::Earth: return "earth";
    case StepKind::Sand: return "sand";
    case StepKind::Snow: return "snow";
    default: return "earth";
    }
}

} // namespace GameEngine::GroundsJs
