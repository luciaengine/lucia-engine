#include "Terrain/HybridTerrain.h"

#include "Mathematics/Vector3F64.h"
#include "Terrain/TerrainTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace GameEngine::Terrain
{
namespace
{

using Mathematics::Vector3;

constexpr int32 kBrickCells = static_cast<int32>(kHybridTerrainBrickCells);
constexpr int32 kSampleSide = kBrickCells + 3;
constexpr int32 kSamplePlane = kSampleSide * kSampleSide;
constexpr int32 kSampleCount = kSampleSide * kSamplePlane;
constexpr uint32 kInvalidIndex = std::numeric_limits<uint32>::max();

struct LatticePoint
{
    int32 X;
    int32 Y;
    int32 Z;
};

constexpr std::array<LatticePoint, 8> kCorners = {{
    {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0},
    {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1},
}};

// All cubes use the same body diagonal. Their shared faces then use the same face diagonal.
constexpr std::array<std::array<uint32, 4>, 6> kTetrahedra = {{
    {0, 1, 3, 7}, {0, 3, 2, 7}, {0, 2, 6, 7},
    {0, 6, 4, 7}, {0, 4, 5, 7}, {0, 5, 1, 7},
}};

bool IsFinite(Vector3 point)
{
    return std::ranges::all_of(point.v, [](float32 value) { return std::isfinite(value); });
}

uint32 BrickKey(const HybridTerrainConfig& config, uint32 x, uint32 y, uint32 z)
{
    return (z * (config.CellsY / kHybridTerrainBrickCells) + y) *
        (config.CellsX / kHybridTerrainBrickCells) + x;
}

double CapsuleDistance(const HybridTerrainEdit& edit, double x, double y, double z)
{
    const double dx = static_cast<double>(edit.End.x) - edit.Start.x;
    const double dy = static_cast<double>(edit.End.y) - edit.Start.y;
    const double dz = static_cast<double>(edit.End.z) - edit.Start.z;
    x -= edit.Start.x;
    y -= edit.Start.y;
    z -= edit.Start.z;
    const double lengthSquared = dx * dx + dy * dy + dz * dz;
    const double fraction = lengthSquared > 0.0
        ? std::clamp(x * dx + y * dy + z * dz, 0.0, lengthSquared) / lengthSquared
        : 0.0;
    x -= fraction * dx;
    y -= fraction * dy;
    z -= fraction * dz;
    return std::sqrt(x * x + y * y + z * z) - edit.Radius;
}

bool CapsuleReachesBrick(const HybridTerrainConfig& config, const HybridTerrainEdit& edit,
                        uint32 x, uint32 y, uint32 z)
{
    // One sample beyond the brick is needed for vertex gradients. Outside two cells from the
    // capsule, the edit leaves the field unchanged.
    const double extent = static_cast<double>(edit.Radius) + 3.0 * config.CellSize;
    const double brickSize = static_cast<double>(config.CellSize) * kBrickCells;
    const Mathematics::Vector3F64 minimum = {x * brickSize, config.Bottom + y * brickSize, z * brickSize};
    double enter = 0.0;
    double exit = 1.0;
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        const double start = edit.Start[axis];
        const double delta = static_cast<double>(edit.End[axis]) - start;
        const double low = minimum[axis] - extent;
        const double high = minimum[axis] + brickSize + extent;
        if (delta == 0.0)
        {
            if (start < low || start > high)
                return false;
            continue;
        }

        const double lowFraction = (low - start) / delta;
        const double highFraction = (high - start) / delta;
        enter = std::max(enter, std::min(lowFraction, highFraction));
        exit = std::min(exit, std::max(lowFraction, highFraction));
        if (enter > exit)
            return false;
    }
    return true;
}

double FieldAt(const HybridTerrainConfig& config, std::span<const float32> heights,
               std::span<const HybridTerrainEdit> edits, std::span<const uint32> editIndices, LatticePoint point)
{
    const auto x = static_cast<uint32>(std::clamp(point.X, 0, static_cast<int32>(config.CellsX)));
    const auto z = static_cast<uint32>(std::clamp(point.Z, 0, static_cast<int32>(config.CellsZ)));
    const double step = config.CellSize;
    const double y = config.Bottom + point.Y * step;
    double field = y - heights[z * (config.CellsX + 1) + x];
    for (uint32 editIndex : editIndices)
    {
        const auto& edit = edits[editIndex];
        const double distance = CapsuleDistance(edit, point.X * step, y, point.Z * step);
        if (distance >= 2.0 * step)
            continue;

        // Increase the capsule distance to infinity across the outer cell of its band.
        // This leaves the zero surface and the CSG sign intact.
        const double outside = std::max(distance - step, 0.0);
        const double boundedDistance = distance + outside * outside / (2.0 * step - distance);
        // A fill exactly meeting an old cut owns the coincident sample. Leaving it
        // at zero (air) would create an internal sheet inside the filled volume.
        if (field == 0.0 && distance == 0.0 && edit.Operation == HybridTerrainOperation::Add)
        {
            field = -step * std::numeric_limits<double>::epsilon();
            continue;
        }
        if (edit.Operation == HybridTerrainOperation::Add)
        {
            field = std::min(field, boundedDistance);
            continue;
        }

        // Round the lip where the cut meets the solid field. The positive correction
        // removes material, and falls smoothly to zero as the two fields diverge.
        const double cutField = -boundedDistance;
        const double blendWidth = 1.5 * step;
        const double overlap = std::max(blendWidth - std::abs(field - cutField), 0.0);
        field = std::max(field, cutField) + overlap * overlap / (4.0 * blendWidth);
    }
    return field;
}

LatticePoint SamplePoint(int32 index, LatticePoint origin)
{
    return {origin.X + index % kSampleSide - 1,
            origin.Y + index / kSamplePlane - 1,
            origin.Z + (index / kSampleSide) % kSampleSide - 1};
}

int32 SampleIndex(int32 x, int32 y, int32 z)
{
    return (x + 1) + (z + 1) * kSampleSide + (y + 1) * kSamplePlane;
}

double GradientAt(const HybridTerrainConfig& config, const std::array<double, kSampleCount>& samples,
                  int32 index, LatticePoint point, uint32 axis)
{
    if (axis == 1)
        return (samples[index + kSamplePlane] - samples[index - kSamplePlane]) * 0.5;

    const bool xAxis = axis == 0;
    const int32 coordinate = xAxis ? point.X : point.Z;
    const int32 limit = static_cast<int32>(xAxis ? config.CellsX : config.CellsZ);
    const int32 stride = xAxis ? 1 : kSampleSide;
    if (coordinate == 0)
        return samples[index + stride] - samples[index];
    if (coordinate == limit)
        return samples[index] - samples[index - stride];
    return (samples[index + stride] - samples[index - stride]) * 0.5;
}

struct BrickMesher
{
    const HybridTerrainConfig& Config;
    HybridTerrainBrick& Brick;
    LatticePoint Origin;
    std::array<double, kSampleCount> Samples;
    std::array<uint32, 8 * kSampleCount> EdgeVertices;

    uint32 EdgeVertex(int32 first, int32 second);
    void EmitTriangle(uint32 first, uint32 second, uint32 third, Vector3 outward);
    void EmitTetrahedron(const std::array<int32, 4>& tetrahedron);
};

uint32 BrickMesher::EdgeVertex(int32 first, int32 second)
{
    if (first > second)
        std::swap(first, second);

    const double valueA = Samples[first];
    const double valueB = Samples[second];
    const auto pointA = SamplePoint(first, Origin);
    const auto pointB = SamplePoint(second, Origin);
    // Each edge advances along at least one axis. Slot zero is the lattice vertex itself.
    const int32 direction = (pointB.X - pointA.X) + 2 * (pointB.Y - pointA.Y)
        + 4 * (pointB.Z - pointA.Z);
    const int32 key = valueA == 0.0 ? 8 * first : valueB == 0.0 ? 8 * second : 8 * first + direction;
    uint32& index = EdgeVertices[key];
    if (index != kInvalidIndex)
        return index;

    const double fraction = valueA / (valueA - valueB);
    const double step = Config.CellSize;
    const Vector3 position(
        static_cast<float32>(std::lerp(pointA.X * step, pointB.X * step, fraction)),
        static_cast<float32>(std::lerp(Config.Bottom + pointA.Y * step, Config.Bottom + pointB.Y * step, fraction)),
        static_cast<float32>(std::lerp(pointA.Z * step, pointB.Z * step, fraction)));
    const double x = std::lerp(GradientAt(Config, Samples, first, pointA, 0),
        GradientAt(Config, Samples, second, pointB, 0), fraction);
    const double y = std::lerp(GradientAt(Config, Samples, first, pointA, 1),
        GradientAt(Config, Samples, second, pointB, 1), fraction);
    const double z = std::lerp(GradientAt(Config, Samples, first, pointA, 2),
        GradientAt(Config, Samples, second, pointB, 2), fraction);
    const double scale = std::max({std::abs(x), std::abs(y), std::abs(z), std::numeric_limits<double>::min()});
    const Vector3 gradient(static_cast<float32>(x / scale), static_cast<float32>(y / scale),
                           static_cast<float32>(z / scale));
    index = static_cast<uint32>(Brick.Vertices.size());
    Brick.Vertices.push_back({position, gradient.NormalizeOr({0.0f, 1.0f, 0.0f})});
    return index;
}

void BrickMesher::EmitTriangle(uint32 first, uint32 second, uint32 third, Vector3 outward)
{
    if (first == second || first == third || second == third)
        return;
    const auto edgeA = (Brick.Vertices[second].Position - Brick.Vertices[first].Position) / Config.CellSize;
    const auto edgeB = (Brick.Vertices[third].Position - Brick.Vertices[first].Position) / Config.CellSize;
    const auto normal = Vector3::Cross(edgeA, edgeB);
    if (normal.LengthSquared() <= std::numeric_limits<float32>::min())
        return;
    if (Vector3::Dot(normal, outward) < 0.0f)
        std::swap(second, third);

    Brick.Indices.insert(Brick.Indices.end(), {first, second, third});
}

void BrickMesher::EmitTetrahedron(const std::array<int32, 4>& tetrahedron)
{
    std::array<int32, 4> solid;
    std::array<int32, 4> air;
    uint32 solidCount = 0;
    uint32 airCount = 0;
    Vector3 solidCenter;
    Vector3 airCenter;
    for (int32 index : tetrahedron)
    {
        const auto location = SamplePoint(index, Origin);
        const Vector3 point(static_cast<float32>(location.X), static_cast<float32>(location.Y),
                            static_cast<float32>(location.Z));
        if (Samples[index] < 0.0)
        {
            solid[solidCount++] = index;
            solidCenter = solidCenter + point;
        }
        else
        {
            air[airCount++] = index;
            airCenter = airCenter + point;
        }
    }

    if (solidCount == 0 || airCount == 0)
        return;

    const auto outward = airCenter / static_cast<float32>(airCount) - solidCenter / static_cast<float32>(solidCount);
    if (solidCount == 2)
    {
        const auto first = EdgeVertex(solid[0], air[0]);
        const auto second = EdgeVertex(solid[0], air[1]);
        const auto third = EdgeVertex(solid[1], air[0]);
        const auto fourth = EdgeVertex(solid[1], air[1]);
        EmitTriangle(first, second, third, outward);
        EmitTriangle(second, fourth, third, outward);
        return;
    }

    const auto& singleton = solidCount == 1 ? solid : air;
    const auto& other = solidCount == 1 ? air : solid;
    const auto first = EdgeVertex(singleton[0], other[0]);
    const auto second = EdgeVertex(singleton[0], other[1]);
    const auto third = EdgeVertex(singleton[0], other[2]);
    EmitTriangle(first, second, third, outward);
}

} // namespace

