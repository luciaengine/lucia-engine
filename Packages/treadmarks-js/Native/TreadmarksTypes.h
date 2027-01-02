#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace GameEngine::Treadmarks
{

enum class SurfaceKind : std::uint8_t
{
    Asphalt = 0,
    Snow = 1,
    Clay = 2,
    Dust = 3,
    Leaves = 4,
    Puddle = 5,
};

enum class ContactKind : std::uint8_t
{
    Foot = 0,
    Tyre = 1,
    Sphere = 2,
    Blade = 3,
};

enum class SoleProfile : std::uint8_t
{
    Boot = 0,
    Barefoot = 1,
    Paw = 2,
    Hoof = 3,
    Sledge = 4,
};

enum class TyreTread : std::uint8_t
{
    Truck = 0,
    Van = 1,
    Bike = 2,
    Smooth = 3,
};

struct TreadmarksConfig
{
    SurfaceKind Kind = SurfaceKind::Snow;
    float CellSize = 0.02f;       // metres per grid cell
    std::uint32_t Resolution = 128u;
    std::uint32_t Levels = 2u;    // cascade levels
    float MaxSink = 0.095f;       // metres
    float Wetness = 0.0f;         // 0..1 (puddle / wet clay)
    float SnowCohesion = 0.54f;   // 0..1
    float SnowDensity = 143.0f;   // kg/m^3
    float LeafRecoverySec = 7.0f;
    float WeatherRefillRate = 0.0f;
    std::uint32_t Seed = 17u;
};

struct ContactSample
{
    ContactKind Kind = ContactKind::Tyre;
    SoleProfile Sole = SoleProfile::Boot;
    TyreTread Tread = TyreTread::Truck;
    float X = 0.0f;
    float Z = 0.0f;
    float FromX = 0.0f;
    float FromZ = 0.0f;
    bool HasFrom = false;
    float DirX = 0.0f;
    float DirZ = -1.0f;
    float Width = 0.0f;   // 0 => profile default
    float Length = 0.0f;  // 0 => profile default
    float Pressure = 1.0f;
    float Speed = 1.5f;
    float Slip = 0.0f;
    float Steer = 0.0f;
    float Impact = 0.0f;
    int Side = 1; // -1 left, +1 right
};

struct SurfaceSample
{
    float HeightOffset = 0.0f; // signed displacement (negative = rut, positive = rim)
    float SinkDepth = 0.0f;    // positive depression depth in metres
    float RimHeight = 0.0f;    // positive displaced ridge height in metres
    float Compaction = 0.0f;   // 0..1
    float Moisture = 0.0f;     // 0..1
    float MarkIntensity = 0.0f;// 0..1 rubber/mud transfer
    float LeafCover = 1.0f;    // 0..1 remaining leaf cover
    float WaterDepth = 0.0f;   // metres of standing water in depression
};

struct RippleRing
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float Age = 0.0f;
    float Energy = 0.0f;
    float Radius = 0.046f;
    bool Active = false;
};

struct EjectaParticle
{
    std::array<float, 3> Position{0.0f, 0.0f, 0.0f};
    std::array<float, 3> Velocity{0.0f, 0.0f, 0.0f};
    float Age = 0.0f;
    float Lifetime = 0.6f;
    float Size = 0.015f;
    bool Active = false;
};

struct PickupState
{
    float CoatingAmount = 0.0f; // 0..1 clay/mud carried on tyre or sole
    float DistanceCarried = 0.0f;
    std::uint32_t LeafPiecesStuck = 0u;
};

struct FootSoundEvent
{
    std::string MaterialKey;
    std::uint32_t Variant = 0u;
    float SinkDepth = 0.0f;
    float Speed = 0.0f;
    float Impact = 0.5f;
    bool Landing = false;
    float Gain = 1.0f;
    float PlaybackRate = 1.0f;
};

struct SurfacePresetInfo
{
    const char* Id;
    const char* Label;
    const char* Description;
    SurfaceKind Kind;
    float DefaultSink;
    float DefaultCell;
    float DefaultWetness;
};

const SurfacePresetInfo* GetSurfacePresets(std::size_t& outCount);
const char* SurfaceKindToString(SurfaceKind kind);
const char* ContactKindToString(ContactKind kind);
const char* SoleProfileToString(SoleProfile sole);
const char* TyreTreadToString(TyreTread tread);

} // namespace GameEngine::Treadmarks
