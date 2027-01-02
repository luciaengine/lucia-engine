#pragma once

#include "Mathematics/Vector3.h"

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace GameEngine::KonstruktJs
{

inline constexpr std::string_view kUpstreamCommit = "a001d2e64f0cf53687af5adfb78845dc4a6143d3";
inline constexpr std::string_view kUpstreamVersion = "0.12.1";

/// Architectural families matching web/catalog.mjs `STRUCTURE_FAMILIES`.
enum class StructureFamily : uint8_t
{
    Fence = 0,
    Timber,
    Bridge,
    Pool,
    Playground,
    Masonry,
    Path,
    Garden,
    Wildwood,
    Count
};

/// Complete 108-structure catalog matching upstream/structure.js `kinds` order exactly.
enum class StructureKind : uint8_t
{
    // 20 Workshop structures
    RainBarrel = 0,
    CompostBin,
    Clothesline,
    RoseArch,
    Pavilion,
    ShadeSail,
    RaisedBed,
    Planter,
    PoolCoping,
    Pool,
    Bench,
    Table,
    Parasol,
    Lounge,
    PlayTower,
    Ladder,
    ClimbingNet,
    Slide,
    BalanceBeam,
    Sandbox,

    // 88 Structural & site generators
    Rotunda,
    Basin,
    RadialSteps,
    TerraceStairs,
    GardenPortal,
    ArborGate,
    EstateFence,
    YardFence,
    VineArbor,
    WireTrellis,
    BedEdge,
    Arcade,
    VineyardWall,
    Balustrade,
    TerraceRail,
    DryStone,
    Gabion,
    Boulders,
    Polygonal,
    CourtWall,
    DeadHedge,
    Wattle,
    Hurdle,
    LivingWillow,
    Fascine,
    ArchBridge,
    SuspensionBridge,
    SteppingLogs,
    RopeRail,
    ShoreRamp,
    Revetment,
    Culvert,
    TimberBridge,
    Plaza,
    Vault,
    Labyrinth,
    BondedWall,
    Gazebo,
    StonePath,
    PlayFrame,
    Shelter,
    Greenhouse,
    WaterMill,
    Pergola,
    Trellis,
    Boardwalk,
    Stairs,
    Wall,
    Paving,
    StoneStairs,
    Platform,
    Ramp,
    Hillside,
    Stepping,
    Edging,
    Road,
    RoadJunction,
    Roundabout,
    Driveway,
    Drain,
    Worm,
    Stake,
    PostRail,
    Skigard,
    Hybrid,
    Chestnut,
    Palisade,
    Picket,
    Pointed,
    Privacy,
    Ranch,
    Rope,
    Cross,
    Horizontal,
    Hedge,

    // River bank constructions (6), ancient remains (4), and historical machines (3)
    ShipMill,
    RuinBridge,
    Quay,
    LandingStage,
    Weir,
    FishWeir,
    FallenCapital,
    ColumnDrum,
    Entablature,
    ArchSpringer,
    TreadwheelCrane,
    LineShaft,
    HouseHoist,

    Count
};

struct StructurePreset
{
    StructureKind Kind = StructureKind::Pergola;
    const char* Key = "pergola";
    const char* DisplayName = "Pergola";
    StructureFamily Family = StructureFamily::Timber;
    float DefaultLength = 7.8f;
    float DefaultWidth = 2.2f;
    float DefaultHeight = 2.5f;
    float DefaultBay = 2.6f;
    bool SupportsWater = false;
    bool SupportsSlope = true;
    float BaseColorR = 0.70f;
    float BaseColorG = 0.53f;
    float BaseColorB = 0.35f;
    float Roughness = 0.80f;
    float Metallic = 0.0f;
};

struct PathPoint
{
    float X = 0.0f;
    float Z = 0.0f;
};

struct TerrainFitOptions
{
    std::function<float(float, float)> GroundAt;
    std::function<bool(float, float, float& outWaterY)> WaterAt;
    float Freeboard = 0.45f;
    float Headroom = 1.9f;
    float DeckThickness = 0.16f;
    float DeckRise = 0.0f;
    bool IsBridge = false;
};

struct TerrainStation
{
    float X = 0.0f;
    float Z = 0.0f;
    float Distance = 0.0f;
    float GroundY = 0.0f;
    float DeckY = 0.0f;
    float FootingY = -0.18f;
    float FootingDepth = 0.18f;
    bool HasWater = false;
    float WaterY = 0.0f;
    float ClearanceAboveWater = 0.0f;
};

struct TerrainFitResult
{
    float TotalLength = 0.0f;
    float Lift = 0.0f;
    float Freeboard = 0.45f;
    float Headroom = 1.9f;
    std::vector<TerrainStation> Stations;
};

} // namespace GameEngine::KonstruktJs