bool HybridTerrain::Initialize(const HybridTerrainConfig& config, std::span<const float32> heights)
{
    constexpr uint32 kMaxCells = kMaxTileResolution - 1;
    if (config.CellsX == 0 || config.CellsX > kMaxCells || config.CellsX % kHybridTerrainBrickCells != 0 ||
        config.CellsZ == 0 || config.CellsZ > kMaxCells || config.CellsZ % kHybridTerrainBrickCells != 0 ||
        (config.CellsY != kHybridTerrainBrickCells && config.CellsY != 2 * kHybridTerrainBrickCells) ||
        !std::isfinite(config.CellSize) || config.CellSize <= 0.0f || !std::isfinite(config.Bottom))
        return false;

    const double step = config.CellSize;
    const double top = config.Bottom + config.CellsY * step;
    const double maxCoordinate = std::numeric_limits<float32>::max();
    if (std::abs(top) > maxCoordinate || config.CellsX * step > maxCoordinate ||
        config.CellsZ * step > maxCoordinate ||
        static_cast<float32>(config.Bottom + step) <= config.Bottom ||
        static_cast<float32>(top - step) >= static_cast<float32>(top) ||
        heights.size() != (config.CellsX + 1) * (config.CellsZ + 1))
        return false;

    for (float32 height : heights)
    {
        if (!std::isfinite(height) || height <= config.Bottom || height >= top)
            return false;
    }

    HybridTerrain terrain;
    terrain.m_NextRevision = m_NextRevision;
    terrain.m_Config = config;
    terrain.m_Heights.assign(heights.begin(), heights.end());
    for (uint32 z = 0; z < config.CellsZ; z += kHybridTerrainBrickCells)
    {
        for (uint32 x = 0; x < config.CellsX; x += kHybridTerrainBrickCells)
        {
            float32 low = std::numeric_limits<float32>::max();
            float32 high = std::numeric_limits<float32>::lowest();
            for (uint32 row = z; row <= z + kHybridTerrainBrickCells; ++row)
            {
                const auto rowSamples = heights.subspan(row * (config.CellsX + 1) + x, kHybridTerrainBrickCells + 1);
                const auto [rowLow, rowHigh] = std::minmax_element(rowSamples.begin(), rowSamples.end());
                low = std::min(low, *rowLow);
                high = std::max(high, *rowHigh);
            }

            for (uint32 y = 0; y < config.CellsY; y += kHybridTerrainBrickCells)
            {
                const double bottom = config.Bottom + y * step;
                const double ceiling = config.Bottom + (y + kHybridTerrainBrickCells) * step;
                if (low <= ceiling && high > bottom)
                {
                    auto& pending = terrain.FindOrAddBrick(x / kHybridTerrainBrickCells,
                        y / kHybridTerrainBrickCells, z / kHybridTerrainBrickCells);
                    pending.Dirty = true;
                    terrain.m_DirtyKeys.push_back(pending.Key);
                }
            }
        }
    }

    *this = std::move(terrain);
    return true;
}

