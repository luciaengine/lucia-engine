#include "KonstruktCatalog.h"

#include <array>
#include <cctype>

namespace GameEngine::KonstruktJs
{
namespace
{

constexpr StructurePreset MakePreset(
    StructureKind kind,
    const char* key,
    const char* displayName,
    StructureFamily family,
    float length,
    float width,
    float height,
    float bay,
    bool supportsWater,
    uint32_t hexRgb,
    float roughness = 0.80f,
    float metallic = 0.0f)
{
    const float r = static_cast<float>((hexRgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((hexRgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(hexRgb & 0xFFu) / 255.0f;
    return StructurePreset{
        kind, key, displayName, family, length, width, height, bay,
        supportsWater, true, r, g, b, roughness, metallic};
}

constexpr std::array<StructurePreset, static_cast<std::size_t>(StructureKind::Count)> kCatalog = {{
    // 20 Workshop structures (upstream/workshop/index.js)
    MakePreset(StructureKind::RainBarrel, "rainBarrel", "Rain Barrel", StructureFamily::Garden, 0.85f, 0.65f, 0.95f, 0.85f, false, 0x7b5638u, 0.78f, 0.0f),
    MakePreset(StructureKind::CompostBin, "compostBin", "Compost Bin", StructureFamily::Garden, 1.4f, 1.1f, 0.9f, 1.4f, false, 0x8f6b48u, 0.84f, 0.0f),
    MakePreset(StructureKind::Clothesline, "clothesline", "Clothesline", StructureFamily::Garden, 4.5f, 0.9f, 2.05f, 4.5f, false, 0x9b7a56u, 0.80f, 0.0f),
    MakePreset(StructureKind::RoseArch, "roseArch", "Rose Arch", StructureFamily::Timber, 1.8f, 0.8f, 2.4f, 1.8f, false, 0x4b5c49u, 0.62f, 0.25f),
    MakePreset(StructureKind::Pavilion, "pavilion", "Pavilion", StructureFamily::Timber, 4.2f, 3.4f, 2.8f, 2.1f, true, 0xa47c52u, 0.82f, 0.0f),
    MakePreset(StructureKind::ShadeSail, "shadeSail", "Shade Sail", StructureFamily::Garden, 4.5f, 3.6f, 2.85f, 4.5f, false, 0xbfb29du, 0.90f, 0.0f),
    MakePreset(StructureKind::RaisedBed, "raisedBed", "Raised Bed", StructureFamily::Garden, 2.8f, 1.2f, 0.52f, 1.4f, false, 0x9e724au, 0.84f, 0.0f),
    MakePreset(StructureKind::Planter, "planter", "Planter", StructureFamily::Garden, 1.6f, 0.65f, 0.62f, 1.6f, false, 0x9e724au, 0.84f, 0.0f),
    MakePreset(StructureKind::PoolCoping, "poolCoping", "Pool Coping", StructureFamily::Pool, 6.0f, 3.4f, 0.14f, 1.2f, true, 0xcfc4aeu, 0.72f, 0.0f),
    MakePreset(StructureKind::Pool, "pool", "Swimming Pool", StructureFamily::Pool, 8.0f, 3.8f, 1.65f, 1.6f, true, 0x8bb6b3u, 0.34f, 0.0f),
    MakePreset(StructureKind::Bench, "bench", "Garden Bench", StructureFamily::Garden, 1.8f, 0.56f, 0.84f, 1.8f, false, 0xa67c50u, 0.78f, 0.0f),
    MakePreset(StructureKind::Table, "table", "Garden Table", StructureFamily::Garden, 2.2f, 0.92f, 0.75f, 2.2f, false, 0xa67c50u, 0.78f, 0.0f),
    MakePreset(StructureKind::Parasol, "parasol", "Parasol", StructureFamily::Garden, 2.6f, 2.6f, 2.55f, 2.6f, false, 0xc6b69du, 0.88f, 0.0f),
    MakePreset(StructureKind::Lounge, "lounge", "Sun Lounge", StructureFamily::Garden, 2.0f, 0.74f, 0.72f, 2.0f, false, 0xb68d60u, 0.80f, 0.0f),
    MakePreset(StructureKind::PlayTower, "playTower", "Play Tower", StructureFamily::Playground, 1.8f, 1.8f, 2.8f, 1.8f, false, 0xb88652u, 0.82f, 0.0f),
    MakePreset(StructureKind::Ladder, "ladder", "Ladder", StructureFamily::Playground, 1.6f, 0.54f, 1.5f, 0.3f, false, 0xb48454u, 0.80f, 0.0f),
    MakePreset(StructureKind::ClimbingNet, "climbingNet", "Climbing Net", StructureFamily::Playground, 2.2f, 1.4f, 1.8f, 0.35f, false, 0x9e825au, 0.88f, 0.0f),
    MakePreset(StructureKind::Slide, "slide", "Slide", StructureFamily::Playground, 2.8f, 0.62f, 1.45f, 1.4f, false, 0xa8644cu, 0.42f, 0.05f),
    MakePreset(StructureKind::BalanceBeam, "balanceBeam", "Balance Beam", StructureFamily::Playground, 3.4f, 0.28f, 0.42f, 1.7f, false, 0xb48858u, 0.82f, 0.0f),
    MakePreset(StructureKind::Sandbox, "sandbox", "Sandbox", StructureFamily::Playground, 2.4f, 2.4f, 0.32f, 1.2f, false, 0xc8a475u, 0.86f, 0.0f),

    // 88 Structural & site generators (upstream/structure.js)
    MakePreset(StructureKind::Rotunda, "rotunda", "Rotunda", StructureFamily::Masonry, 5.2f, 5.2f, 4.2f, 2.0f, false, 0xc5bca9u, 0.78f, 0.0f),
    MakePreset(StructureKind::Basin, "basin", "Stone Basin", StructureFamily::Pool, 3.2f, 2.2f, 0.72f, 1.6f, true, 0x99958cu, 0.76f, 0.0f),
    MakePreset(StructureKind::RadialSteps, "radialSteps", "Radial Steps", StructureFamily::Masonry, 4.8f, 3.6f, 1.1f, 1.2f, false, 0xb9b09fu, 0.82f, 0.0f),
    MakePreset(StructureKind::TerraceStairs, "terraceStairs", "Terrace Stairs", StructureFamily::Masonry, 4.2f, 2.6f, 1.6f, 1.4f, false, 0xb3aa98u, 0.82f, 0.0f),
    MakePreset(StructureKind::GardenPortal, "gardenPortal", "Garden Portal", StructureFamily::Masonry, 3.2f, 0.9f, 2.9f, 1.6f, false, 0xbdb3a0u, 0.80f, 0.0f),
    MakePreset(StructureKind::ArborGate, "arborGate", "Arbor Gate", StructureFamily::Timber, 1.9f, 0.85f, 2.45f, 1.9f, false, 0xa47c54u, 0.82f, 0.0f),
    MakePreset(StructureKind::EstateFence, "estateFence", "Estate Fence", StructureFamily::Fence, 8.0f, 0.24f, 1.5f, 2.0f, false, 0x45494bu, 0.56f, 0.62f),
    MakePreset(StructureKind::YardFence, "yardFence", "Yard Fence", StructureFamily::Fence, 8.0f, 0.18f, 1.25f, 2.0f, false, 0xb38a5du, 0.83f, 0.0f),
    MakePreset(StructureKind::VineArbor, "vineArbor", "Vine Arbor", StructureFamily::Timber, 5.0f, 1.8f, 2.45f, 2.0f, false, 0x9b744du, 0.82f, 0.0f),
    MakePreset(StructureKind::WireTrellis, "wireTrellis", "Wire Trellis", StructureFamily::Timber, 6.0f, 0.22f, 2.1f, 2.0f, false, 0x868a8du, 0.52f, 0.68f),
    MakePreset(StructureKind::BedEdge, "bedEdge", "Bed Edge", StructureFamily::Garden, 5.0f, 0.16f, 0.24f, 1.25f, false, 0x8b6745u, 0.84f, 0.0f),
    MakePreset(StructureKind::Arcade, "arcade", "Stone Arcade", StructureFamily::Masonry, 9.0f, 1.4f, 3.6f, 2.8f, false, 0xc2b8a3u, 0.80f, 0.0f),
    MakePreset(StructureKind::VineyardWall, "vineyardWall", "Vineyard Wall", StructureFamily::Masonry, 8.0f, 0.55f, 1.4f, 2.0f, false, 0xb1a690u, 0.84f, 0.0f),
    MakePreset(StructureKind::Balustrade, "balustrade", "Balustrade", StructureFamily::Masonry, 7.0f, 0.36f, 1.02f, 2.2f, false, 0xc6beacu, 0.78f, 0.0f),
    MakePreset(StructureKind::TerraceRail, "terraceRail", "Terrace Rail", StructureFamily::Masonry, 7.0f, 0.26f, 0.98f, 1.8f, false, 0x8f8c84u, 0.64f, 0.30f),
    MakePreset(StructureKind::DryStone, "dryStone", "Dry Stone Wall", StructureFamily::Masonry, 8.0f, 0.58f, 1.05f, 1.6f, false, 0x9b978du, 0.88f, 0.0f),
    MakePreset(StructureKind::Gabion, "gabion", "Gabion Wall", StructureFamily::Masonry, 7.0f, 0.65f, 1.15f, 1.5f, false, 0x8d8e8au, 0.86f, 0.15f),
    MakePreset(StructureKind::Boulders, "boulders", "Boulder Row", StructureFamily::Masonry, 6.5f, 0.9f, 0.75f, 1.2f, false, 0x8b867du, 0.90f, 0.0f),
    MakePreset(StructureKind::Polygonal, "polygonal", "Polygonal Wall", StructureFamily::Masonry, 8.0f, 0.52f, 1.2f, 1.8f, false, 0xa29a8au, 0.86f, 0.0f),
    MakePreset(StructureKind::CourtWall, "courtWall", "Court Wall", StructureFamily::Masonry, 9.0f, 0.48f, 1.85f, 2.4f, false, 0xbcb3a1u, 0.82f, 0.0f),
    MakePreset(StructureKind::DeadHedge, "deadHedge", "Dead Hedge", StructureFamily::Wildwood, 7.5f, 0.65f, 1.15f, 1.2f, false, 0x776249u, 0.92f, 0.0f),
    MakePreset(StructureKind::Wattle, "wattle", "Wattle Fence", StructureFamily::Wildwood, 7.0f, 0.16f, 1.05f, 1.4f, false, 0x8b6c46u, 0.90f, 0.0f),
    MakePreset(StructureKind::Hurdle, "hurdle", "Willow Hurdle", StructureFamily::Wildwood, 6.0f, 0.14f, 1.15f, 1.8f, false, 0x93714au, 0.89f, 0.0f),
    MakePreset(StructureKind::LivingWillow, "livingWillow", "Living Willow", StructureFamily::Wildwood, 7.5f, 0.28f, 1.35f, 1.5f, false, 0x6c7c48u, 0.86f, 0.0f),
    MakePreset(StructureKind::Fascine, "fascine", "Bank Fascine", StructureFamily::Wildwood, 7.5f, 0.42f, 0.55f, 1.5f, true, 0x745f47u, 0.92f, 0.0f),
    MakePreset(StructureKind::ArchBridge, "archBridge", "Arch Bridge", StructureFamily::Bridge, 7.5f, 1.55f, 1.16f, 1.2f, true, 0xab8257u, 0.82f, 0.0f),
    MakePreset(StructureKind::SuspensionBridge, "suspensionBridge", "Suspension Bridge", StructureFamily::Bridge, 9.0f, 1.25f, 2.45f, 0.7f, true, 0x9c7850u, 0.80f, 0.08f),
    MakePreset(StructureKind::SteppingLogs, "steppingLogs", "Stepping Logs", StructureFamily::Bridge, 6.0f, 0.42f, 0.35f, 0.56f, true, 0x8d6c4cu, 0.88f, 0.0f),
    MakePreset(StructureKind::RopeRail, "ropeRail", "Rope Rail", StructureFamily::Bridge, 7.0f, 0.18f, 1.05f, 1.6f, false, 0xa28862u, 0.88f, 0.0f),
    MakePreset(StructureKind::ShoreRamp, "shoreRamp", "Shore Ramp", StructureFamily::Bridge, 4.5f, 1.4f, 0.9f, 1.2f, true, 0xa37e56u, 0.83f, 0.0f),
    MakePreset(StructureKind::Revetment, "revetment", "Timber Revetment", StructureFamily::Bridge, 8.0f, 0.42f, 1.25f, 1.2f, true, 0x836243u, 0.86f, 0.0f),
    MakePreset(StructureKind::Culvert, "culvert", "Box Culvert", StructureFamily::Bridge, 5.5f, 3.2f, 1.45f, 1.8f, true, 0x9a968eu, 0.84f, 0.0f),
    MakePreset(StructureKind::TimberBridge, "timberBridge", "Covered Timber Bridge", StructureFamily::Bridge, 8.5f, 2.1f, 3.2f, 1.7f, true, 0x9b724bu, 0.83f, 0.0f),
    MakePreset(StructureKind::Plaza, "plaza", "Courtyard Plaza", StructureFamily::Path, 8.0f, 8.0f, 0.14f, 1.6f, false, 0xb6ae9fu, 0.80f, 0.0f),
    MakePreset(StructureKind::Vault, "vault", "Masonry Vault & Sluice", StructureFamily::Bridge, 5.6f, 2.8f, 2.1f, 1.8f, true, 0x9e988cu, 0.84f, 0.0f),
    MakePreset(StructureKind::Labyrinth, "labyrinth", "Stone Labyrinth", StructureFamily::Masonry, 8.0f, 8.0f, 0.25f, 1.0f, false, 0xb0a899u, 0.84f, 0.0f),
    MakePreset(StructureKind::BondedWall, "bondedWall", "Bonded Wall", StructureFamily::Masonry, 6.0f, 0.48f, 0.85f, 1.5f, false, 0xb28a6cu, 0.82f, 0.0f),
    MakePreset(StructureKind::Gazebo, "gazebo", "Garden Gazebo", StructureFamily::Timber, 4.4f, 4.4f, 3.4f, 2.2f, false, 0x9f7850u, 0.82f, 0.0f),
    MakePreset(StructureKind::StonePath, "stonePath", "Stone Path & Rill", StructureFamily::Path, 8.0f, 1.4f, 0.14f, 0.8f, true, 0xa6a094u, 0.80f, 0.0f),
    MakePreset(StructureKind::PlayFrame, "playFrame", "Play Frame", StructureFamily::Playground, 4.2f, 2.0f, 2.25f, 2.0f, false, 0xb2804eu, 0.82f, 0.0f),
    MakePreset(StructureKind::Shelter, "shelter", "Timber Shelter", StructureFamily::Timber, 6.0f, 2.8f, 2.75f, 2.0f, false, 0x99734cu, 0.82f, 0.0f),
    MakePreset(StructureKind::Greenhouse, "greenhouse", "Greenhouse", StructureFamily::Timber, 5.5f, 2.8f, 2.75f, 1.4f, false, 0x5c6763u, 0.38f, 0.20f),
    MakePreset(StructureKind::WaterMill, "waterMill", "Water Mill", StructureFamily::Timber, 6.5f, 4.2f, 3.8f, 2.0f, true, 0x8e6945u, 0.83f, 0.0f),
    MakePreset(StructureKind::Pergola, "pergola", "Pergola", StructureFamily::Timber, 7.8f, 2.2f, 2.5f, 2.6f, false, 0xb28759u, 0.82f, 0.0f),
    MakePreset(StructureKind::Trellis, "trellis", "Trellis", StructureFamily::Timber, 5.5f, 0.35f, 2.1f, 1.8f, false, 0xa98055u, 0.83f, 0.0f),
    MakePreset(StructureKind::Boardwalk, "boardwalk", "Boardwalk", StructureFamily::Timber, 8.0f, 1.6f, 0.55f, 1.6f, true, 0xa27b52u, 0.83f, 0.0f),
    MakePreset(StructureKind::Stairs, "stairs", "Timber Stairs", StructureFamily::Timber, 4.5f, 1.4f, 1.6f, 1.5f, false, 0xa37a50u, 0.83f, 0.0f),
    MakePreset(StructureKind::Wall, "wall", "Masonry Wall", StructureFamily::Masonry, 8.0f, 0.45f, 1.35f, 2.0f, false, 0xb2aba0u, 0.84f, 0.0f),
    MakePreset(StructureKind::Paving, "paving", "Paving Field", StructureFamily::Path, 6.5f, 3.2f, 0.1f, 0.8f, false, 0xa9a398u, 0.82f, 0.0f),
    MakePreset(StructureKind::StoneStairs, "stoneStairs", "Stone Stairs", StructureFamily::Masonry, 4.2f, 1.6f, 1.35f, 1.4f, false, 0xaba498u, 0.83f, 0.0f),
    MakePreset(StructureKind::Platform, "platform", "Stone Platform", StructureFamily::Masonry, 5.0f, 3.5f, 0.65f, 1.6f, false, 0xb0a99du, 0.82f, 0.0f),
    MakePreset(StructureKind::Ramp, "ramp", "Stone Ramp", StructureFamily::Masonry, 5.5f, 1.8f, 0.9f, 1.8f, false, 0xa8a196u, 0.83f, 0.0f),
    MakePreset(StructureKind::Hillside, "hillside", "Hillside Retaining Wall", StructureFamily::Masonry, 8.0f, 0.72f, 1.75f, 2.0f, false, 0x999287u, 0.86f, 0.0f),
    MakePreset(StructureKind::Stepping, "stepping", "Stepping Stones", StructureFamily::Path, 6.5f, 0.7f, 0.08f, 0.65f, false, 0xa49f96u, 0.86f, 0.0f),
    MakePreset(StructureKind::Edging, "edging", "Stone Edging", StructureFamily::Path, 7.0f, 0.18f, 0.2f, 0.7f, false, 0x9f9a90u, 0.86f, 0.0f),
    MakePreset(StructureKind::Road, "road", "Road", StructureFamily::Path, 10.0f, 3.4f, 0.18f, 2.0f, false, 0x676a6du, 0.86f, 0.0f),
    MakePreset(StructureKind::RoadJunction, "roadJunction", "Road Junction", StructureFamily::Path, 10.0f, 5.2f, 0.18f, 2.5f, false, 0x676a6du, 0.86f, 0.0f),
    MakePreset(StructureKind::Roundabout, "roundabout", "Roundabout", StructureFamily::Path, 12.0f, 12.0f, 0.2f, 2.5f, false, 0x6d7072u, 0.85f, 0.0f),
    MakePreset(StructureKind::Driveway, "driveway", "Driveway", StructureFamily::Path, 9.0f, 2.6f, 0.12f, 1.8f, false, 0x8d8980u, 0.84f, 0.0f),
    MakePreset(StructureKind::Drain, "drain", "Channel Drain", StructureFamily::Path, 7.0f, 0.32f, 0.18f, 1.0f, true, 0x666a6cu, 0.62f, 0.35f),
    MakePreset(StructureKind::Worm, "worm", "Worm Fence", StructureFamily::Fence, 9.0f, 0.65f, 1.25f, 2.25f, false, 0xa27e57u, 0.86f, 0.0f),
    MakePreset(StructureKind::Stake, "stake", "Stake & Rider Fence", StructureFamily::Fence, 9.0f, 0.72f, 1.35f, 2.25f, false, 0x9b7750u, 0.86f, 0.0f),
    MakePreset(StructureKind::PostRail, "post-rail", "Post & Rail Fence", StructureFamily::Fence, 10.0f, 0.22f, 1.15f, 2.5f, false, 0xb08659u, 0.85f, 0.0f),
    MakePreset(StructureKind::Skigard, "skigard", "Skigard Fence", StructureFamily::Fence, 9.0f, 0.38f, 1.2f, 2.25f, false, 0x8f6f4cu, 0.87f, 0.0f),
    MakePreset(StructureKind::Hybrid, "hybrid", "Hybrid Fence", StructureFamily::Fence, 9.0f, 0.45f, 1.25f, 2.25f, false, 0x9e7a52u, 0.86f, 0.0f),
    MakePreset(StructureKind::Chestnut, "chestnut", "Chestnut Pale Fence", StructureFamily::Fence, 8.5f, 0.14f, 1.1f, 2.0f, false, 0x9e7b54u, 0.86f, 0.0f),
    MakePreset(StructureKind::Palisade, "palisade", "Palisade", StructureFamily::Fence, 8.0f, 0.2f, 1.45f, 1.2f, false, 0x8e6b46u, 0.87f, 0.0f),
    MakePreset(StructureKind::Picket, "picket", "Picket Fence", StructureFamily::Fence, 8.0f, 0.14f, 1.1f, 2.0f, false, 0xcbb08eu, 0.78f, 0.0f),
    MakePreset(StructureKind::Pointed, "pointed", "Pointed Picket Fence", StructureFamily::Fence, 8.0f, 0.14f, 1.2f, 2.0f, false, 0xc0a07au, 0.80f, 0.0f),
    MakePreset(StructureKind::Privacy, "privacy", "Privacy Fence", StructureFamily::Fence, 8.0f, 0.16f, 1.85f, 2.0f, false, 0xa47c54u, 0.83f, 0.0f),
    MakePreset(StructureKind::Ranch, "ranch", "Ranch Fence", StructureFamily::Fence, 10.0f, 0.18f, 1.25f, 2.4f, false, 0xa8825au, 0.84f, 0.0f),
    MakePreset(StructureKind::Rope, "rope", "Rope Fence", StructureFamily::Fence, 8.0f, 0.16f, 0.95f, 2.0f, false, 0xa48a62u, 0.88f, 0.0f),
    MakePreset(StructureKind::Cross, "cross", "Cross-Rail Fence", StructureFamily::Fence, 8.0f, 0.16f, 1.15f, 2.0f, false, 0xad865cu, 0.84f, 0.0f),
    MakePreset(StructureKind::Horizontal, "horizontal", "Horizontal Slat Fence", StructureFamily::Fence, 8.0f, 0.16f, 1.5f, 2.0f, false, 0x9b744du, 0.82f, 0.0f),
    MakePreset(StructureKind::Hedge, "hedge", "Trimmed Hedge", StructureFamily::Wildwood, 8.0f, 0.65f, 1.25f, 2.0f, false, 0x4f662fu, 0.86f, 0.0f),

    // River bank constructions (6), ancient remains (4), and historical machines (3)
    MakePreset(StructureKind::ShipMill, "shipMill", "Ship Mill", StructureFamily::Bridge, 14.0f, 6.5f, 4.5f, 3.5f, true, 0x8e6945u, 0.83f, 0.0f),
    MakePreset(StructureKind::RuinBridge, "ruinBridge", "Ruin Bridge", StructureFamily::Bridge, 52.0f, 5.0f, 6.0f, 8.0f, true, 0x9a9285u, 0.86f, 0.0f),
    MakePreset(StructureKind::Quay, "quay", "Quay Wall", StructureFamily::Masonry, 10.0f, 3.2f, 2.2f, 2.5f, true, 0x9d988eu, 0.84f, 0.0f),
    MakePreset(StructureKind::LandingStage, "landingStage", "Landing Stage", StructureFamily::Bridge, 8.0f, 2.6f, 1.4f, 2.0f, true, 0x8f6b47u, 0.84f, 0.0f),
    MakePreset(StructureKind::Weir, "weir", "Timber Weir", StructureFamily::Bridge, 7.5f, 2.2f, 1.6f, 2.45f, true, 0x846546u, 0.85f, 0.0f),
    MakePreset(StructureKind::FishWeir, "fishWeir", "Fish Weir", StructureFamily::Wildwood, 6.5f, 2.4f, 1.35f, 1.4f, true, 0x7d6548u, 0.90f, 0.0f),
    MakePreset(StructureKind::FallenCapital, "fallenCapital", "Fallen Capital", StructureFamily::Masonry, 5.5f, 3.0f, 1.4f, 2.75f, false, 0xc2b9a7u, 0.85f, 0.0f),
    MakePreset(StructureKind::ColumnDrum, "columnDrum", "Column Drum", StructureFamily::Masonry, 5.0f, 2.4f, 1.2f, 2.5f, false, 0xc0b6a4u, 0.85f, 0.0f),
    MakePreset(StructureKind::Entablature, "entablature", "Entablature", StructureFamily::Masonry, 7.5f, 2.6f, 1.8f, 2.5f, false, 0xc5bba8u, 0.85f, 0.0f),
    MakePreset(StructureKind::ArchSpringer, "archSpringer", "Arch Springer", StructureFamily::Masonry, 5.5f, 2.2f, 2.7f, 2.75f, false, 0xbdb3a0u, 0.85f, 0.0f),
    MakePreset(StructureKind::TreadwheelCrane, "treadwheelCrane", "Treadwheel Crane", StructureFamily::Timber, 7.2f, 3.6f, 4.8f, 2.4f, false, 0x99734cu, 0.82f, 0.0f),
    MakePreset(StructureKind::LineShaft, "lineShaft", "Line Shaft", StructureFamily::Timber, 9.6f, 3.2f, 2.6f, 3.2f, true, 0x8f6b47u, 0.82f, 0.0f),
    MakePreset(StructureKind::HouseHoist, "houseHoist", "House Hoist", StructureFamily::Timber, 7.0f, 3.8f, 4.6f, 2.3f, false, 0x95704au, 0.82f, 0.0f),
}};

bool EqualsIgnoreCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

} // namespace

std::span<const StructurePreset> GetStructureCatalog()
{
    return kCatalog;
}

std::size_t GetPresetCount()
{
    return kCatalog.size();
}

const StructurePreset& GetPreset(StructureKind kind)
{
    const std::size_t index = static_cast<std::size_t>(kind);
    if (index < kCatalog.size())
        return kCatalog[index];
    return kCatalog[static_cast<std::size_t>(StructureKind::Pergola)];
}

const StructurePreset* FindPresetByKey(std::string_view key)
{
    for (const StructurePreset& entry : kCatalog)
    {
        if (EqualsIgnoreCase(entry.Key, key))
            return &entry;
    }
    return nullptr;
}

const char* GetFamilyName(StructureFamily family)
{
    switch (family)
    {
    case StructureFamily::Fence: return "Fence";
    case StructureFamily::Timber: return "Timber";
    case StructureFamily::Bridge: return "Bridge";
    case StructureFamily::Pool: return "Pool";
    case StructureFamily::Playground: return "Playground";
    case StructureFamily::Masonry: return "Masonry";
    case StructureFamily::Path: return "Path";
    case StructureFamily::Garden: return "Garden";
    case StructureFamily::Wildwood: return "Wildwood";
    default: return "Unknown";
    }
}

std::size_t CountPresetsInFamily(StructureFamily family)
{
    std::size_t count = 0u;
    for (const StructurePreset& entry : kCatalog)
    {
        if (entry.Family == family)
            ++count;
    }
    return count;
}

} // namespace GameEngine::KonstruktJs
