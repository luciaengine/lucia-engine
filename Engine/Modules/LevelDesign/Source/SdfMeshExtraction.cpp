#include "LevelDesign/SdfModel.h"

#include "Mathematics/Vector3F64.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace GameEngine::LevelDesign
{
namespace
{
using Mathematics::AABB;
using Mathematics::Vector3;
using Mathematics::Vector3F64;

constexpr uint32 kMaximumCellResolution = 128;
constexpr uint32 kMaximumTriangleBudget = 2'000'000;

// Split every cube along the same body diagonal. Neighbors share the same face diagonals.
constexpr std::array<std::array<uint8, 4>, 6> kTetrahedra{{
    {0, 1, 3, 7}, {0, 1, 5, 7}, {0, 2, 3, 7},
    {0, 2, 6, 7}, {0, 4, 5, 7}, {0, 4, 6, 7},
}};

struct FieldCorner
{
    Vector3 Position;
    float32 Value;
    uint32 Index;
};

class SampleGrid
{
public:
    bool Initialize(const AABB& bounds, uint32 resolution)
    {
        const auto extent = Vector3F64(bounds.max) - Vector3F64(bounds.min);
        const double longest = std::max({extent.X, extent.Y, extent.Z});
        const double cellSize = longest / resolution;
        if (!(cellSize > 0.0) || !std::isfinite(cellSize))
            return false;
        for (size_t axis = 0; axis < m_Axes.size(); ++axis)
        {
            const auto innerCells = std::max(1u, static_cast<uint32>(std::ceil(extent[axis] / cellSize)));
            auto& points = m_Axes[axis];
            points.reserve(innerCells + 3u);
            for (uint32 sample = 0; sample < innerCells + 3u; ++sample)
            {
                const auto point = static_cast<float32>(bounds.min[axis] + (static_cast<double>(sample) - 1.0) * cellSize);
                if (!std::isfinite(point) || (!points.empty() && point <= points.back()))
                    return false;
                points.push_back(point);
            }
            if (points.front() >= bounds.min[axis] || points.back() <= bounds.max[axis])
                return false;
        }
        m_Values.resize(static_cast<size_t>(Size(0)) * Size(1) * Size(2));
        return true;
    }

    float32 NormalStep() const { return (m_Axes[0][1] - m_Axes[0][0]) * 0.25f; }

    SdfMeshStatus Fill(const SdfField& field)
    {
        bool hasInterior = false;
        for (uint32 z = 0; z < Size(2); ++z)
            for (uint32 y = 0; y < Size(1); ++y)
                for (uint32 x = 0; x < Size(0); ++x)
                {
                    const float32 value = field.Sample(Position(x, y, z));
                    if (!std::isfinite(value))
                        return SdfMeshStatus::NonFiniteSample;
                    const bool boundary = x == 0 || y == 0 || z == 0 ||
                        x + 1 == Size(0) || y + 1 == Size(1) || z + 1 == Size(2);
                    if (boundary && value <= 0.0f)
                        return SdfMeshStatus::BoundaryContact;
                    hasInterior |= value < 0.0f;
                    m_Values[Index(x, y, z)] = value;
                }
        return hasInterior ? SdfMeshStatus::Success : SdfMeshStatus::Empty;
    }

    FieldCorner Get(uint32 x, uint32 y, uint32 z) const
    {
        const uint32 index = Index(x, y, z);
        return {Position(x, y, z), m_Values[index], index};
    }

    uint32 Size(size_t axis) const { return static_cast<uint32>(m_Axes[axis].size()); }

private:
    uint32 Index(uint32 x, uint32 y, uint32 z) const { return x + Size(0) * (y + Size(1) * z); }
    Vector3 Position(uint32 x, uint32 y, uint32 z) const { return {m_Axes[0][x], m_Axes[1][y], m_Axes[2][z]}; }

    std::array<std::vector<float32>, 3> m_Axes;
    std::vector<float32> m_Values;
};

class SurfaceBuilder
{
public:
    explicit SurfaceBuilder(uint32 triangleBudget) : m_TriangleBudget(triangleBudget) {}

    SdfMeshStatus ProcessTetrahedron(const std::array<FieldCorner, 8>& cube, const std::array<uint8, 4>& tetrahedron)
    {
        std::array<const FieldCorner*, 4> inside{};
        std::array<const FieldCorner*, 4> outside{};
        size_t insideCount = 0;
        size_t outsideCount = 0;
        for (const uint8 index : tetrahedron)
        {
            const FieldCorner& corner = cube[index];
            if (corner.Value < 0.0f)
                inside[insideCount++] = &corner;
            else
                outside[outsideCount++] = &corner;
        }
        if (insideCount == 0 || outsideCount == 0)
            return SdfMeshStatus::Success;
        const auto outward = Vector3F64(outside[0]->Position) - Vector3F64(inside[0]->Position);
        const uint32 a = FindOrCreateVertex(*inside[0], *outside[0]);
        if (insideCount == 1)
        {
            const uint32 b = FindOrCreateVertex(*inside[0], *outside[1]);
            const uint32 c = FindOrCreateVertex(*inside[0], *outside[2]);
            return AddFace(a, b, c, outward);
        }
        if (outsideCount == 1)
        {
            const uint32 b = FindOrCreateVertex(*inside[1], *outside[0]);
            const uint32 c = FindOrCreateVertex(*inside[2], *outside[0]);
            return AddFace(a, b, c, outward);
        }

        const uint32 b = FindOrCreateVertex(*inside[0], *outside[1]);
        const uint32 c = FindOrCreateVertex(*inside[1], *outside[1]);
        const uint32 d = FindOrCreateVertex(*inside[1], *outside[0]);
        const auto first = AddFace(a, b, c, outward);
        return first == SdfMeshStatus::Success ? AddFace(a, c, d, outward) : first;
    }

    SdfMeshResult Finish(const SdfField& field, float32 normalStep)
    {
        std::vector<Vector3> normals;
        normals.reserve(m_NormalSums.size());
        for (size_t i = 0; i < m_NormalSums.size(); ++i)
        {
            const auto& sum = m_NormalSums[i];
            if (!(sum.LengthSquared() > 0.0))
                return {.Status = SdfMeshStatus::DegenerateSurface};
            const auto& point = m_Mesh.Positions[i];
            Vector3F64 gradient;
            for (size_t axis = 0; axis < 3; ++axis)
            {
                Vector3 offset{};
                offset[axis] = normalStep;
                const double change = static_cast<double>(field.Sample(point + offset)) - field.Sample(point - offset);
                if (axis == 0)
                    gradient.X = change;
                else if (axis == 1)
                    gradient.Y = change;
                else
                    gradient.Z = change;
            }
            // A custom sampler or a sharp Boolean seam may not supply a usable gradient here.
            const double alignment = Vector3F64::Dot(gradient, sum);
            normals.push_back(static_cast<Vector3>(std::isfinite(alignment) && alignment > 0.0
                ? gradient.Normalize() : sum.Normalize()));
        }
        return {SdfMeshStatus::Success, std::move(m_Mesh), std::move(normals)};
    }

private:
    uint32 FindOrCreateVertex(const FieldCorner& inside, const FieldCorner& outside)
    {
        const uint32 low = std::min(inside.Index, outside.Index);
        const uint32 high = std::max(inside.Index, outside.Index);
        const uint64 key = (static_cast<uint64>(low) << 32u) | high;
        const auto [entry, inserted] = m_EdgeVertices.try_emplace(key, static_cast<uint32>(m_Mesh.Positions.size()));
        if (inserted)
        {
            // Keep each crossing in the open edge, including samples exactly on the isosurface.
            constexpr double edgeInset = 1e-4;
            const double fraction = std::clamp(-static_cast<double>(inside.Value) /
                (static_cast<double>(outside.Value) - inside.Value), edgeInset, 1.0 - edgeInset);
            const auto a = Vector3F64(inside.Position);
            const auto b = Vector3F64(outside.Position);
            m_Mesh.Positions.push_back(static_cast<Vector3>(Vector3F64{
                std::lerp(a.X, b.X, fraction), std::lerp(a.Y, b.Y, fraction), std::lerp(a.Z, b.Z, fraction)}));
            m_NormalSums.emplace_back();
        }
        return entry->second;
    }

    SdfMeshStatus AddFace(uint32 a, uint32 b, uint32 c, const Vector3F64& outward)
    {
        if (m_Mesh.Faces.size() == m_TriangleBudget)
            return SdfMeshStatus::TriangleBudgetExceeded;
        const auto origin = Vector3F64(m_Mesh.Positions[a]);
        auto normal = Vector3F64::Cross(Vector3F64(m_Mesh.Positions[b]) - origin,
                                       Vector3F64(m_Mesh.Positions[c]) - origin);
        const double orientation = Vector3F64::Dot(normal, outward);
        if (orientation == 0.0 || !std::isfinite(orientation))
            return SdfMeshStatus::DegenerateSurface;
        if (orientation < 0.0)
        {
            std::swap(b, c);
            normal = normal * -1.0;
        }

        m_Mesh.Faces.push_back({.FirstCorner = static_cast<uint32>(m_Mesh.Corners.size()),
                                 .CornerCount = 3u, .SmoothingGroup = 1u});
        for (const uint32 vertex : {a, b, c})
        {
            m_Mesh.Corners.push_back(vertex);
            m_NormalSums[vertex] = m_NormalSums[vertex] + normal;
        }
        return SdfMeshStatus::Success;
    }

    uint32 m_TriangleBudget;
    PolyMesh m_Mesh;
    std::vector<Vector3F64> m_NormalSums;
    FastHashMap<uint64, uint32> m_EdgeVertices;
};

} // namespace

SdfMeshResult ExtractSdfMesh(const SdfField& field, const SdfMeshOptions& options)
{
    if (!field.IsValid())
        return {.Status = SdfMeshStatus::InvalidField};
    if (options.CellsAlongLongestAxis < 2 || options.CellsAlongLongestAxis > kMaximumCellResolution ||
        options.MaximumTriangles == 0 || options.MaximumTriangles > kMaximumTriangleBudget)
        return {.Status = SdfMeshStatus::InvalidOptions};
    const auto& bounds = field.Bounds();
    if (bounds.min.x >= bounds.max.x || bounds.min.y >= bounds.max.y || bounds.min.z >= bounds.max.z)
        return {.Status = SdfMeshStatus::Empty};
    SampleGrid grid;
    if (!grid.Initialize(bounds, options.CellsAlongLongestAxis))
        return {.Status = SdfMeshStatus::DegenerateSurface};
    const auto sampled = grid.Fill(field);
    if (sampled != SdfMeshStatus::Success)
        return {.Status = sampled};

    SurfaceBuilder builder(options.MaximumTriangles);
    for (uint32 z = 0; z + 1 < grid.Size(2); ++z)
        for (uint32 y = 0; y + 1 < grid.Size(1); ++y)
            for (uint32 x = 0; x + 1 < grid.Size(0); ++x)
            {
                std::array<FieldCorner, 8> cube{};
                uint32 insideCount = 0;
                for (uint32 corner = 0; corner < cube.size(); ++corner)
                {
                    cube[corner] = grid.Get(x + (corner & 1u), y + ((corner >> 1u) & 1u), z + (corner >> 2u));
                    insideCount += cube[corner].Value < 0.0f;
                }
                if (insideCount == 0 || insideCount == cube.size())
                    continue;
                for (const auto& tetrahedron : kTetrahedra)
                {
                    const auto status = builder.ProcessTetrahedron(cube, tetrahedron);
                    if (status != SdfMeshStatus::Success)
                        return {.Status = status};
                }
            }
    return builder.Finish(field, grid.NormalStep());
}

} // namespace GameEngine::LevelDesign