HybridTerrain::PendingBrick& HybridTerrain::FindOrAddBrick(uint32 x, uint32 y, uint32 z)
{
    const uint32 key = BrickKey(m_Config, x, y, z);
    const auto found = std::lower_bound(m_PendingBricks.begin(), m_PendingBricks.end(), key,
        [](const PendingBrick& brick, uint32 candidate) { return brick.Key < candidate; });
    if (found != m_PendingBricks.end() && found->Key == key)
        return *found;

    const auto index = found - m_PendingBricks.begin();
    HybridTerrainBrick brick;
    brick.X = x;
    brick.Y = y;
    brick.Z = z;
    m_Bricks.insert(m_Bricks.begin() + index, std::move(brick));
    return *m_PendingBricks.insert(found, PendingBrick{key, {}, false});
}

bool HybridTerrain::AppendEdit(const HybridTerrainEdit& edit)
{
    if (m_Heights.empty() || (edit.Operation != HybridTerrainOperation::Add &&
        edit.Operation != HybridTerrainOperation::Subtract) || !IsFinite(edit.Start) || !IsFinite(edit.End) ||
        !std::isfinite(edit.Radius) || edit.Radius <= 0.0f || m_Edits.size() >= kInvalidIndex)
        return false;

    const std::array<uint32, 3> counts = {m_Config.CellsX / kHybridTerrainBrickCells,
        m_Config.CellsY / kHybridTerrainBrickCells, m_Config.CellsZ / kHybridTerrainBrickCells};
    const Mathematics::Vector3F64 origin = {0.0, m_Config.Bottom, 0.0};
    const double brickSize = static_cast<double>(m_Config.CellSize) * kBrickCells;
    const double radius = edit.Radius + 3.0 * m_Config.CellSize;
    std::array<uint32, 3> minimum;
    std::array<uint32, 3> maximum;
    for (std::size_t axis = 0; axis < counts.size(); ++axis)
    {
        const double low = (std::min(edit.Start[axis], edit.End[axis]) - radius - origin[axis]) / brickSize;
        const double high = (std::max(edit.Start[axis], edit.End[axis]) + radius - origin[axis]) / brickSize;
        if (low > counts[axis] || high < 0.0)
            return false;
        minimum[axis] = static_cast<uint32>(std::clamp(std::floor(low), 0.0, counts[axis] - 1.0));
        maximum[axis] = static_cast<uint32>(std::clamp(std::floor(high), 0.0, counts[axis] - 1.0));
    }

    const uint32 editIndex = static_cast<uint32>(m_Edits.size());
    bool accepted = false;
    for (uint32 z = minimum[2]; z <= maximum[2]; ++z)
    {
        for (uint32 y = minimum[1]; y <= maximum[1]; ++y)
        {
            for (uint32 x = minimum[0]; x <= maximum[0]; ++x)
            {
                if (!CapsuleReachesBrick(m_Config, edit, x, y, z))
                    continue;

                accepted = true;
                auto& pending = FindOrAddBrick(x, y, z);
                pending.EditIndices.push_back(editIndex);
                if (!pending.Dirty)
                {
                    pending.Dirty = true;
                    m_DirtyKeys.push_back(pending.Key);
                }
            }
        }
    }

    if (accepted)
        m_Edits.push_back(edit);
    return accepted;
}

