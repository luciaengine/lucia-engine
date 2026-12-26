#include "VoxelRemesh.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>

namespace GameEngine::VoxelWorld
{
namespace
{

constexpr std::uint32_t kLsv8Magic = 0x3856534Cu; // "LSV8" little-endian
constexpr std::uint32_t kLsv8Version = 1u;

struct Lsv8Header
{
    std::uint32_t Magic = kLsv8Magic;
    std::uint32_t Version = kLsv8Version;
    float BackgroundValue = 0.0f;
    std::uint32_t InternalNodeCount = 0;
    std::uint32_t LeafBlockCount = 0;
    std::uint32_t Reserved = 0;
    std::int32_t BoundsMinX = 0;
    std::int32_t BoundsMinY = 0;
    std::int32_t BoundsMinZ = 0;
    std::int32_t BoundsMaxX = 0;
    std::int32_t BoundsMaxY = 0;
    std::int32_t BoundsMaxZ = 0;
};

void AppendBytes(std::vector<std::uint8_t>& out, const void* data, std::size_t size)
{
    const std::size_t oldSize = out.size();
    out.resize(oldSize + size);
    std::memcpy(out.data() + oldSize, data, size);
}

bool ReadBytes(std::span<const std::uint8_t> src, std::size_t& offset, void* dst, std::size_t size)
{
    if (offset + size > src.size())
        return false;
    std::memcpy(dst, src.data() + offset, size);
    offset += size;
    return true;
}

float EvaluatePrimitiveSdf(const VoxelPrimitive& prim, const Mathematics::Vector3& p) noexcept
{
    switch (prim.Type)
    {
    case PrimitiveType::Sphere:
        return (p - prim.CenterOrStart).Length() - std::max(0.0f, prim.Radius);

    case PrimitiveType::Box:
    {
        const Mathematics::Vector3 rel = p - prim.CenterOrStart;
        const float qx = std::abs(rel.x) - std::max(0.0f, prim.HalfExtentsOrEnd.x);
        const float qy = std::abs(rel.y) - std::max(0.0f, prim.HalfExtentsOrEnd.y);
        const float qz = std::abs(rel.z) - std::max(0.0f, prim.HalfExtentsOrEnd.z);
        const Mathematics::Vector3 outside(std::max(qx, 0.0f), std::max(qy, 0.0f), std::max(qz, 0.0f));
        const float inside = std::min(std::max({qx, qy, qz}), 0.0f);
        return outside.Length() + inside;
    }

    case PrimitiveType::Capsule:
    {
        const Mathematics::Vector3 pa = p - prim.CenterOrStart;
        const Mathematics::Vector3 ba = prim.HalfExtentsOrEnd - prim.CenterOrStart;
        const float denom = Mathematics::Vector3::Dot(ba, ba);
        const float h = denom > 1e-8f ? std::clamp(Mathematics::Vector3::Dot(pa, ba) / denom, 0.0f, 1.0f) : 0.0f;
        return (pa - ba * h).Length() - std::max(0.0f, prim.Radius);
    }
    }
    return std::numeric_limits<float>::max();
}

bool ComputeColumnInterval(const VoxelPrimitive& prim, float px, float pz, float& outMinY, float& outMaxY) noexcept
{
    switch (prim.Type)
    {
    case PrimitiveType::Sphere:
    {
        const float dx = px - prim.CenterOrStart.x;
        const float dz = pz - prim.CenterOrStart.z;
        const float r = std::max(0.0f, prim.Radius);
        const float d2 = dx * dx + dz * dz;
        if (d2 > r * r)
            return false;
        const float halfY = std::sqrt(std::max(0.0f, r * r - d2));
        outMinY = prim.CenterOrStart.y - halfY;
        outMaxY = prim.CenterOrStart.y + halfY;
        return true;
    }

    case PrimitiveType::Box:
    {
        const float hx = std::max(0.0f, prim.HalfExtentsOrEnd.x);
        const float hy = std::max(0.0f, prim.HalfExtentsOrEnd.y);
        const float hz = std::max(0.0f, prim.HalfExtentsOrEnd.z);
        if (std::abs(px - prim.CenterOrStart.x) > hx || std::abs(pz - prim.CenterOrStart.z) > hz)
            return false;
        outMinY = prim.CenterOrStart.y - hy;
        outMaxY = prim.CenterOrStart.y + hy;
        return true;
    }

    case PrimitiveType::Capsule:
    {
        const Mathematics::Vector3& a = prim.CenterOrStart;
        const Mathematics::Vector3& b = prim.HalfExtentsOrEnd;
        const float r = std::max(0.0f, prim.Radius);
        const float r2 = r * r;
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float dz = b.z - a.z;
        const float d2Horiz = dx * dx + dz * dz;
        const float wx = px - a.x;
        const float wz = pz - a.z;

        if (d2Horiz < 1e-8f)
        {
            const float dh2 = wx * wx + wz * wz;
            if (dh2 > r2)
                return false;
            const float halfY = std::sqrt(std::max(0.0f, r2 - dh2));
            outMinY = std::min(a.y, b.y) - halfY;
            outMaxY = std::max(a.y, b.y) + halfY;
            return true;
        }

        const float tCenter = (dx * wx + dz * wz) / d2Horiz;
        const float dhMin2 = (wx * wx + wz * wz) - d2Horiz * tCenter * tCenter;
        if (dhMin2 > r2)
            return false;

        const float rad2 = std::max(0.0f, r2 - dhMin2);
        const float rad = std::sqrt(rad2);
        const float dHoriz = std::sqrt(d2Horiz);
        const float segLen = std::sqrt(d2Horiz + dy * dy);
        const float sMax = rad / dHoriz;

        const float t0 = std::max(0.0f, tCenter - sMax);
        const float t1 = std::min(1.0f, tCenter + sMax);
        if (t0 > t1)
            return false;

        const auto evalBounds = [&](float t, float& lo, float& hi) noexcept {
            const float ex = px - (a.x + t * dx);
            const float ez = pz - (a.z + t * dz);
            const float rem = std::sqrt(std::max(0.0f, r2 - (ex * ex + ez * ez)));
            const float yMid = a.y + t * dy;
            lo = yMid - rem;
            hi = yMid + rem;
        };

        const float dtOpt = (segLen > 1e-8f) ? (rad * dy) / (segLen * dHoriz) : 0.0f;
        const float tCandidates[4] = {
            t0,
            t1,
            std::clamp(tCenter - dtOpt, t0, t1),
            std::clamp(tCenter + dtOpt, t0, t1)
        };

        float minY = std::numeric_limits<float>::max();
        float maxY = std::numeric_limits<float>::lowest();
        for (float tc : tCandidates)
        {
            float lo = 0.0f;
            float hi = 0.0f;
            evalBounds(tc, lo, hi);
            minY = std::min(minY, lo);
            maxY = std::max(maxY, hi);
        }

        outMinY = minY;
        outMaxY = maxY;
        return minY <= maxY;
    }
    }

    return false;
}

// Symmetric 3x3 Jacobi eigendecomposition used for Tikhonov-regularized QEF solving.
Mathematics::Vector3 SolveRegularizedQef(const std::array<std::array<float, 3>, 3>& aMatrix,
                                         const Mathematics::Vector3& rhs,
                                         const Mathematics::Vector3& massPoint,
                                         float regularization) noexcept
{
    // Solve (A + lambda*I) * (v - massPoint) = rhs - A * massPoint.
    float A[3][3] = {
        {aMatrix[0][0] + regularization, aMatrix[0][1], aMatrix[0][2]},
        {aMatrix[1][0], aMatrix[1][1] + regularization, aMatrix[1][2]},
        {aMatrix[2][0], aMatrix[2][1], aMatrix[2][2] + regularization}
    };
    float V[3][3] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}
    };

