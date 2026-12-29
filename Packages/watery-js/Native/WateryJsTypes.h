#pragma once

#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::WateryJs
{

inline constexpr float kWaterIndexOfRefraction = 1.333f;
inline constexpr float kAirToWaterEta = 0.7501875f;
inline constexpr float kSolarDiscRadiusRad = 0.0047f;
inline constexpr float kGravityMps2 = 9.81f;
inline constexpr float kKelvinHalfAngleRad = 0.3398369094541219f; // asin(1/3)
inline constexpr float kKelvinTanAngle = 0.35355339059327373f;    // 1 / sqrt(8)
inline constexpr std::size_t kMaxImpacts = 16u;
inline constexpr std::size_t kMaxWaterBodies = 4u;

enum class WaterBodyKind : std::uint8_t
{
    Lake = 0,
    River = 1,
    BreakingWave = 2,
    IceSheet = 3,
    Count
};

enum class WaterPreset : std::uint8_t
{
    Lagoon = 0,
    River = 1,
    Pond = 2,
    Ocean = 3,
    Moor = 4,
    Glacier = 5,
    Count
};

struct WaterPresetParams
{
    const char* Key = "";
    const char* Label = "";
    const char* Description = "";
    std::uint32_t ShallowHex = 0x3ad6ccu;
    std::uint32_t DeepHex = 0x0a5d7au;
    float Clarity = 0.92f;
    float FoamStrength = 0.55f;
    float CausticsStrength = 0.88f;
    float WaterDepth = 3.2f;
    float ShoreFade = 0.42f;
    float Ior = kWaterIndexOfRefraction;
    float ShaftStrength = 0.72f;
};

inline constexpr std::array<WaterPresetParams, static_cast<std::size_t>(WaterPreset::Count)> kWaterPresets{{
    {"lagoon", "Lagoon", "Clear turquoise shallows with strong refracted caustics.", 0x3ad6ccu, 0x0a5d7au, 0.92f, 0.55f, 0.88f, 3.2f, 0.42f, 1.333f, 0.72f},
    {"river", "River", "Aerated green-blue channel water with pronounced rapids foam.", 0x3b8f7au, 0x13434au, 0.68f, 0.85f, 0.55f, 2.0f, 0.28f, 1.333f, 0.38f},
    {"pond", "Pond", "Sheltered moss-tinted basin water with muted reflections.", 0x457554u, 0x162e22u, 0.42f, 0.25f, 0.30f, 1.5f, 0.25f, 1.333f, 0.20f},
    {"ocean", "Ocean", "Deep marine swell with high crest foam and crisp Fresnel.", 0x1b7fa3u, 0x051f3bu, 0.78f, 0.95f, 0.62f, 8.0f, 0.55f, 1.338f, 0.60f},
    {"moor", "Moor", "Tannin-stained shallow peat water with low clarity.", 0x4a432bu, 0x1a170eu, 0.22f, 0.18f, 0.12f, 1.2f, 0.20f, 1.335f, 0.10f},
    {"glacier", "Glacier", "Cold meltwater with crisp cyan transmission and ice tint.", 0x6fd2e8u, 0x11496bu, 0.86f, 0.48f, 0.75f, 4.5f, 0.35f, 1.331f, 0.68f},
}};

inline const WaterPresetParams& GetWaterPreset(WaterPreset preset)
{
    const auto idx = static_cast<std::size_t>(preset);
    if (idx >= kWaterPresets.size())
        return kWaterPresets[0];
    return kWaterPresets[idx];
}

inline std::string_view WaterBodyKindLabel(WaterBodyKind kind)
{
    switch (kind)
    {
    case WaterBodyKind::Lake: return "Lake / Pond";
    case WaterBodyKind::River: return "River Course";
    case WaterBodyKind::BreakingWave: return "Breaking Wave";
    case WaterBodyKind::IceSheet: return "Fractured Ice Sheet";
    default: return "Lake / Pond";
    }
}

inline Mathematics::Vector4 HexToLinearRgba(std::uint32_t hex, float alpha = 1.0f)
{
    auto srgbToLinear = [](float c) -> float {
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    const float r = static_cast<float>((hex >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((hex >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(hex & 0xFFu) / 255.0f;
    return Mathematics::Vector4(srgbToLinear(r), srgbToLinear(g), srgbToLinear(b), alpha);
}

struct WaveSampleParams
{
    float WindSpeed = 2.0f;
    float WindDirX = 1.0f;
    float WindDirZ = 0.0f;
    float WaterLevel = 0.0f;
    float TemperatureC = 15.0f;
    float FlowDirX = 0.0f;
    float FlowDirZ = 0.0f;
    float FlowSpeed = 0.0f;
};

struct WaveSample
{
    float Height = 0.0f;
    float Nx = 0.0f;
    float Ny = 1.0f;
    float Nz = 0.0f;
};

struct BuoyancyPoint2D
{
    float X = 0.0f;
    float Z = 0.0f;
};

struct BuoyancyBody
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float Vy = 0.0f;
    float Pitch = 0.0f;
    float Roll = 0.0f;
    float Draft = 0.0f;
    float Stiffness = 18.0f;
    float Damping = 0.92f;
    std::vector<BuoyancyPoint2D> Points;
};

struct ShoalingResult
{
    float WaveNumber = 0.0f;
    float Gain = 1.0f;
};

struct SunBendResult
{
    float Bx = 0.0f;
    float Bz = 0.0f;
};

struct SunEntryResult
{
    float X = 0.0f;
    float Z = 0.0f;
    float Depth = 0.0f;
    float Leg = 0.0f;
    float Det = 1.0f;
    int Iterations = 0;
    float Residual = 0.0f;
    bool Conditioned = true;
    bool Converged = false;
};

struct OpticalSample
{
    float Fresnel = 0.02f;
    Mathematics::Vector3 Extinction{0.32f, 0.107f, 0.079f};
    Mathematics::Vector3 Transmission{1.0f, 1.0f, 1.0f};
    SunBendResult Bend{};
};

struct KelvinWakeSample
{
    float Height = 0.0f;
    float Foam = 0.0f;
};

struct WaterBodyPatch
{
    std::uint32_t Id = 0u;
    float CenterX = 0.0f;
    float CenterZ = 0.0f;
    float InvHalfWidth = 1.0f;
    float InvHalfDepth = 1.0f;
    float Offset = 0.0f;
    float SlopeX = 0.0f;
    float SlopeZ = 0.0f;
    bool Ellipse = false;
    float CosYaw = 1.0f;
    float SinYaw = 0.0f;
    float FlowX = 0.0f;
    float FlowZ = 0.0f;
};

struct IceColumnState
{
    float Depth = 1.0f;
    float Current = 0.0f;
    float Water = 0.87f;
    float Ice = 0.0f;
    float Snow = 0.0f;
    float Film = 0.0f;
    bool Covered = false;
};

struct IceThermalWeather
{
    float AirC = -5.0f;
    float SunWm2 = 0.0f;
    float Snowfall = 0.0f;
};

struct IceEdgeState
{
    float Time = 0.0f;
    float Stress = 0.0f;
    float Age = 0.0f;
    float Free = 0.0f;
    float SplitTime = 0.0f;
    float ReleaseTime = 0.0f;
    float Drop = 0.0f;
    float Bend = 0.0f;
    float Unload = 0.0f;
    float Hinge = 0.275f;
    float Detach = 3.08f;
    float Pitch = 0.0f;
    float Pressure = 0.0f;
    float Opened = 0.0f;
    float Rise = 0.0f;
    bool HasPoint = false;
    float PointX = 0.0f;
    float PointZ = 0.0f;
    std::string PointPiece;
};

struct IceShardMotion
{
    float Lag = 0.0f;
    float Dx = 0.0f;
    float Dz = 0.0f;
    float Tilt = 0.0f;
    float Roll = 0.0f;
    bool HasMotion = false;
};

struct IceShardPose
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float Rx = 0.0f;
    float Ry = 0.0f;
    float Rz = 0.0f;
    float Pinned = 0.0f;
};

struct IceFracturePiece
{
    std::string Key;
    std::vector<std::array<float, 2>> Polygon;
    std::vector<std::uint8_t> BoundaryUses;
    float CenterX = 0.0f;
    float CenterZ = 0.0f;
    IceShardMotion Motion{};
};

struct IceFractureGraph
{
    std::vector<IceFracturePiece> Pieces;
    std::vector<std::vector<std::array<float, 2>>> Cracks;
};

struct BreakerStats
{
    float PeakHeight = 0.0f;
    float Turnback = 0.0f;
    float MeanFoam = 0.0f;
    float Landward = 0.0f;
};

struct WaterBodyStats
{
    std::uint32_t VertexCount = 0u;
    std::uint32_t TriangleCount = 0u;
    float MeanFoam = 0.0f;
    float PeakHeight = 0.0f;
    float BreakerTurnback = 0.0f;
    std::uint32_t IcePieceCount = 0u;
    float IceStress = 0.0f;
};

} // namespace GameEngine::WateryJs
