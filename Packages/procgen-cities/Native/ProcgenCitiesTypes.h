#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string_view>
#include <type_traits>
#include <vector>

namespace GameEngine::ProcgenCities
{

// Clean-room deterministic SplitMix64 generator for reproducible procedural layouts.
class DeterministicRng
{
public:
    explicit DeterministicRng(std::uint64_t seed = 1337ull)
        : m_State(seed)
    {
    }

    std::uint64_t NextU64()
    {
        m_State += 0x9E3779B97F4A7C15ull;
        std::uint64_t z = m_State;
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31u);
    }

    std::uint32_t NextU32()
    {
        return static_cast<std::uint32_t>(NextU64() >> 32u);
    }

    float NextFloat01()
    {
        constexpr double kInv = 1.0 / static_cast<double>(1ull << 24u);
        return static_cast<float>(static_cast<double>(NextU64() >> 40u) * kInv);
    }

    float Range(float minValue, float maxValue)
    {
        return minValue + (maxValue - minValue) * NextFloat01();
    }

    int RangeInt(int minInclusive, int maxInclusive)
    {
        if (maxInclusive <= minInclusive)
            return minInclusive;
        const std::uint64_t span = static_cast<std::uint64_t>(maxInclusive - minInclusive) + 1ull;
        return minInclusive + static_cast<int>(NextU64() % span);
    }

private:
    std::uint64_t m_State;
};

inline float ClampFinite(float value, float minValue, float maxValue, float fallback)
{
    if (!std::isfinite(value))
        return fallback;
    return std::clamp(value, minValue, maxValue);
}

inline float Dot2(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return a.x * b.x + a.y * b.y;
}

inline float Cross2(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return a.x * b.y - a.y * b.x;
}

inline float LengthSquared2(const Mathematics::Vector2& v)
{
    return v.x * v.x + v.y * v.y;
}

inline float Length2(const Mathematics::Vector2& v)
{
    return std::sqrt(LengthSquared2(v));
}

inline Mathematics::Vector2 NormalizeOr2(const Mathematics::Vector2& v, const Mathematics::Vector2& fallback)
{
    const float lenSq = LengthSquared2(v);
    if (!std::isfinite(lenSq) || lenSq <= 1e-12f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return Mathematics::Vector2(v.x * inv, v.y * inv);
}

inline Mathematics::Vector2 PerpLeft(const Mathematics::Vector2& v)
{
    return Mathematics::Vector2(-v.y, v.x);
}

inline Mathematics::Vector2 PerpRight(const Mathematics::Vector2& v)
{
    return Mathematics::Vector2(v.y, -v.x);
}

inline float Distance2(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return Length2(b - a);
}

inline float DistanceSquared2(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return LengthSquared2(b - a);
}

inline bool SegmentIntersection2(
    const Mathematics::Vector2& a0,
    const Mathematics::Vector2& a1,
    const Mathematics::Vector2& b0,
    const Mathematics::Vector2& b1,
    float& outT,
    float& outU,
    Mathematics::Vector2& outPoint,
    float epsilon = 1e-5f)
{
    const Mathematics::Vector2 r = a1 - a0;
    const Mathematics::Vector2 s = b1 - b0;
    const float denom = Cross2(r, s);
    if (std::fabs(denom) <= epsilon)
        return false;
    const Mathematics::Vector2 diff = b0 - a0;
    const float t = Cross2(diff, s) / denom;
    const float u = Cross2(diff, r) / denom;
    if (t < -epsilon || t > 1.0f + epsilon || u < -epsilon || u > 1.0f + epsilon)
        return false;
    outT = std::clamp(t, 0.0f, 1.0f);
    outU = std::clamp(u, 0.0f, 1.0f);
    outPoint = a0 + r * outT;
    return true;
}

inline float PolygonSignedArea(const std::vector<Mathematics::Vector2>& poly)
{
    if (poly.size() < 3)
        return 0.0f;
    double sum = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        const Mathematics::Vector2& p0 = poly[i];
        const Mathematics::Vector2& p1 = poly[(i + 1) % poly.size()];
        sum += static_cast<double>(p0.x) * static_cast<double>(p1.y) -
               static_cast<double>(p1.x) * static_cast<double>(p0.y);
    }
    return static_cast<float>(sum * 0.5);
}