    for (int sweep = 0; sweep < 16; ++sweep)
    {
        int p = 0;
        int q = 1;
        float maxOff = std::abs(A[0][1]);
        if (std::abs(A[0][2]) > maxOff) { p = 0; q = 2; maxOff = std::abs(A[0][2]); }
        if (std::abs(A[1][2]) > maxOff) { p = 1; q = 2; maxOff = std::abs(A[1][2]); }
        if (maxOff < 1e-7f)
            break;

        const float app = A[p][p];
        const float aqq = A[q][q];
        const float apq = A[p][q];
        const float tau = (aqq - app) / (2.0f * apq);
        const float t = (tau >= 0.0f)
            ? 1.0f / (tau + std::sqrt(1.0f + tau * tau))
            : -1.0f / (-tau + std::sqrt(1.0f + tau * tau));
        const float c = 1.0f / std::sqrt(1.0f + t * t);
        const float s = t * c;

        A[p][p] = app - t * apq;
        A[q][q] = aqq + t * apq;
        A[p][q] = 0.0f;
        A[q][p] = 0.0f;

        for (int r = 0; r < 3; ++r)
        {
            if (r == p || r == q)
                continue;
            const float arp = A[r][p];
            const float arq = A[r][q];
            A[r][p] = c * arp - s * arq;
            A[p][r] = A[r][p];
            A[r][q] = s * arp + c * arq;
            A[q][r] = A[r][q];
        }

        for (int r = 0; r < 3; ++r)
        {
            const float vrp = V[r][p];
            const float vrq = V[r][q];
            V[r][p] = c * vrp - s * vrq;
            V[r][q] = s * vrp + c * vrq;
        }
    }

    const Mathematics::Vector3 aMass(
        aMatrix[0][0] * massPoint.x + aMatrix[0][1] * massPoint.y + aMatrix[0][2] * massPoint.z,
        aMatrix[1][0] * massPoint.x + aMatrix[1][1] * massPoint.y + aMatrix[1][2] * massPoint.z,
        aMatrix[2][0] * massPoint.x + aMatrix[2][1] * massPoint.y + aMatrix[2][2] * massPoint.z);
    const Mathematics::Vector3 residual = rhs - aMass;

    Mathematics::Vector3 delta(0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 3; ++i)
    {
        const float eig = A[i][i];
        if (std::abs(eig) < 1e-4f)
            continue;
        const float proj = V[0][i] * residual.x + V[1][i] * residual.y + V[2][i] * residual.z;
        const float scale = proj / eig;
        delta.x += V[0][i] * scale;
        delta.y += V[1][i] * scale;
        delta.z += V[2][i] * scale;
    }

    return massPoint + delta;
}

} // namespace

// --- Primitives & Column Intervals ---

