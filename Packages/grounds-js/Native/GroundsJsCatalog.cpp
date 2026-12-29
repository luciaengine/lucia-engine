#include "GroundsJsCatalog.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::GroundsJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

float Clamp01(float v)
{
    return std::max(0.0f, std::min(1.0f, v));
}

float Smoothstep(float a, float b, float x)
{
    if (std::abs(b - a) < 1e-8f)
        return x >= b ? 1.0f : 0.0f;
    const float t = Clamp01((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

float Hash01(int32_t x, int32_t z, uint32_t seed)
{
    uint32_t h = static_cast<uint32_t>(x) * 0x5f356495u ^ static_cast<uint32_t>(z) * 0x2c1b3c6du ^ seed;
    h = (h ^ (h >> 16u)) * 0x7feb352du;
    h = (h ^ (h >> 15u)) * 0x846ca68bu;
    h = h ^ (h >> 16u);
    return static_cast<float>(h) / 4294967296.0f;
}

float ValueNoise(float x, float z, uint32_t seed)
{
    const int32_t i = static_cast<int32_t>(std::floor(x));
    const int32_t j = static_cast<int32_t>(std::floor(z));
    const float u = Smoothstep(0.0f, 1.0f, x - static_cast<float>(i));
    const float v = Smoothstep(0.0f, 1.0f, z - static_cast<float>(j));
    const float a = Hash01(i, j, seed);
    const float b = Hash01(i + 1, j, seed);
    const float c = Hash01(i, j + 1, seed);
    const float d = Hash01(i + 1, j + 1, seed);
    const float top = a + (b - a) * u;
    const float bot = c + (d - c) * u;
    return top + (bot - top) * v;
}

constexpr std::array<GroundSurfaceDescriptor, kGroundSurfaceCount> kCatalog = {{
    // Core 15 standalone surfaces
    {GroundSurfaceId::Gravel, "gravel", "Gravel", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.015f, 0.008f, {0.42f, 0.39f, 0.35f}, 0.92f, 0.0f, 0.55f, true, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::CartTrack, "cartTrack", "Wheel tracks", SurfaceFamily::Loose, StepKind::Mud, "mud", false, 0.032f, 0.055f, {0.24f, 0.19f, 0.14f}, 0.86f, 0.0f, 0.85f, true, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Lawn, "lawn", "Lawn", SurfaceFamily::Living, StepKind::Grass, "grass", false, 0.010f, 0.006f, {0.16f, 0.28f, 0.09f}, 0.95f, 0.0f, 0.35f, false, true, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Bed, "bed", "Flower bed", SurfaceFamily::Living, StepKind::Soil, "earth", false, 0.018f, 0.014f, {0.18f, 0.12f, 0.08f}, 0.96f, 0.0f, 0.90f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::Slabs, "slabs", "Stone slabs", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.014f, 0.004f, {0.46f, 0.44f, 0.40f}, 0.78f, 0.0f, 0.42f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::Cobbles, "cobbles", "Cobblestones", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.022f, 0.008f, {0.34f, 0.33f, 0.32f}, 0.76f, 0.0f, 0.45f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Planks, "planks", "Planks", SurfaceFamily::Wood, StepKind::Wood, "stone", true, 0.012f, 0.003f, {0.36f, 0.25f, 0.16f}, 0.80f, 0.0f, 0.60f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::Floorboards, "floorboards", "Floorboards", SurfaceFamily::Wood, StepKind::Wood, "stone", true, 0.005f, 0.001f, {0.32f, 0.21f, 0.13f}, 0.52f, 0.0f, 0.45f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::Parquet, "parquet", "Parquet", SurfaceFamily::Wood, StepKind::Wood, "stone", true, 0.004f, 0.001f, {0.42f, 0.28f, 0.15f}, 0.44f, 0.0f, 0.38f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::TreadPlate, "treadPlate", "Tread plate", SurfaceFamily::Metal, StepKind::Metal, "stone", true, 0.006f, 0.001f, {0.38f, 0.40f, 0.42f}, 0.42f, 0.86f, 0.05f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::Asphalt, "asphalt", "Poured asphalt", SurfaceFamily::Paved, StepKind::Asphalt, "asphalt", true, 0.006f, 0.002f, {0.16f, 0.16f, 0.17f}, 0.88f, 0.0f, 0.38f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::RammedEarth, "rammedEarth", "Rammed earth", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.015f, 0.018f, {0.41f, 0.32f, 0.23f}, 0.94f, 0.0f, 0.78f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Sand, "sand", "Sand", SurfaceFamily::Loose, StepKind::Sand, "earth", false, 0.030f, 0.032f, {0.64f, 0.54f, 0.38f}, 0.92f, 0.0f, 0.65f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::Tilth, "tilth", "Dug soil", SurfaceFamily::Loose, StepKind::Soil, "earth", false, 0.030f, 0.028f, {0.22f, 0.16f, 0.12f}, 0.96f, 0.0f, 0.92f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::Snow, "snow", "Snow", SurfaceFamily::Loose, StepKind::Snow, "snow", false, 0.045f, 0.060f, {0.82f, 0.85f, 0.89f}, 0.68f, 0.0f, 0.25f, false, false, false, ReactiveMaterial::Snow},

    // Masonry and paved (10)
    {GroundSurfaceId::WildCobbles, "wildCobbles", "Wild cobbles", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.029f, 0.016f, {0.43f, 0.40f, 0.37f}, 0.82f, 0.0f, 0.48f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Aggregate, "aggregate", "Exposed aggregate", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.012f, 0.004f, {0.44f, 0.41f, 0.37f}, 0.88f, 0.0f, 0.44f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::OldConcrete, "oldConcrete", "Stained concrete", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.007f, 0.012f, {0.42f, 0.42f, 0.40f}, 0.86f, 0.0f, 0.50f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::RoadSlabs, "roadSlabs", "Settled road slabs", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.026f, 0.018f, {0.44f, 0.44f, 0.42f}, 0.84f, 0.0f, 0.46f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Pavers, "pavers", "Interlocking pavers", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.011f, 0.006f, {0.32f, 0.31f, 0.29f}, 0.82f, 0.0f, 0.48f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::Clinker, "clinker", "Fired clinker", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.008f, 0.005f, {0.41f, 0.23f, 0.17f}, 0.79f, 0.0f, 0.52f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::PolygonSlabs, "polygonSlabs", "Polygonal slabs", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.014f, 0.012f, {0.35f, 0.33f, 0.30f}, 0.89f, 0.0f, 0.45f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::Terrazzo, "terrazzo", "Fine terrazzo", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.001f, 0.001f, {0.58f, 0.54f, 0.49f}, 0.58f, 0.0f, 0.20f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::LargeTerrazzo, "largeTerrazzo", "Large chip terrazzo", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.001f, 0.001f, {0.52f, 0.48f, 0.43f}, 0.21f, 0.0f, 0.14f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::RoadAsphalt, "roadAsphalt", "Repaired asphalt", SurfaceFamily::Paved, StepKind::Asphalt, "asphalt", true, 0.007f, 0.003f, {0.14f, 0.14f, 0.13f}, 0.88f, 0.0f, 0.38f, false, false, false, ReactiveMaterial::WetSand},

    // Country and wild ground (11)
    {GroundSurfaceId::Ballast, "ballast", "Crushed ballast", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.019f, 0.016f, {0.28f, 0.27f, 0.26f}, 0.96f, 0.0f, 0.55f, false, false, true, ReactiveMaterial::Sand},
    {GroundSurfaceId::Pebbles, "pebbles", "River pebbles", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.019f, 0.012f, {0.38f, 0.35f, 0.33f}, 0.74f, 0.0f, 0.35f, false, false, true, ReactiveMaterial::WetSand},
    {GroundSurfaceId::Desert, "desert", "Desert pavement", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.019f, 0.015f, {0.38f, 0.20f, 0.15f}, 0.96f, 0.0f, 0.62f, false, false, true, ReactiveMaterial::Sand},
    {GroundSurfaceId::Volcanic, "volcanic", "Volcanic gravel", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.026f, 0.055f, {0.15f, 0.13f, 0.13f}, 0.93f, 0.0f, 0.60f, false, false, true, ReactiveMaterial::Sand},
    {GroundSurfaceId::ForestFloor, "forestFloor", "Forest floor", SurfaceFamily::Living, StepKind::Soil, "earth", false, 0.022f, 0.018f, {0.20f, 0.15f, 0.09f}, 0.95f, 0.0f, 0.85f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::ForestTrack, "forestTrack", "Forest track", SurfaceFamily::Loose, StepKind::Mud, "earth", false, 0.028f, 0.045f, {0.24f, 0.19f, 0.14f}, 0.92f, 0.0f, 0.82f, false, true, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::Ploughed, "ploughed", "Ploughed field", SurfaceFamily::Loose, StepKind::Soil, "earth", false, 0.012f, 0.036f, {0.25f, 0.19f, 0.15f}, 0.96f, 0.0f, 0.90f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::Sown, "sown", "Seed drills", SurfaceFamily::Loose, StepKind::Soil, "earth", false, 0.012f, 0.014f, {0.19f, 0.15f, 0.12f}, 0.95f, 0.0f, 0.88f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::CrackedClay, "crackedClay", "Cracked clay", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.018f, 0.012f, {0.34f, 0.24f, 0.15f}, 0.94f, 0.0f, 0.86f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::Slush, "slush", "Slush", SurfaceFamily::Loose, StepKind::Snow, "snow", false, 0.020f, 0.024f, {0.54f, 0.56f, 0.58f}, 0.69f, 0.0f, 0.30f, false, false, false, ReactiveMaterial::Snow},
    {GroundSurfaceId::RuttedIce, "ruttedIce", "Rutted ice", SurfaceFamily::Loose, StepKind::Snow, "snow", false, 0.018f, 0.032f, {0.68f, 0.72f, 0.75f}, 0.40f, 0.0f, 0.15f, false, false, true, ReactiveMaterial::Snow},

    // Earth studies (16)
    {GroundSurfaceId::CurledMud, "curledMud", "Curled mud", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.022f, 0.018f, {0.27f, 0.19f, 0.13f}, 0.92f, 0.0f, 0.88f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::WashedSilt, "washedSilt", "Washed silt", SurfaceFamily::Loose, StepKind::Mud, "mud", false, 0.012f, 0.032f, {0.46f, 0.38f, 0.29f}, 0.64f, 0.0f, 0.93f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::IronMud, "ironMud", "Iron mud", SurfaceFamily::Loose, StepKind::Mud, "mud", false, 0.018f, 0.038f, {0.33f, 0.18f, 0.12f}, 0.72f, 0.0f, 0.94f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::ChurnedLoam, "churnedLoam", "Churned loam", SurfaceFamily::Loose, StepKind::Mud, "mud", false, 0.026f, 0.044f, {0.22f, 0.16f, 0.11f}, 0.89f, 0.0f, 0.92f, false, false, true, ReactiveMaterial::Mud},
    {GroundSurfaceId::DuneTrail, "duneTrail", "Wind ripples and prints", SurfaceFamily::Loose, StepKind::Sand, "earth", false, 0.024f, 0.038f, {0.68f, 0.56f, 0.39f}, 0.91f, 0.0f, 0.62f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::SlateScree, "slateScree", "Slate scree", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.024f, 0.030f, {0.24f, 0.25f, 0.27f}, 0.87f, 0.0f, 0.45f, false, false, true, ReactiveMaterial::Sand},
    {GroundSurfaceId::WindCrust, "windCrust", "Wind-cut crust", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.016f, 0.024f, {0.55f, 0.45f, 0.33f}, 0.90f, 0.0f, 0.70f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::HoneycombRock, "honeycombRock", "Honeycomb rock", SurfaceFamily::Loose, StepKind::Stone, "stone", true, 0.028f, 0.022f, {0.47f, 0.39f, 0.29f}, 0.88f, 0.0f, 0.56f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::RainPits, "rainPits", "Rain craters", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.014f, 0.012f, {0.42f, 0.34f, 0.25f}, 0.85f, 0.0f, 0.80f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::LavaRafts, "lavaRafts", "Fractured lava", SurfaceFamily::Loose, StepKind::Stone, "stone", true, 0.032f, 0.042f, {0.12f, 0.11f, 0.11f}, 0.91f, 0.0f, 0.48f, false, false, true, ReactiveMaterial::Sand},
    {GroundSurfaceId::AshStripes, "ashStripes", "Sorted black sand", SurfaceFamily::Loose, StepKind::Sand, "earth", false, 0.018f, 0.026f, {0.16f, 0.15f, 0.15f}, 0.89f, 0.0f, 0.58f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::SaltPan, "saltPan", "Salt crust", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.012f, 0.010f, {0.76f, 0.73f, 0.68f}, 0.84f, 0.0f, 0.50f, false, false, false, ReactiveMaterial::Sand},
    {GroundSurfaceId::WadiGravel, "wadiGravel", "Wadi pavement", SurfaceFamily::Loose, StepKind::Gravel, "earth", false, 0.020f, 0.022f, {0.51f, 0.42f, 0.32f}, 0.93f, 0.0f, 0.60f, false, false, true, ReactiveMaterial::Sand},
    {GroundSurfaceId::ClayRills, "clayRills", "Eroded clay", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.024f, 0.036f, {0.46f, 0.27f, 0.18f}, 0.91f, 0.0f, 0.84f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::HotEarth, "hotEarth", "Hot earth", SurfaceFamily::Loose, StepKind::Earth, "earth", false, 0.018f, 0.016f, {0.39f, 0.20f, 0.12f}, 0.90f, 0.0f, 0.82f, false, false, false, ReactiveMaterial::Mud},
    {GroundSurfaceId::DryingPool, "dryingPool", "Drying red clay", SurfaceFamily::Loose, StepKind::Mud, "mud", false, 0.020f, 0.028f, {0.49f, 0.21f, 0.11f}, 0.62f, 0.0f, 0.93f, false, false, false, ReactiveMaterial::Mud},

    // Ice terrace (1)
    {GroundSurfaceId::PuddleIce, "puddleIce", "Terraced puddle ice", SurfaceFamily::Paved, StepKind::Snow, "snow", true, 0.012f, 0.016f, {0.64f, 0.70f, 0.75f}, 0.18f, 0.0f, 0.12f, false, false, false, ReactiveMaterial::Snow},

    // Streets (3)
    {GroundSurfaceId::ZebraCrossing, "zebraCrossing", "Worn crossing", SurfaceFamily::Paved, StepKind::Asphalt, "asphalt", true, 0.012f, 0.042f, {0.17f, 0.16f, 0.16f}, 0.90f, 0.0f, 0.38f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::TramJunction, "tramJunction", "Tram junction", SurfaceFamily::Paved, StepKind::Asphalt, "asphalt", true, 0.012f, 0.039f, {0.18f, 0.17f, 0.16f}, 0.88f, 0.05f, 0.38f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::BrokenAsphalt, "brokenAsphalt", "Failed gutter", SurfaceFamily::Paved, StepKind::Asphalt, "asphalt", true, 0.012f, 0.035f, {0.16f, 0.15f, 0.15f}, 0.90f, 0.0f, 0.42f, false, false, false, ReactiveMaterial::Mud},

    // Inlays (2)
    {GroundSurfaceId::Encaustic, "encaustic", "Encaustic carpet", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.004f, 0.002f, {0.50f, 0.34f, 0.24f}, 0.47f, 0.0f, 0.25f, false, false, false, ReactiveMaterial::WetSand},
    {GroundSurfaceId::RomanMosaic, "romanMosaic", "Roman roundel", SurfaceFamily::Paved, StepKind::Stone, "stone", true, 0.004f, 0.012f, {0.46f, 0.38f, 0.28f}, 0.50f, 0.0f, 0.28f, false, false, false, ReactiveMaterial::Sand},
}};

} // namespace

std::size_t GetGroundSurfaceCount()
{
    return kCatalog.size();
}

const GroundSurfaceDescriptor& GetGroundSurface(std::size_t index)
{
    return kCatalog[std::min(index, kCatalog.size() - 1u)];
}

const GroundSurfaceDescriptor& GetGroundSurfaceById(GroundSurfaceId id)
{
    return GetGroundSurface(static_cast<std::size_t>(id));
}

const GroundSurfaceDescriptor* FindGroundSurfaceByName(std::string_view name)
{
    for (const auto& entry : kCatalog)
    {
        if (name == entry.Name)
            return &entry;
    }
    return nullptr;
}

SoilParameters GetSoilParameters(ReactiveMaterial material)
{
    // Exact constants from GroundsJS src/reactive/terrain.js.
    switch (material)
    {
    case ReactiveMaterial::Snow:
        return SoilParameters{0.46f, 0.08f, 0.54f, 0.76f, 0.093f, 3.25f, 0.089f, 14u};
    case ReactiveMaterial::Mud:
        return SoilParameters{0.155f, 0.91f, 0.38f, 0.68f, 0.41f, 1.46f, 0.065f, 16u};
    case ReactiveMaterial::Sand:
        return SoilParameters{0.124f, 0.04f, 0.63f, 0.52f, 0.69f, 0.61f, 0.19f, 35u};
    case ReactiveMaterial::WetSand:
        return SoilParameters{0.074f, 0.72f, 0.78f, 0.33f, 0.33f, 1.40f, 0.09f, 12u};
    default:
        return SoilParameters{0.46f, 0.08f, 0.54f, 0.76f, 0.093f, 3.25f, 0.089f, 14u};
    }
}

float EvaluateStaticSurfaceSwell(GroundSurfaceId id, float x, float z, uint32_t seed)
{
    const GroundSurfaceDescriptor& desc = GetGroundSurfaceById(id);
    switch (id)
    {
    case GroundSurfaceId::Ploughed:
    case GroundSurfaceId::Sown:
    {
        const float pitch = (id == GroundSurfaceId::Sown) ? 0.16f : 0.34f;
        const float warp = (id == GroundSurfaceId::Sown ? 0.015f : 0.15f) *
                           ValueNoise(x * 5.0f, z * 3.0f, seed + 81u);
        const float wave = std::cos(((x + warp) * 2.0f * kPi) / pitch);
        const float amp = (id == GroundSurfaceId::Sown) ? 0.006f : 0.027f;
        const float grit = (id == GroundSurfaceId::Sown ? 0.013f : 0.044f) *
                           (ValueNoise(x * 12.0f, z * 9.0f, seed + 13u) - 0.5f);
        return amp * wave + grit;
    }
    case GroundSurfaceId::Sand:
    case GroundSurfaceId::DuneTrail:
    case GroundSurfaceId::AshStripes:
    {
        const float warp = 0.25f * ValueNoise(x * 0.8f, z * 0.8f, seed + 19u);
        const float ripple = std::sin((x * 1.0f + z * 0.28f + warp) * 18.0f);
        const float drift = 0.032f * (ValueNoise(x * 0.45f, z * 0.35f, seed + 7u) - 0.5f);
        return drift + desc.SwellAmplitude * 0.35f * ripple;
    }
    case GroundSurfaceId::ForestTrack:
    case GroundSurfaceId::CartTrack:
    {
        // Twin wheel ruts at 1.38 m gauge with raised shoulders.
        const float across = std::abs(x + 0.046f * std::sin(z * 1.7f) +
                                      0.043f * (ValueNoise(x * 3.0f, z * 3.0f, seed + 45u) - 0.5f)) -
                             0.69f;
        const float rut = (std::abs(across) > 0.314f)
                              ? 0.0f
                              : 1.0f - Smoothstep(0.067f, 0.195f + 0.118f * ValueNoise(x * 2.0f, z * 3.0f, seed + 87u),
                                                  std::abs(across));
        const float shoulder = 4.0f * rut * (1.0f - rut);
        return 0.012f * (ValueNoise(x * 9.0f, z * 11.0f, seed + 15u) - 0.5f) -
               (0.036f + 0.016f * ValueNoise(x * 2.0f, z, seed + 39u)) * rut +
               0.033f * shoulder * (0.49f + ValueNoise(x * 11.0f, z * 14.0f, seed + 54u));
    }
    case GroundSurfaceId::RuttedIce:
    {
        const float margin = std::abs(x + 0.052f * std::sin(z * 1.73f)) - 0.39f +
                             0.24f * (ValueNoise(x * 5.0f, z * 5.0f, seed + 103u) - 0.5f);
        return -0.014f + Smoothstep(-0.094f, 0.088f, margin) *
                             (0.014f + 0.018f * ValueNoise(x * 14.0f, z * 14.0f, seed + 71u) +
                              Smoothstep(0.03f, 0.24f, margin) * 0.03f * ValueNoise(x * 1.4f, z * 1.2f, seed + 99u));
    }
    case GroundSurfaceId::WashedSilt:
    case GroundSurfaceId::ClayRills:
    {
        const float channel = x + 0.74f * std::sin(z * 0.64f) + 0.5f * std::sin(x * 0.57f + z * 0.38f);
        const float cut = 1.0f - Smoothstep(0.18f, 0.95f, std::abs(channel));
        return desc.SwellAmplitude * (ValueNoise(x * 1.6f, z * 0.7f, seed + 776u) - 0.5f) - 0.025f * cut;
    }
    case GroundSurfaceId::IronMud:
    case GroundSurfaceId::DryingPool:
    {
        const float basin = std::hypot(x * 0.78f, z * 0.53f) + 0.24f * (ValueNoise(x * 1.8f, z * 1.8f, seed + 821u) - 0.5f);
        return -0.034f + 0.052f * Smoothstep(0.28f, 0.65f, basin) +
               0.018f * (ValueNoise(x * 7.0f, z * 7.0f, seed + 825u) - 0.5f);
    }
    case GroundSurfaceId::Volcanic:
    case GroundSurfaceId::LavaRafts:
    {
        const float u = 1.63f * x + 0.57f * z;
        const float v = 1.63f * z - 0.57f * x;
        const float broad = 0.54f * ValueNoise(u, v, seed + 610u) +
                            0.32f * ValueNoise(5.0f * x, 5.0f * z, seed + 609u) +
                            0.14f * ValueNoise(21.0f * x, 21.0f * z, seed + 608u);
        return desc.SwellAmplitude * (broad - 0.5f);
    }
    case GroundSurfaceId::RoadSlabs:
    case GroundSurfaceId::OldConcrete:
    case GroundSurfaceId::Slabs:
    {
        const float u = (x + 0.122f) / 1.48f;
        const float v = (z - 0.077f) / 2.38f;
        const int32_t i = static_cast<int32_t>(std::floor(u));
        const int32_t j = static_cast<int32_t>(std::floor(v));
        const float a = u - static_cast<float>(i) - 0.5f;
        const float b = v - static_cast<float>(j) - 0.5f;
        const float tilt = Hash01(i, j, seed + 630u) - 0.5f;
        const float roll = Hash01(i, j, seed + 631u) - 0.5f;
        const float edge = std::min((0.5f - std::abs(a)) * 1.48f, (0.5f - std::abs(b)) * 2.38f);
        const float lip = 1.0f - Smoothstep(0.002f, 0.054f, edge);
        return desc.SwellAmplitude * (tilt * a + roll * b) - desc.ReliefMeters * 0.45f * lip;
    }
    case GroundSurfaceId::Cobbles:
    case GroundSurfaceId::WildCobbles:
    case GroundSurfaceId::Pavers:
    {
        const float cellX = std::fmod(std::abs(x), 0.18f);
        const float cellZ = std::fmod(std::abs(z), 0.14f);
        const float edge = std::min(std::min(cellX, 0.18f - cellX), std::min(cellZ, 0.14f - cellZ));
        const float crown = Smoothstep(0.0f, 0.025f, edge);
        return desc.SwellAmplitude * (ValueNoise(x * 1.2f, z * 1.2f, seed + 74u) - 0.5f) -
               desc.ReliefMeters * 0.35f * (1.0f - crown);
    }
    default:
    {
        const float n0 = ValueNoise(x * 0.42f, z * 0.42f, seed + 11u) - 0.5f;
        const float n1 = ValueNoise(x * 1.65f, z * 1.65f, seed + 29u) - 0.5f;
        const float n2 = ValueNoise(x * 5.2f, z * 5.2f, seed + 47u) - 0.5f;
        return desc.SwellAmplitude * (0.60f * n0 + 0.28f * n1 + 0.12f * n2);
    }
    }
}

} // namespace GameEngine::GroundsJs