inline Mathematics::Vector2 PolygonCentroid(const std::vector<Mathematics::Vector2>& poly)
{
    if (poly.empty())
        return Mathematics::Vector2(0.0f, 0.0f);
    if (poly.size() < 3)
    {
        Mathematics::Vector2 sum(0.0f, 0.0f);
        for (const auto& p : poly)
            sum = sum + p;
        return sum / static_cast<float>(poly.size());
    }
    double area2 = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        const Mathematics::Vector2& p0 = poly[i];
        const Mathematics::Vector2& p1 = poly[(i + 1) % poly.size()];
        const double cross = static_cast<double>(p0.x) * static_cast<double>(p1.y) -
                             static_cast<double>(p1.x) * static_cast<double>(p0.y);
        area2 += cross;
        cx += (static_cast<double>(p0.x) + static_cast<double>(p1.x)) * cross;
        cy += (static_cast<double>(p0.y) + static_cast<double>(p1.y)) * cross;
    }
    if (std::fabs(area2) <= 1e-8)
    {
        Mathematics::Vector2 sum(0.0f, 0.0f);
        for (const auto& p : poly)
            sum = sum + p;
        return sum / static_cast<float>(poly.size());
    }
    const double inv = 1.0 / (3.0 * area2);
    return Mathematics::Vector2(static_cast<float>(cx * inv), static_cast<float>(cy * inv));
}