VoxelPrimitive VoxelPrimitive::MakeSphere(const Mathematics::Vector3& center, float radius, VoxelMaterialId mat)
{
    VoxelPrimitive prim;
    prim.Type = PrimitiveType::Sphere;
    prim.CenterOrStart = center;
    prim.Radius = radius;
    prim.Material = mat;
    return prim;
}

VoxelPrimitive VoxelPrimitive::MakeBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents, VoxelMaterialId mat)
{
    VoxelPrimitive prim;
    prim.Type = PrimitiveType::Box;
    prim.CenterOrStart = center;
    prim.HalfExtentsOrEnd = halfExtents;
    prim.Material = mat;
    return prim;
}

VoxelPrimitive VoxelPrimitive::MakeCapsule(const Mathematics::Vector3& start, const Mathematics::Vector3& end, float radius, VoxelMaterialId mat)
{
    VoxelPrimitive prim;
    prim.Type = PrimitiveType::Capsule;
    prim.CenterOrStart = start;
    prim.HalfExtentsOrEnd = end;
    prim.Radius = radius;
    prim.Material = mat;
    return prim;
}

void ColumnIntervalMap::InsertInterval(std::int32_t x, std::int32_t z, float minY, float maxY, VoxelMaterialId material)
{
    if (minY > maxY || !std::isfinite(minY) || !std::isfinite(maxY))
        return;

    const ColumnKey key{x, z};
    std::vector<ColumnInterval>& intervals = Columns.GetOrInsert(key);
    intervals.push_back({minY, maxY, material});

    std::sort(intervals.begin(), intervals.end(), [](const ColumnInterval& a, const ColumnInterval& b) {
        if (a.MinY != b.MinY)
            return a.MinY < b.MinY;
        return a.MaxY < b.MaxY;
    });

    std::vector<ColumnInterval> merged;
    merged.reserve(intervals.size());
    for (const ColumnInterval& iv : intervals)
    {
        if (!merged.empty() && iv.MinY <= merged.back().MaxY && iv.Material == merged.back().Material)
            merged.back().MaxY = std::max(merged.back().MaxY, iv.MaxY);
        else
            merged.push_back(iv);
    }
    intervals = std::move(merged);
}

std::size_t ColumnIntervalMap::CountIntervals() const noexcept
{
    std::size_t total = 0;
    for (const auto& [key, list] : Columns)
    {
        (void)key;
        total += list.size();
    }
    return total;
}

ColumnIntervalMap BuildColumnIntervals(std::span<const VoxelPrimitive> primitives,
                                       int minX, int maxX,
                                       int minZ, int maxZ)
{
    ColumnIntervalMap map;
    for (int z = minZ; z <= maxZ; ++z)
    {
        const float pz = static_cast<float>(z) + 0.5f;
        for (int x = minX; x <= maxX; ++x)
        {
            const float px = static_cast<float>(x) + 0.5f;
            for (const VoxelPrimitive& prim : primitives)
            {
                float lo = 0.0f;
                float hi = 0.0f;
                if (ComputeColumnInterval(prim, px, pz, lo, hi))
                    map.InsertInterval(x, z, lo, hi, prim.Material);
            }
        }
    }
    return map;
}

VoxelChunk VoxelizePrimitivesToChunk(std::span<const VoxelPrimitive> primitives, VoxelChunkCoord coord)
{
    VoxelChunk chunk(coord);
    const ColumnIntervalMap map = BuildColumnIntervals(primitives, 0, kChunkSize - 1, 0, kChunkSize - 1);

    for (const auto& [key, intervals] : map.Columns)
    {
        if (key.X < 0 || key.X >= kChunkSize || key.Z < 0 || key.Z >= kChunkSize)
            continue;
        for (const ColumnInterval& iv : intervals)
        {
            const int yStart = std::max(0, static_cast<int>(std::floor(iv.MinY)));
            const int yEnd = std::min(kChunkSize - 1, static_cast<int>(std::floor(iv.MaxY)));
            for (int y = yStart; y <= yEnd; ++y)
            {
                const float cy = static_cast<float>(y) + 0.5f;
                if (cy >= iv.MinY && cy <= iv.MaxY)
                    chunk.Set(key.X, y, key.Z, iv.Material);
            }
        }
    }

    return chunk;
}

// --- SDF & Dual Contouring / Surface Net ---

const char* RemeshModeLabel(RemeshMode mode) noexcept
{
    switch (mode)
    {
    case RemeshMode::GreedyVoxel: return "Greedy Voxel";
    case RemeshMode::SurfaceNet: return "Surface Net";
    case RemeshMode::DualContouringQef: return "QEF Dual Contouring";
    }
    return "Greedy Voxel";
}

bool SdfGrid::IsValid() const noexcept
{
    if (SizeX < 2 || SizeY < 2 || SizeZ < 2 || CellSize <= 0.0f)
        return false;
    return Values.size() == static_cast<std::size_t>(SizeX) * SizeY * SizeZ;
}

float SdfGrid::Get(int x, int y, int z) const noexcept
{
    if (x < 0 || x >= SizeX || y < 0 || y >= SizeY || z < 0 || z >= SizeZ)
        return 1.0f;
    return Values[static_cast<std::size_t>(x + y * SizeX + z * SizeX * SizeY)];
}

void SdfGrid::Set(int x, int y, int z, float value) noexcept
{
    if (x < 0 || x >= SizeX || y < 0 || y >= SizeY || z < 0 || z >= SizeZ)
        return;
    Values[static_cast<std::size_t>(x + y * SizeX + z * SizeX * SizeY)] = value;
}