uint32 HybridTerrain::RebuildDirtyBricks()
{
    const auto count = static_cast<uint32>(m_DirtyKeys.size());
    for (uint32 key : m_DirtyKeys)
    {
        auto pending = std::lower_bound(m_PendingBricks.begin(), m_PendingBricks.end(), key,
            [](const PendingBrick& brick, uint32 candidate) { return brick.Key < candidate; });
        auto& brick = m_Bricks[static_cast<std::size_t>(pending - m_PendingBricks.begin())];
        RebuildBrick(brick, pending->EditIndices);
        brick.Revision = m_NextRevision++;
        pending->Dirty = false;
    }

    m_DirtyKeys.clear();
    return count;
}

void HybridTerrain::RebuildBrick(HybridTerrainBrick& brick, std::span<const uint32> editIndices) const
{
    brick.Vertices.clear();
    brick.Indices.clear();
    const LatticePoint origin{static_cast<int32>(brick.X) * kBrickCells,
                              static_cast<int32>(brick.Y) * kBrickCells,
                              static_cast<int32>(brick.Z) * kBrickCells};
    BrickMesher mesher{m_Config, brick, origin, {}, {}};
    mesher.EdgeVertices.fill(kInvalidIndex);
    for (int32 index = 0; index < kSampleCount; ++index)
        mesher.Samples[index] = FieldAt(m_Config, m_Heights, m_Edits, editIndices, SamplePoint(index, origin));

    for (int32 y = 0; y < kBrickCells; ++y)
    {
        for (int32 z = 0; z < kBrickCells; ++z)
        {
            for (int32 x = 0; x < kBrickCells; ++x)
            {
                std::array<int32, 8> indices;
                uint32 solidCount = 0;
                for (std::size_t corner = 0; corner < indices.size(); ++corner)
                {
                    const auto offset = kCorners[corner];
                    const int32 index = SampleIndex(x + offset.X, y + offset.Y, z + offset.Z);
                    indices[corner] = index;
                    solidCount += mesher.Samples[index] < 0.0 ? 1u : 0u;
                }

                if (solidCount == 0 || solidCount == kCorners.size())
                    continue;

                for (const auto& tetrahedron : kTetrahedra)
                    mesher.EmitTetrahedron({indices[tetrahedron[0]], indices[tetrahedron[1]],
                                          indices[tetrahedron[2]], indices[tetrahedron[3]]});
            }
        }
    }
}

} // namespace GameEngine::Terrain