inline bool PointInPolygon(const std::vector<Mathematics::Vector2>& poly, const Mathematics::Vector2& p)
{
    if (poly.size() < 3)
        return false;
    bool inside = false;
    for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
    {
        const Mathematics::Vector2& a = poly[i];
        const Mathematics::Vector2& b = poly[j];
        const bool straddles = (a.y > p.y) != (b.y > p.y);
        if (straddles)
        {
            const float xCross = (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x;
            if (p.x < xCross)
                inside = !inside;
        }
    }
    return inside;
}

struct OrientedBox2D
{
    Mathematics::Vector2 Center;
    Mathematics::Vector2 AxisU{1.0f, 0.0f}; // Unit tangent along frontage
    Mathematics::Vector2 AxisV{0.0f, 1.0f}; // Unit inward normal
    float HalfWidth = 0.0f;
    float HalfDepth = 0.0f;

    std::vector<Mathematics::Vector2> GetCorners() const
    {
        const Mathematics::Vector2 u = AxisU * HalfWidth;
        const Mathematics::Vector2 v = AxisV * HalfDepth;
        return {
            Center - u - v,
            Center + u - v,
            Center + u + v,
            Center - u + v};
    }
};

// Separating Axis Theorem test for two 2D oriented bounding boxes with optional clearance margin.
inline bool DoOrientedBoxesOverlap(const OrientedBox2D& a, const OrientedBox2D& b, float clearance = 0.0f)
{
    const Mathematics::Vector2 d = b.Center - a.Center;
    const float pad = std::max(0.0f, clearance);
    const Mathematics::Vector2 axes[4] = {a.AxisU, a.AxisV, b.AxisU, b.AxisV};
    for (const Mathematics::Vector2& axis : axes)
    {
        const float dist = std::fabs(Dot2(d, axis));
        const float projA =
            a.HalfWidth * std::fabs(Dot2(a.AxisU, axis)) +
            a.HalfDepth * std::fabs(Dot2(a.AxisV, axis));
        const float projB =
            b.HalfWidth * std::fabs(Dot2(b.AxisU, axis)) +
            b.HalfDepth * std::fabs(Dot2(b.AxisV, axis));
        if (dist >= projA + projB - pad)
            return false;
    }
    return true;
}

inline ColorLinear SanitizeLinearColor(const ColorLinear& c)
{
    return ColorLinear(
        ClampFinite(c.r, 0.0f, 1.0f, 0.0f),
        ClampFinite(c.g, 0.0f, 1.0f, 0.0f),
        ClampFinite(c.b, 0.0f, 1.0f, 0.0f),
        ClampFinite(c.a, 0.0f, 1.0f, 1.0f));
}

enum class RoadTier : std::uint8_t
{
    Local = 0,
    Highway = 1
};

enum class ZoneType : std::uint8_t
{
    Residential = 0,
    Commercial = 1,
    Park = 2
};

enum class RoofType : std::uint8_t
{
    Flat = 0,
    Gabled = 1,
    Hipped = 2
};

enum class TurnKind : std::uint8_t
{
    Straight = 0,
    Left = 1,
    Right = 2,
    UTurn = 3
};

inline std::string_view RoadTierLabel(RoadTier tier)
{
    return tier == RoadTier::Highway ? "Highway" : "Local";
}

inline std::string_view ZoneTypeLabel(ZoneType zone)
{
    switch (zone)
    {
    case ZoneType::Commercial: return "Commercial";
    case ZoneType::Park: return "Park";
    case ZoneType::Residential:
    default: return "Residential";
    }
}

inline std::string_view RoofTypeLabel(RoofType roof)
{
    switch (roof)
    {
    case RoofType::Gabled: return "Gabled";
    case RoofType::Hipped: return "Hipped";
    case RoofType::Flat:
    default: return "Flat";
    }
}

inline std::string_view TurnKindLabel(TurnKind kind)
{
    switch (kind)
    {
    case TurnKind::Left: return "Left";
    case TurnKind::Right: return "Right";
    case TurnKind::UTurn: return "U-Turn";
    case TurnKind::Straight:
    default: return "Straight";
    }
}

struct RoadFieldParams
{
    float WorldRadius = 120.0f;
    float GridAngleDegrees = 12.0f;
    float StreetBend = 0.0f;
    float RadialBlend = 0.35f;
    float HighwaySpacing = 48.0f;
    float LocalSpacing = 22.0f;
    float StepSize = 6.0f;
    float SnapRadius = 5.5f;
    float WaterLevel = 0.0f;
    float MaxSlope = 0.38f;
    int MaxHighwayNodes = 180;
    int MaxLocalNodes = 420;

    bool operator==(const RoadFieldParams&) const = default;
    void Sanitize()
    {
        WorldRadius = ClampFinite(WorldRadius, 30.0f, 500.0f, 120.0f);
        GridAngleDegrees = ClampFinite(GridAngleDegrees, -180.0f, 180.0f, 12.0f);
        StreetBend = ClampFinite(StreetBend, 0.0f, 1.0f, 0.0f);
        RadialBlend = ClampFinite(RadialBlend, 0.0f, 1.0f, 0.35f);
        HighwaySpacing = ClampFinite(HighwaySpacing, 20.0f, 160.0f, 48.0f);
        LocalSpacing = ClampFinite(LocalSpacing, 10.0f, 80.0f, 22.0f);
        StepSize = ClampFinite(StepSize, 2.0f, 25.0f, 6.0f);
        SnapRadius = ClampFinite(SnapRadius, 1.0f, 20.0f, 5.5f);
        WaterLevel = ClampFinite(WaterLevel, -50.0f, 50.0f, 0.0f);
        MaxSlope = ClampFinite(MaxSlope, 0.05f, 2.0f, 0.38f);
        MaxHighwayNodes = std::clamp(MaxHighwayNodes, 8, 1200);
        MaxLocalNodes = std::clamp(MaxLocalNodes, 0, 2400);
    }
};

// World-space pins survive street edits without accidentally following renumbered blocks.
struct ZonePin
{
    float X = 0.0f;
    float Z = 0.0f;
    ZoneType Zone = ZoneType::Residential;
    bool operator==(const ZonePin&) const = default;
};

struct BlockLotParams
{
    float HighwayHalfWidth = 5.0f;
    float LocalHalfWidth = 2.8f;
    float SetbackFront = 2.0f;
    float SetbackSide = 1.2f;
    float SetbackRear = 1.5f;
    float MinLotWidth = 8.0f;
    float MaxLotWidth = 18.0f;
    float MinLotDepth = 8.0f;
    float MaxLotDepth = 16.0f;
    std::array<ZonePin, 256> Pins{};
    std::size_t PinCount = 0;
    float ParkAreaThreshold = 260.0f;
    float CommercialRadiusRatio = 0.42f;

    bool operator==(const BlockLotParams&) const = default;
    void Sanitize()
    {
        HighwayHalfWidth = ClampFinite(HighwayHalfWidth, 1.5f, 16.0f, 5.0f);
        LocalHalfWidth = ClampFinite(LocalHalfWidth, 1.0f, 12.0f, 2.8f);
        SetbackFront = ClampFinite(SetbackFront, 0.0f, 10.0f, 2.0f);
        SetbackSide = ClampFinite(SetbackSide, 0.0f, 8.0f, 1.2f);
        SetbackRear = ClampFinite(SetbackRear, 0.0f, 10.0f, 1.5f);
        MinLotWidth = ClampFinite(MinLotWidth, 3.0f, 40.0f, 8.0f);
        MaxLotWidth = ClampFinite(MaxLotWidth, MinLotWidth, 80.0f, 18.0f);
        MinLotDepth = ClampFinite(MinLotDepth, 3.0f, 40.0f, 8.0f);
        MaxLotDepth = ClampFinite(MaxLotDepth, MinLotDepth, 80.0f, 16.0f);
        PinCount = std::min(PinCount, Pins.size());
        ParkAreaThreshold = ClampFinite(ParkAreaThreshold, 40.0f, 2000.0f, 260.0f);
        CommercialRadiusRatio = ClampFinite(CommercialRadiusRatio, 0.05f, 1.0f, 0.42f);
    }
};

struct LaneGraphParams
{
    float LaneWidth = 3.2f;
    bool RightHandTraffic = true;
    int HighwayLanesPerDirection = 2;
    int LocalLanesPerDirection = 1;
    int ConnectorCurveSamples = 6;
    float CrosswalkWidth = 2.4f;
    float StopBarOffset = 1.6f;

    bool operator==(const LaneGraphParams&) const = default;
    void Sanitize()
    {
        LaneWidth = ClampFinite(LaneWidth, 2.0f, 6.0f, 3.2f);
        HighwayLanesPerDirection = std::clamp(HighwayLanesPerDirection, 1, 4);
        LocalLanesPerDirection = std::clamp(LocalLanesPerDirection, 1, 3);
        ConnectorCurveSamples = std::clamp(ConnectorCurveSamples, 3, 24);
        CrosswalkWidth = ClampFinite(CrosswalkWidth, 1.0f, 6.0f, 2.4f);
        StopBarOffset = ClampFinite(StopBarOffset, 0.5f, 8.0f, 1.6f);
    }
};

struct BuildingGrammarParams
{
    float FloorHeight = 3.2f;
    float BayWidth = 3.0f;
    float WindowMarginRatio = 0.22f;
    float PodiumSetback = 0.6f;
    float CrownSetback = 1.1f;
    int CommercialMinFloors = 4;
    int CommercialMaxFloors = 10;
    int ResidentialMinFloors = 2;
    int ResidentialMaxFloors = 5;
    float RoofPitch = 0.45f;
    bool EnableRoofVariety = true;

    bool operator==(const BuildingGrammarParams&) const = default;
    void Sanitize()
    {
        FloorHeight = ClampFinite(FloorHeight, 2.2f, 6.0f, 3.2f);
        BayWidth = ClampFinite(BayWidth, 1.5f, 8.0f, 3.0f);
        WindowMarginRatio = ClampFinite(WindowMarginRatio, 0.08f, 0.42f, 0.22f);
        PodiumSetback = ClampFinite(PodiumSetback, 0.0f, 3.0f, 0.6f);
        CrownSetback = ClampFinite(CrownSetback, 0.0f, 4.0f, 1.1f);
        CommercialMinFloors = std::clamp(CommercialMinFloors, 1, 40);
        CommercialMaxFloors = std::clamp(CommercialMaxFloors, CommercialMinFloors, 60);
        ResidentialMinFloors = std::clamp(ResidentialMinFloors, 1, 20);
        ResidentialMaxFloors = std::clamp(ResidentialMaxFloors, ResidentialMinFloors, 30);
        RoofPitch = ClampFinite(RoofPitch, 0.1f, 1.2f, 0.45f);
    }
};

struct IrregularGridParams
{
    int RingCount = 4;
    float CellRadius = 6.0f;
    float PairMergeProbability = 0.78f;
    int RelaxationIterations = 24;
    float LaplacianWeight = 0.55f;
    float EdgeLengthWeight = 0.25f;
    bool PinBoundary = true;

    bool operator==(const IrregularGridParams&) const = default;
    void Sanitize()
    {
        RingCount = std::clamp(RingCount, 1, 10);
        CellRadius = ClampFinite(CellRadius, 1.0f, 30.0f, 6.0f);
        PairMergeProbability = ClampFinite(PairMergeProbability, 0.0f, 1.0f, 0.78f);
        RelaxationIterations = std::clamp(RelaxationIterations, 0, 120);
        LaplacianWeight = ClampFinite(LaplacianWeight, 0.0f, 1.0f, 0.55f);
        EdgeLengthWeight = ClampFinite(EdgeLengthWeight, 0.0f, 1.0f, 0.25f);
    }
};

struct ModularAssemblyParams
{
    int MaxDepth = 5;
    int MaxPieces = 48;
    int BoundsHalfExtentX = 8;
    int BoundsMinY = 0;
    int BoundsMaxY = 10;
    int BoundsHalfExtentZ = 8;
    float TerminationBias = 0.18f;

    bool operator==(const ModularAssemblyParams&) const = default;
    void Sanitize()
    {
        MaxDepth = std::clamp(MaxDepth, 1, 16);
        MaxPieces = std::clamp(MaxPieces, 1, 512);
        BoundsHalfExtentX = std::clamp(BoundsHalfExtentX, 1, 64);
        BoundsMinY = std::clamp(BoundsMinY, -32, 32);
        BoundsMaxY = std::clamp(BoundsMaxY, BoundsMinY, 64);
        BoundsHalfExtentZ = std::clamp(BoundsHalfExtentZ, 1, 64);
        TerminationBias = ClampFinite(TerminationBias, 0.0f, 0.95f, 0.18f);
    }
};

// Trivially copyable settings bundle for fast byte-snapshot Undo/Redo integration.
enum class CircuitStyle : std::uint8_t
{
    Downtown,
    RaceTrack,
    CityCircuit,
    Countryside,
    Forest,
    Midtown
};

enum class CityPlan : std::uint8_t
{
    Downtown,
    HighRise,
    CityCircuit,
    Midtown,
    RaceTrack,
    Parkland,
    Airfield,
    Valley,
    Endurance,
    Countryside,
    Forest,
    Quarry,
    Orchard,
    PineRun,
    Garden,
    OldTown,
    Market,
    Civic,
    WestEnd,
    Greenbelt,
    DrawnCity,
    EditedCity,
    DrawnTrack,
    RidgePass,
    Count
};

enum class RoadSurface : std::uint8_t
{
    Asphalt, Race, Worn, Concrete, Pavers, Gravel, Dirt, Count
};

enum class VergeLayer : std::uint8_t
{
    Trees, Stones, Leaves, Grass, Count
};

constexpr std::size_t kVergeLayers = static_cast<std::size_t>(VergeLayer::Count);

// Incoming and outgoing control vectors are relative to the anchor. A zero count
// keeps the original generator path, including its exact finish and feeder locations.
struct TrackKnot
{
    Mathematics::Vector2 Position{}, Incoming{}, Outgoing{};
    bool operator==(const TrackKnot&) const = default;
};

struct TrackSpline
{
    std::array<TrackKnot, 32> Knots{};
    std::size_t Count = 0;
    float ReferenceRadius = 0;
    bool AutoTangents = false;

    bool operator==(const TrackSpline&) const = default;
};

enum class TrackTerrain : std::uint8_t { Flat, Scene, Hills };

struct CitySettings
{
    TrackTerrain Terrain = TrackTerrain::Flat;
    float BankDegrees = 0.0f;
    float GradePercent = 6.0f;
    float TunnelDepth = 9.0f;
    float CutFalloff = 10.0f;
    TrackSpline Track;
    std::uint32_t Seed = 2026u;
    CityPlan Plan = CityPlan::Downtown;
    RoadSurface Surface = RoadSurface::Asphalt;
    float Wear = 0.35f;
    float VergeOffset = 0.0f;
    std::array<float, kVergeLayers> Coverage{0.65f, 0.18f, 0.32f, 0.45f};
    bool RaceCircuit = false;
    CircuitStyle Circuit = CircuitStyle::Downtown;

    bool TrackOnly() const
    {
        return RaceCircuit && Circuit != CircuitStyle::Downtown &&
               Circuit != CircuitStyle::CityCircuit && Circuit != CircuitStyle::Midtown;
    }

    RoadFieldParams Roads;
    BlockLotParams Lots;
    LaneGraphParams Lanes;
    BuildingGrammarParams Buildings;
    IrregularGridParams QuadGrid;
    ModularAssemblyParams Modular;

    bool operator==(const CitySettings&) const = default;
    void Sanitize()
    {
        if (Plan >= CityPlan::Count)
            Plan = CityPlan::Downtown;
        if (Surface >= RoadSurface::Count)
            Surface = RoadSurface::Asphalt;
        BankDegrees = ClampFinite(BankDegrees, 0.0f, 12.0f, 0.0f);
        GradePercent = ClampFinite(GradePercent, 1.0f, 12.0f, 6.0f);
        TunnelDepth = ClampFinite(TunnelDepth, 0.0f, 30.0f, 9.0f);
        CutFalloff = ClampFinite(CutFalloff, 3.0f, 30.0f, 10.0f);
        Wear = ClampFinite(Wear, 0.0f, 1.0f, 0.35f);
        VergeOffset = ClampFinite(VergeOffset, 0.0f, 20.0f, 0.0f);
        for (auto& density : Coverage)
            density = ClampFinite(density, 0.0f, 1.0f, 0.0f);
        Roads.Sanitize();
        Lots.Sanitize();
        Lanes.Sanitize();
        Buildings.Sanitize();
        QuadGrid.Sanitize();
        Modular.Sanitize();
    }
};

static_assert(std::is_trivially_copyable_v<CitySettings>,
              "CitySettings must remain trivially copyable for snapshot undo/redo.");

struct CityMetrics
{
    std::size_t RoadNodes = 0;
    std::size_t RoadSegments = 0;
    std::size_t Intersections = 0;
    std::size_t Blocks = 0;
    std::size_t CommercialBlocks = 0;
    std::size_t ResidentialBlocks = 0;
    std::size_t ParkBlocks = 0;
    std::size_t Lots = 0;
    std::size_t Lanes = 0;
    std::size_t TurnConnectors = 0;
    std::size_t StopBars = 0;
    std::size_t Crosswalks = 0;
    std::size_t Buildings = 0;
    std::size_t BuildingTriangles = 0;
    std::size_t QuadGridVertices = 0;
    std::size_t QuadGridFaces = 0;
    float QuadMeanAngleErrorDeg = 0.0f;
    std::size_t ModularPieces = 0;
    std::size_t ModularOccupiedVoxels = 0;
};

} // namespace GameEngine::ProcgenCities