float SdfGrid::SampleLinear(const Mathematics::Vector3& worldPos) const noexcept
{
    if (!IsValid())
        return 1.0f;
    const float invCell = 1.0f / CellSize;
    const float gx = std::clamp((worldPos.x - Origin.x) * invCell, 0.0f, static_cast<float>(SizeX - 1));
    const float gy = std::clamp((worldPos.y - Origin.y) * invCell, 0.0f, static_cast<float>(SizeY - 1));
    const float gz = std::clamp((worldPos.z - Origin.z) * invCell, 0.0f, static_cast<float>(SizeZ - 1));

    const int x0 = std::min(static_cast<int>(std::floor(gx)), SizeX - 2);
    const int y0 = std::min(static_cast<int>(std::floor(gy)), SizeY - 2);
    const int z0 = std::min(static_cast<int>(std::floor(gz)), SizeZ - 2);

    const float tx = gx - static_cast<float>(x0);
    const float ty = gy - static_cast<float>(y0);
    const float tz = gz - static_cast<float>(z0);

    const float c000 = Get(x0, y0, z0);
    const float c100 = Get(x0 + 1, y0, z0);
    const float c010 = Get(x0, y0 + 1, z0);
    const float c110 = Get(x0 + 1, y0 + 1, z0);
    const float c001 = Get(x0, y0, z0 + 1);
    const float c101 = Get(x0 + 1, y0, z0 + 1);
    const float c011 = Get(x0, y0 + 1, z0 + 1);
    const float c111 = Get(x0 + 1, y0 + 1, z0 + 1);

    const float c00 = c000 + (c100 - c000) * tx;
    const float c10 = c010 + (c110 - c010) * tx;
    const float c01 = c001 + (c101 - c001) * tx;
    const float c11 = c011 + (c111 - c011) * tx;
    const float c0 = c00 + (c10 - c00) * ty;
    const float c1 = c01 + (c11 - c01) * ty;
    return c0 + (c1 - c0) * tz;
}

Mathematics::Vector3 SdfGrid::ComputeGradient(const Mathematics::Vector3& worldPos) const noexcept
{
    const float eps = std::max(0.25f * CellSize, 1e-3f);
    const float dx = SampleLinear(worldPos + Mathematics::Vector3(eps, 0.0f, 0.0f)) -
                     SampleLinear(worldPos - Mathematics::Vector3(eps, 0.0f, 0.0f));
    const float dy = SampleLinear(worldPos + Mathematics::Vector3(0.0f, eps, 0.0f)) -
                     SampleLinear(worldPos - Mathematics::Vector3(0.0f, eps, 0.0f));
    const float dz = SampleLinear(worldPos + Mathematics::Vector3(0.0f, 0.0f, eps)) -
                     SampleLinear(worldPos - Mathematics::Vector3(0.0f, 0.0f, eps));
    return Mathematics::Vector3(dx, dy, dz).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

SdfGrid BuildSdfFromPrimitives(std::span<const VoxelPrimitive> primitives,
                               int sizeX,
                               int sizeY,
                               int sizeZ,
                               const Mathematics::Vector3& origin,
                               float cellSize)
{
    SdfGrid grid;
    grid.SizeX = std::max(2, sizeX);
    grid.SizeY = std::max(2, sizeY);
    grid.SizeZ = std::max(2, sizeZ);
    grid.Origin = origin;
    grid.CellSize = std::max(1e-3f, cellSize);
    grid.Values.assign(static_cast<std::size_t>(grid.SizeX) * grid.SizeY * grid.SizeZ, 1.0f);

    for (int z = 0; z < grid.SizeZ; ++z)
    {
        for (int y = 0; y < grid.SizeY; ++y)
        {
            for (int x = 0; x < grid.SizeX; ++x)
            {
                const Mathematics::Vector3 pos(
                    origin.x + static_cast<float>(x) * grid.CellSize,
                    origin.y + static_cast<float>(y) * grid.CellSize,
                    origin.z + static_cast<float>(z) * grid.CellSize);
                float minDist = std::numeric_limits<float>::max();
                for (const VoxelPrimitive& prim : primitives)
                    minDist = std::min(minDist, EvaluatePrimitiveSdf(prim, pos));
                grid.Set(x, y, z, minDist);
            }
        }
    }

    return grid;
}

SdfGrid BuildSdfFromChunk(const VoxelChunk& chunk, int padding)
{
    const int pad = std::clamp(padding, 1, 4);
    const int dim = kChunkSize + pad * 2;
    SdfGrid grid;
    grid.SizeX = dim;
    grid.SizeY = dim;
    grid.SizeZ = dim;
    grid.Origin = Mathematics::Vector3(static_cast<float>(-pad), static_cast<float>(-pad), static_cast<float>(-pad));
    grid.CellSize = 1.0f;
    grid.Values.assign(static_cast<std::size_t>(dim) * dim * dim, 1.0f);

    for (int z = 0; z < dim; ++z)
    {
        for (int y = 0; y < dim; ++y)
        {
            for (int x = 0; x < dim; ++x)
            {
                const int cx = x - pad;
                const int cy = y - pad;
                const int cz = z - pad;
                const bool solid = VoxelChunk::IsInBounds(cx, cy, cz) && chunk.Get(cx, cy, cz) != kMaterialAir;
                grid.Set(x, y, z, solid ? -0.5f : 0.5f);
            }
        }
    }
    return grid;
}

float RemeshMesh::ComputeSurfaceArea() const noexcept
{
    float totalArea = 0.0f;
    for (std::size_t i = 0; i + 2 < Indices.size(); i += 3)
    {
        const Mathematics::Vector3& a = Vertices[Indices[i]];
        const Mathematics::Vector3& b = Vertices[Indices[i + 1]];
        const Mathematics::Vector3& c = Vertices[Indices[i + 2]];
        totalArea += 0.5f * Mathematics::Vector3::Cross(b - a, c - a).Length();
    }
    return totalArea;
}

RemeshMesh RemeshSdf(const SdfGrid& sdf, bool useQef, float qefRegularization)
{
    RemeshMesh mesh;
    if (!sdf.IsValid())
        return mesh;

    const int cellsX = sdf.SizeX - 1;
    const int cellsY = sdf.SizeY - 1;
    const int cellsZ = sdf.SizeZ - 1;
    const std::size_t cellCount = static_cast<std::size_t>(cellsX) * cellsY * cellsZ;

    constexpr std::uint32_t kNoVertex = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> cellToVertex(cellCount, kNoVertex);

    const auto cellIndex = [&](int cx, int cy, int cz) noexcept -> std::size_t {
        return static_cast<std::size_t>(cx + cy * cellsX + cz * cellsX * cellsY);
    };

    constexpr int kCornerOffsets[8][3] = {
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0},
        {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}
    };
    constexpr int kCellEdges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7},
        {0, 2}, {1, 3}, {4, 6}, {5, 7},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}
    };

    const float reg = std::max(1e-4f, qefRegularization);

    // Phase 1: place one vertex per sign-changing cell (Surface-Net mass point or regularized QEF).
    for (int cz = 0; cz < cellsZ; ++cz)
    {
        for (int cy = 0; cy < cellsY; ++cy)
        {
            for (int cx = 0; cx < cellsX; ++cx)
            {
                float values[8];
                std::uint8_t insideMask = 0;
                for (int c = 0; c < 8; ++c)
                {
                    values[c] = sdf.Get(cx + kCornerOffsets[c][0], cy + kCornerOffsets[c][1], cz + kCornerOffsets[c][2]);
                    if (values[c] < 0.0f)
                        insideMask |= static_cast<std::uint8_t>(1u << c);
                }

                if (insideMask == 0 || insideMask == 0xFF)
                    continue;

                Mathematics::Vector3 massPoint(0.0f, 0.0f, 0.0f);
                int crossingCount = 0;

                std::array<std::array<float, 3>, 3> ata{};
                Mathematics::Vector3 atb(0.0f, 0.0f, 0.0f);

                const Mathematics::Vector3 cellMin(
                    sdf.Origin.x + static_cast<float>(cx) * sdf.CellSize,
                    sdf.Origin.y + static_cast<float>(cy) * sdf.CellSize,
                    sdf.Origin.z + static_cast<float>(cz) * sdf.CellSize);
                const Mathematics::Vector3 cellMax = cellMin + Mathematics::Vector3(sdf.CellSize, sdf.CellSize, sdf.CellSize);

                for (int e = 0; e < 12; ++e)
                {
                    const int i0 = kCellEdges[e][0];
                    const int i1 = kCellEdges[e][1];
                    const float v0 = values[i0];
                    const float v1 = values[i1];
                    if ((v0 < 0.0f) == (v1 < 0.0f))
                        continue;

                    const float denom = v0 - v1;
                    const float t = (std::abs(denom) > 1e-8f) ? std::clamp(v0 / denom, 0.0f, 1.0f) : 0.5f;

                    const Mathematics::Vector3 p0 = cellMin + Mathematics::Vector3(
                        static_cast<float>(kCornerOffsets[i0][0]),
                        static_cast<float>(kCornerOffsets[i0][1]),
                        static_cast<float>(kCornerOffsets[i0][2])) * sdf.CellSize;
                    const Mathematics::Vector3 p1 = cellMin + Mathematics::Vector3(
                        static_cast<float>(kCornerOffsets[i1][0]),
                        static_cast<float>(kCornerOffsets[i1][1]),
                        static_cast<float>(kCornerOffsets[i1][2])) * sdf.CellSize;
                    const Mathematics::Vector3 crossPos = p0 + (p1 - p0) * t;

                    massPoint = massPoint + crossPos;
                    ++crossingCount;

                    if (useQef)
                    {
                        const Mathematics::Vector3 normal = sdf.ComputeGradient(crossPos);
                        for (int r = 0; r < 3; ++r)
                        {
                            for (int col = 0; col < 3; ++col)
                                ata[static_cast<std::size_t>(r)][static_cast<std::size_t>(col)] += normal[r] * normal[col];
                        }
                        const float d = Mathematics::Vector3::Dot(normal, crossPos);
                        atb = atb + normal * d;
                    }
                }

                if (crossingCount == 0)
                    continue;

                massPoint = massPoint * (1.0f / static_cast<float>(crossingCount));
                Mathematics::Vector3 vertexPos = massPoint;
                if (useQef)
                {
                    const Mathematics::Vector3 solved = SolveRegularizedQef(ata, atb, massPoint, reg);
                    vertexPos = Mathematics::Vector3(
                        std::clamp(solved.x, cellMin.x, cellMax.x),
                        std::clamp(solved.y, cellMin.y, cellMax.y),
                        std::clamp(solved.z, cellMin.z, cellMax.z));
                }

                cellToVertex[cellIndex(cx, cy, cz)] = static_cast<std::uint32_t>(mesh.Vertices.size());
                mesh.Vertices.push_back(vertexPos);
                mesh.Normals.push_back(sdf.ComputeGradient(vertexPos));
            }
        }
    }

    // Phase 2: connect each interior sign-changing grid edge to its 4 adjacent cells as a manifold quad.
    const auto emitEdgeQuad = [&](std::uint32_t v0, std::uint32_t v1, std::uint32_t v2, std::uint32_t v3, bool flip) {
        if (v0 == kNoVertex || v1 == kNoVertex || v2 == kNoVertex || v3 == kNoVertex)
            return;
        RemeshQuad quad;
        if (!flip)
            quad.VertexIndices = {v0, v1, v2, v3};
        else
            quad.VertexIndices = {v0, v3, v2, v1};

        mesh.Quads.push_back(quad);
        mesh.Indices.insert(mesh.Indices.end(), {
            quad.VertexIndices[0], quad.VertexIndices[1], quad.VertexIndices[2],
            quad.VertexIndices[0], quad.VertexIndices[2], quad.VertexIndices[3]
        });
    };

    for (int axis = 0; axis < 3; ++axis)
    {
        const int uAxis = (axis + 1) % 3;
        const int vAxis = (axis + 2) % 3;

        const int dims[3] = {sdf.SizeX, sdf.SizeY, sdf.SizeZ};
        for (int z = 0; z < dims[2]; ++z)
        {
            for (int y = 0; y < dims[1]; ++y)
            {
                for (int x = 0; x < dims[0]; ++x)
                {
                    int p0[3] = {x, y, z};
                    if (p0[axis] >= dims[axis] - 1)
                        continue;
                    if (p0[uAxis] <= 0 || p0[uAxis] >= dims[uAxis] - 1)
                        continue;
                    if (p0[vAxis] <= 0 || p0[vAxis] >= dims[vAxis] - 1)
                        continue;

                    int p1[3] = {x, y, z};
                    p1[axis] += 1;

                    const float s0 = sdf.Get(p0[0], p0[1], p0[2]);
                    const float s1 = sdf.Get(p1[0], p1[1], p1[2]);
                    if ((s0 < 0.0f) == (s1 < 0.0f))
                        continue;

                    int c0[3] = {x, y, z};
                    c0[uAxis] -= 1;
                    c0[vAxis] -= 1;

                    int c1[3] = {x, y, z};
                    c1[vAxis] -= 1;

                    int c2[3] = {x, y, z};

                    int c3[3] = {x, y, z};
                    c3[uAxis] -= 1;

                    const bool flip = (s0 >= 0.0f);
                    emitEdgeQuad(cellToVertex[cellIndex(c0[0], c0[1], c0[2])],
                                 cellToVertex[cellIndex(c1[0], c1[1], c1[2])],
                                 cellToVertex[cellIndex(c2[0], c2[1], c2[2])],
                                 cellToVertex[cellIndex(c3[0], c3[1], c3[2])],
                                 flip);
                }
            }
        }
    }

    return mesh;
}

ManifoldReport VerifyWatertightManifold(const RemeshMesh& mesh)
{
    ManifoldReport report;
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edgeCounts;

    for (const RemeshQuad& quad : mesh.Quads)
    {
        for (int i = 0; i < 4; ++i)
        {
            const std::uint32_t a = quad.VertexIndices[static_cast<std::size_t>(i)];
            const std::uint32_t b = quad.VertexIndices[static_cast<std::size_t>((i + 1) & 3)];
            ++edgeCounts[{a, b}];
        }
    }

    for (const auto& [edge, count] : edgeCounts)
    {
        if (count != 1)
        {
            ++report.NonManifoldEdges;
            continue;
        }
        const auto oppIt = edgeCounts.find({edge.second, edge.first});
        if (oppIt == edgeCounts.end())
            ++report.BoundaryEdges;
        else if (oppIt->second == 1 && edge.first < edge.second)
            ++report.MatchedEdgePairs;
    }

    report.IsWatertight = !mesh.Quads.empty() &&
                          report.BoundaryEdges == 0 &&
                          report.NonManifoldEdges == 0;
    return report;
}

// --- Sparse 8x8x8 Volume File Exchange (LSV8) ---

std::int32_t SparseVolume8::FloorDiv(std::int32_t value, std::int32_t divisor) noexcept
{
    std::int32_t q = value / divisor;
    std::int32_t r = value % divisor;
    if (r != 0 && ((r < 0) != (divisor < 0)))
        --q;
    return q;
}

SparseVolume8::BlockCoord SparseVolume8::VoxelToLeafCoord(std::int32_t x, std::int32_t y, std::int32_t z) noexcept
{
    return {
        FloorDiv(x, kSparseLeafDim),
        FloorDiv(y, kSparseLeafDim),
        FloorDiv(z, kSparseLeafDim)
    };
}

SparseVolume8::BlockCoord SparseVolume8::LeafToInternalCoord(const BlockCoord& leafCoord) noexcept
{
    return {
        FloorDiv(leafCoord.X, kSparseInternalDim),
        FloorDiv(leafCoord.Y, kSparseInternalDim),
        FloorDiv(leafCoord.Z, kSparseInternalDim)
    };
}

SparseVolume8::SparseVolume8(float backgroundValue)
    : m_BackgroundValue(backgroundValue)
{
}

void SparseVolume8::Clear()
{
    m_Leaves.clear();
    m_InternalNodes.clear();
}

void SparseVolume8::SetVoxel(std::int32_t x, std::int32_t y, std::int32_t z, float value)
{
    const BlockCoord leafCoord = VoxelToLeafCoord(x, y, z);
    const int lx = x - leafCoord.X * kSparseLeafDim;
    const int ly = y - leafCoord.Y * kSparseLeafDim;
    const int lz = z - leafCoord.Z * kSparseLeafDim;
    const int bitIdx = lx + ly * kSparseLeafDim + lz * kSparseLeafDim * kSparseLeafDim;

    LeafBlock& leaf = m_Leaves[leafCoord];
    leaf.ActiveMask[static_cast<std::size_t>(bitIdx >> 6)] |= (1ULL << (bitIdx & 63));
    leaf.Values[static_cast<std::size_t>(bitIdx)] = value;

    const BlockCoord internalCoord = LeafToInternalCoord(leafCoord);
    const int ix = leafCoord.X - internalCoord.X * kSparseInternalDim;
    const int iy = leafCoord.Y - internalCoord.Y * kSparseInternalDim;
    const int iz = leafCoord.Z - internalCoord.Z * kSparseInternalDim;
    const int childBit = ix | (iy << 2) | (iz << 4);
    m_InternalNodes[internalCoord].ChildMask |= (1ULL << childBit);
}

float SparseVolume8::GetVoxel(std::int32_t x, std::int32_t y, std::int32_t z) const noexcept
{
    const BlockCoord leafCoord = VoxelToLeafCoord(x, y, z);
    const auto it = m_Leaves.find(leafCoord);
    if (it == m_Leaves.end())
        return m_BackgroundValue;

    const int lx = x - leafCoord.X * kSparseLeafDim;
    const int ly = y - leafCoord.Y * kSparseLeafDim;
    const int lz = z - leafCoord.Z * kSparseLeafDim;
    const int bitIdx = lx + ly * kSparseLeafDim + lz * kSparseLeafDim * kSparseLeafDim;
    const std::uint64_t word = it->second.ActiveMask[static_cast<std::size_t>(bitIdx >> 6)];
    if ((word & (1ULL << (bitIdx & 63))) == 0)
        return m_BackgroundValue;
    return it->second.Values[static_cast<std::size_t>(bitIdx)];
}

bool SparseVolume8::IsActive(std::int32_t x, std::int32_t y, std::int32_t z) const noexcept
{
    const BlockCoord leafCoord = VoxelToLeafCoord(x, y, z);
    const auto it = m_Leaves.find(leafCoord);
    if (it == m_Leaves.end())
        return false;
    const int lx = x - leafCoord.X * kSparseLeafDim;
    const int ly = y - leafCoord.Y * kSparseLeafDim;
    const int lz = z - leafCoord.Z * kSparseLeafDim;
    const int bitIdx = lx + ly * kSparseLeafDim + lz * kSparseLeafDim * kSparseLeafDim;
    return (it->second.ActiveMask[static_cast<std::size_t>(bitIdx >> 6)] & (1ULL << (bitIdx & 63))) != 0;
}

void SparseVolume8::BuildFromChunk(const VoxelChunk& chunk)
{
    Clear();
    m_BackgroundValue = 0.0f;
    for (int z = 0; z < kChunkSize; ++z)
    {
        for (int y = 0; y < kChunkSize; ++y)
        {
            for (int x = 0; x < kChunkSize; ++x)
            {
                const VoxelMaterialId mat = chunk.Get(x, y, z);
                if (mat != kMaterialAir)
                    SetVoxel(x, y, z, static_cast<float>(mat));
            }
        }
    }
}

void SparseVolume8::BuildFromSdf(const SdfGrid& sdf, float activeThreshold)
{
    Clear();
    m_BackgroundValue = 1.0f;
    if (!sdf.IsValid())
        return;

    for (int z = 0; z < sdf.SizeZ; ++z)
    {
        for (int y = 0; y < sdf.SizeY; ++y)
        {
            for (int x = 0; x < sdf.SizeX; ++x)
            {
                const float value = sdf.Get(x, y, z);
                if (std::abs(value) <= activeThreshold)
                    SetVoxel(x, y, z, value);
            }
        }
    }
}

std::size_t SparseVolume8::CountActiveVoxels() const noexcept
{
    std::size_t count = 0;
    for (const auto& [coord, leaf] : m_Leaves)
    {
        (void)coord;
        for (const std::uint64_t word : leaf.ActiveMask)
            count += static_cast<std::size_t>(std::popcount(word));
    }
    return count;
}

SparseVolumeBounds SparseVolume8::ComputeActiveBounds() const noexcept
{
    SparseVolumeBounds bounds;
    bool initialized = false;

    for (const auto& [coord, leaf] : m_Leaves)
    {
        for (int bitIdx = 0; bitIdx < kSparseLeafVolume; ++bitIdx)
        {
            if ((leaf.ActiveMask[static_cast<std::size_t>(bitIdx >> 6)] & (1ULL << (bitIdx & 63))) == 0)
                continue;
            const int lx = bitIdx & 7;
            const int ly = (bitIdx >> 3) & 7;
            const int lz = (bitIdx >> 6) & 7;
            const std::int32_t vx = coord.X * kSparseLeafDim + lx;
            const std::int32_t vy = coord.Y * kSparseLeafDim + ly;
            const std::int32_t vz = coord.Z * kSparseLeafDim + lz;
            if (!initialized)
            {
                bounds.Valid = true;
                bounds.MinX = bounds.MaxX = vx;
                bounds.MinY = bounds.MaxY = vy;
                bounds.MinZ = bounds.MaxZ = vz;
                initialized = true;
            }
            else
            {
                bounds.MinX = std::min(bounds.MinX, vx);
                bounds.MinY = std::min(bounds.MinY, vy);
                bounds.MinZ = std::min(bounds.MinZ, vz);
                bounds.MaxX = std::max(bounds.MaxX, vx);
                bounds.MaxY = std::max(bounds.MaxY, vy);
                bounds.MaxZ = std::max(bounds.MaxZ, vz);
            }
        }
    }
    return bounds;
}

std::size_t SparseVolume8::SerializedByteSize() const noexcept
{
    return sizeof(Lsv8Header) +
           m_InternalNodes.size() * (sizeof(BlockCoord) + sizeof(std::uint64_t)) +
           m_Leaves.size() * (sizeof(BlockCoord) + sizeof(LeafBlock));
}

bool SparseVolume8::WriteToBytes(std::vector<std::uint8_t>& outBytes) const
{
    outBytes.clear();
    outBytes.reserve(SerializedByteSize());

    const SparseVolumeBounds bounds = ComputeActiveBounds();
    Lsv8Header header;
    header.BackgroundValue = m_BackgroundValue;
    header.InternalNodeCount = static_cast<std::uint32_t>(m_InternalNodes.size());
    header.LeafBlockCount = static_cast<std::uint32_t>(m_Leaves.size());
    if (bounds.Valid)
    {
        header.BoundsMinX = bounds.MinX;
        header.BoundsMinY = bounds.MinY;
        header.BoundsMinZ = bounds.MinZ;
        header.BoundsMaxX = bounds.MaxX;
        header.BoundsMaxY = bounds.MaxY;
        header.BoundsMaxZ = bounds.MaxZ;
    }

    AppendBytes(outBytes, &header, sizeof(header));

    for (const auto& [coord, node] : m_InternalNodes)
    {
        AppendBytes(outBytes, &coord, sizeof(coord));
        AppendBytes(outBytes, &node.ChildMask, sizeof(node.ChildMask));
    }

    for (const auto& [coord, leaf] : m_Leaves)
    {
        AppendBytes(outBytes, &coord, sizeof(coord));
        AppendBytes(outBytes, leaf.ActiveMask.data(), sizeof(leaf.ActiveMask));
        AppendBytes(outBytes, leaf.Values.data(), sizeof(leaf.Values));
    }

    return true;
}

bool SparseVolume8::ReadFromBytes(std::span<const std::uint8_t> bytes)
{
    std::size_t offset = 0;
    Lsv8Header header{};
    if (!ReadBytes(bytes, offset, &header, sizeof(header)))
        return false;
    if (header.Magic != kLsv8Magic || header.Version != kLsv8Version)
        return false;

    const std::size_t expectedSize =
        sizeof(Lsv8Header) +
        static_cast<std::size_t>(header.InternalNodeCount) * (sizeof(BlockCoord) + sizeof(std::uint64_t)) +
        static_cast<std::size_t>(header.LeafBlockCount) * (sizeof(BlockCoord) + sizeof(LeafBlock));
    if (bytes.size() < expectedSize)
        return false;

    Clear();
    m_BackgroundValue = header.BackgroundValue;

    for (std::uint32_t i = 0; i < header.InternalNodeCount; ++i)
    {
        BlockCoord coord{};
        std::uint64_t childMask = 0;
        if (!ReadBytes(bytes, offset, &coord, sizeof(coord)) ||
            !ReadBytes(bytes, offset, &childMask, sizeof(childMask)))
        {
            Clear();
            return false;
        }
        m_InternalNodes[coord] = InternalNode{childMask};
    }

    for (std::uint32_t i = 0; i < header.LeafBlockCount; ++i)
    {
        BlockCoord coord{};
        LeafBlock leaf{};
        if (!ReadBytes(bytes, offset, &coord, sizeof(coord)) ||
            !ReadBytes(bytes, offset, leaf.ActiveMask.data(), sizeof(leaf.ActiveMask)) ||
            !ReadBytes(bytes, offset, leaf.Values.data(), sizeof(leaf.Values)))
        {
            Clear();
            return false;
        }
        m_Leaves[coord] = leaf;
    }

    return true;
}

bool SparseVolume8::WriteToFile(const std::string& path) const
{
    std::vector<std::uint8_t> bytes;
    if (!WriteToBytes(bytes))
        return false;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
        return false;
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return file.good();
}

bool SparseVolume8::ReadFromFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    const std::streamsize size = file.tellg();
    if (size < static_cast<std::streamsize>(sizeof(Lsv8Header)))
        return false;
    file.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), size))
        return false;
    return ReadFromBytes(bytes);
}

} // namespace GameEngine::VoxelWorld
