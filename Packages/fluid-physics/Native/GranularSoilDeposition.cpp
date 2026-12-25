#include "GranularSoilDeposition.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace GameEngine::FluidPhysics
{
namespace
{

constexpr std::array<std::pair<int, int>, 4> kOrthoNeighbors{{
    {1, 0},
    {-1, 0},
    {0, 1},
    {0, -1},
}};

constexpr std::array<std::pair<int, int>, 8> kAllNeighbors{{
    {1, 0},
    {-1, 0},
    {0, 1},
    {0, -1},
    {1, 1},
    {1, -1},
    {-1, 1},
    {-1, -1},
}};

} // namespace

GranularSoilDeposition::GranularSoilDeposition(const SoilDepositionParameters& params)
{
    Configure(params);
}

void GranularSoilDeposition::Configure(const SoilDepositionParameters& params)
{
    m_Params = params;
    m_Params.Nx = std::max(m_Params.Nx, 3);
    m_Params.Ny = std::max(m_Params.Ny, 3);
    m_Params.Nz = std::max(m_Params.Nz, 3);
    m_Params.VoxelSize = std::max(m_Params.VoxelSize, 1.0e-3f);
    m_Params.AngleOfReposeDeg = std::clamp(m_Params.AngleOfReposeDeg, 5.0f, 80.0f);
    m_Params.ReposeCheckRadius = std::clamp(m_Params.ReposeCheckRadius, 1, 8);
    m_Params.ReposeToleranceVoxels = std::clamp(m_Params.ReposeToleranceVoxels, 0.1f, 1.5f);
    m_Params.MaxAvalancheSteps = std::max(m_Params.MaxAvalancheSteps, 1);

    const float rad = m_Params.AngleOfReposeDeg * (std::numbers::pi_v<float> / 180.0f);
    m_TanRepose = std::tan(rad);

    const std::size_t voxelCount =
        static_cast<std::size_t>(m_Params.Nx) *
        static_cast<std::size_t>(m_Params.Ny) *
        static_cast<std::size_t>(m_Params.Nz);
    const std::size_t columnCount =
        static_cast<std::size_t>(m_Params.Nx) *
        static_cast<std::size_t>(m_Params.Nz);

    m_Voxels.assign(voxelCount, SoilMaterial::Air);
    m_ColumnCache.assign(columnCount, SoilColumnCache{});
    RebuildAllColumnCaches();
}

std::size_t GranularSoilDeposition::VoxelIndex(int x, int y, int z) const
{
    return (static_cast<std::size_t>(z) * static_cast<std::size_t>(m_Params.Ny) +
            static_cast<std::size_t>(y)) *
               static_cast<std::size_t>(m_Params.Nx) +
           static_cast<std::size_t>(x);
}

std::size_t GranularSoilDeposition::ColumnIndex(int x, int z) const
{
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(m_Params.Nx) +
           static_cast<std::size_t>(x);
}

bool GranularSoilDeposition::IsInside(int x, int y, int z) const
{
    return x >= 0 && x < m_Params.Nx &&
           y >= 0 && y < m_Params.Ny &&
           z >= 0 && z < m_Params.Nz;
}

bool GranularSoilDeposition::IsInsideXZ(int x, int z) const
{
    return x >= 0 && x < m_Params.Nx &&
           z >= 0 && z < m_Params.Nz;
}

void GranularSoilDeposition::Clear(bool keepBedrock)
{
    if (keepBedrock)
    {
        for (SoilMaterial& m : m_Voxels)
        {
            if (m == SoilMaterial::Soil)
            {
                m = SoilMaterial::Air;
            }
        }
    }
    else
    {
        std::fill(m_Voxels.begin(), m_Voxels.end(), SoilMaterial::Air);
    }
    RebuildAllColumnCaches();
}

void GranularSoilDeposition::SetMaterial(int x, int y, int z, SoilMaterial material)
{
    if (!IsInside(x, y, z))
    {
        return;
    }
    m_Voxels[VoxelIndex(x, y, z)] = material;
    UpdateColumnCache(x, z);
}

SoilMaterial GranularSoilDeposition::GetMaterial(int x, int y, int z) const
{
    if (!IsInside(x, y, z))
    {
        return SoilMaterial::Air;
    }
    return m_Voxels[VoxelIndex(x, y, z)];
}

void GranularSoilDeposition::FillBedrockFloor(int height)
{
    const int clampedH = std::clamp(height, 0, m_Params.Ny);
    for (int z = 0; z < m_Params.Nz; ++z)
    {
        for (int x = 0; x < m_Params.Nx; ++x)
        {
            for (int y = 0; y < clampedH; ++y)
            {
                m_Voxels[VoxelIndex(x, y, z)] = SoilMaterial::Bedrock;
            }
        }
    }
    RebuildAllColumnCaches();
}

void GranularSoilDeposition::UpdateColumnCache(int x, int z)
{
    if (!IsInsideXZ(x, z))
    {
        return;
    }
    int topSolid = -1;
    int lowestAir = m_Params.Ny;
    int airCount = 0;

    for (int y = 0; y < m_Params.Ny; ++y)
    {
        if (m_Voxels[VoxelIndex(x, y, z)] == SoilMaterial::Air)
        {
            if (lowestAir == m_Params.Ny)
            {
                lowestAir = y;
            }
            ++airCount;
        }
        else
        {
            topSolid = y;
        }
    }

    SoilColumnCache& cache = m_ColumnCache[ColumnIndex(x, z)];
    cache.TopSolidY = topSolid;
    cache.LowestAirY = lowestAir;
    cache.AirVoxelCount = airCount;
}

void GranularSoilDeposition::RebuildAllColumnCaches()
{
    for (int z = 0; z < m_Params.Nz; ++z)
    {
        for (int x = 0; x < m_Params.Nx; ++x)
        {
            UpdateColumnCache(x, z);
        }
    }
}

const SoilColumnCache& GranularSoilDeposition::GetColumnCache(int x, int z) const
{
    static const SoilColumnCache kEmpty{-1, 0, 0};
    if (!IsInsideXZ(x, z))
    {
        return kEmpty;
    }
    return m_ColumnCache[ColumnIndex(x, z)];
}

int GranularSoilDeposition::GetTopSolidY(int x, int z) const
{
    if (!IsInsideXZ(x, z))
    {
        return -1;
    }
    return m_ColumnCache[ColumnIndex(x, z)].TopSolidY;
}

bool GranularSoilDeposition::VerifyColumnCache() const
{
    for (int z = 0; z < m_Params.Nz; ++z)
    {
        for (int x = 0; x < m_Params.Nx; ++x)
        {
            int topSolid = -1;
            int lowestAir = m_Params.Ny;
            int airCount = 0;
            for (int y = 0; y < m_Params.Ny; ++y)
            {
                if (m_Voxels[VoxelIndex(x, y, z)] == SoilMaterial::Air)
                {
                    if (lowestAir == m_Params.Ny)
                    {
                        lowestAir = y;
                    }
                    ++airCount;
                }
                else
                {
                    topSolid = y;
                }
            }
            const SoilColumnCache& cached = m_ColumnCache[ColumnIndex(x, z)];
            if (cached.TopSolidY != topSolid ||
                cached.LowestAirY != lowestAir ||
                cached.AirVoxelCount != airCount)
            {
                return false;
            }
        }
    }
    return true;
}

bool GranularSoilDeposition::FindSteepestReposeViolation(int sourceX, int sourceZ,
                                                         int x, int z, int candidateY,
                                                         int& outNextX, int& outNextZ) const
{
    const int radius = m_Params.ReposeCheckRadius;
    const float tol = m_Params.ReposeToleranceVoxels;

    // 1. Check multi-cell source-anchored angle-of-repose envelope.
    bool violated = false;
    float worstExcess = 0.0f;
    int targetX = x;
    int targetZ = z;
    int bestTargetDistSq = std::numeric_limits<int>::max();

    for (int dz = -radius; dz <= radius; ++dz)
    {
        for (int dx = -radius; dx <= radius; ++dx)
        {
            if (dx == 0 && dz == 0)
            {
                continue;
            }
            const int nx = x + dx;
            const int nz = z + dz;
            if (!IsInsideXZ(nx, nz))
            {
                continue;
            }
            const int neighborTop = m_ColumnCache[ColumnIndex(nx, nz)].TopSolidY;
            const float dist = std::sqrt(static_cast<float>(dx * dx + dz * dz));
            const float allowedDelta = m_TanRepose * dist + tol;
            const float actualDelta = static_cast<float>(candidateY - neighborTop);
            const float excess = actualDelta - allowedDelta;

            if (excess > 0.0f)
            {
                const int dSourceX = nx - sourceX;
                const int dSourceZ = nz - sourceZ;
                const int distSourceSq = dSourceX * dSourceX + dSourceZ * dSourceZ;
                if (excess > worstExcess + 1.0e-4f ||
                    (std::abs(excess - worstExcess) <= 1.0e-4f && distSourceSq < bestTargetDistSq))
                {
                    violated = true;
                    worstExcess = excess;
                    targetX = nx;
                    targetZ = nz;
                    bestTargetDistSq = distSourceSq;
                }
            }
        }
    }

    // 2. Explicit local needle-spike guard: prevent placing a column >= 2 voxels above
    // every orthogonal neighbor regardless of steep repose angle.
    if (!violated && m_Params.PreventNeedleSpikes)
    {
        int maxOrthoTop = std::numeric_limits<int>::min();
        int lowestOrthoX = x;
        int lowestOrthoZ = z;
        int lowestOrthoTop = std::numeric_limits<int>::max();
        int lowestOrthoSourceDistSq = std::numeric_limits<int>::max();
        bool hasAnyOrtho = false;

        for (const auto& [dx, dz] : kOrthoNeighbors)
        {
            const int nx = x + dx;
            const int nz = z + dz;
            if (!IsInsideXZ(nx, nz))
            {
                continue;
            }
            hasAnyOrtho = true;
            const int nTop = m_ColumnCache[ColumnIndex(nx, nz)].TopSolidY;
            maxOrthoTop = std::max(maxOrthoTop, nTop);

            const int sdx = nx - sourceX;
            const int sdz = nz - sourceZ;
            const int sDistSq = sdx * sdx + sdz * sdz;
            if (nTop < lowestOrthoTop ||
                (nTop == lowestOrthoTop && sDistSq < lowestOrthoSourceDistSq))
            {
                lowestOrthoTop = nTop;
                lowestOrthoX = nx;
                lowestOrthoZ = nz;
                lowestOrthoSourceDistSq = sDistSq;
            }
        }

        if (hasAnyOrtho && candidateY - maxOrthoTop >= 2)
        {
            outNextX = lowestOrthoX;
            outNextZ = lowestOrthoZ;
            return true;
        }
    }

    if (!violated)
    {
        return false;
    }

    // Step one immediate neighbor cell downhill toward the violated target (or lowest neighbor).
    int bestStepX = x;
    int bestStepZ = z;
    float bestScore = -std::numeric_limits<float>::max();
    const int curTop = candidateY - 1;

    for (const auto& [dx, dz] : kAllNeighbors)
    {
        const int nx = x + dx;
        const int nz = z + dz;
        if (!IsInsideXZ(nx, nz))
        {
            continue;
        }
        const int nTop = m_ColumnCache[ColumnIndex(nx, nz)].TopSolidY;
        if (nTop >= m_Params.Ny - 1)
        {
            continue;
        }
        if (nTop > curTop)
        {
            continue;
        }

        const float drop = static_cast<float>(curTop - nTop);
        const float distToTargetBefore = std::sqrt(
            static_cast<float>((x - targetX) * (x - targetX) + (z - targetZ) * (z - targetZ)));
        const float distToTargetAfter = std::sqrt(
            static_cast<float>((nx - targetX) * (nx - targetX) + (nz - targetZ) * (nz - targetZ)));
        const float progress = distToTargetBefore - distToTargetAfter;
        const float stepLen = std::sqrt(static_cast<float>(dx * dx + dz * dz));

        // Deterministic radial tie-breaker anchored to source for symmetric cones.
        const int sdx = nx - sourceX;
        const int sdz = nz - sourceZ;
        const float sourceBias = -0.001f * static_cast<float>(sdx * sdx + sdz * sdz);
        const float score = (progress * 2.0f + drop * 1.25f) / stepLen + sourceBias;

        if (score > bestScore)
        {
            bestScore = score;
            bestStepX = nx;
            bestStepZ = nz;
        }
    }

    if (bestStepX == x && bestStepZ == z)
    {
        return false;
    }

    outNextX = bestStepX;
    outNextZ = bestStepZ;
    return true;
}

bool GranularSoilDeposition::DepositGrain(int sourceX, int sourceZ,
                                          int* outX, int* outY, int* outZ)
{
    if (!IsInsideXZ(sourceX, sourceZ))
    {
        return false;
    }

    int curX = sourceX;
    int curZ = sourceZ;

    for (int step = 0; step < m_Params.MaxAvalancheSteps; ++step)
    {
        const int topY = m_ColumnCache[ColumnIndex(curX, curZ)].TopSolidY;
        const int candidateY = topY + 1;
        if (candidateY >= m_Params.Ny)
        {
            // Column hit ceiling; attempt downhill neighbor before failing.
            int nextX = curX;
            int nextZ = curZ;
            if (!FindSteepestReposeViolation(sourceX, sourceZ, curX, curZ, candidateY, nextX, nextZ))
            {
                return false;
            }
            curX = nextX;
            curZ = nextZ;
            continue;
        }

        int nextX = curX;
        int nextZ = curZ;
        if (FindSteepestReposeViolation(sourceX, sourceZ, curX, curZ, candidateY, nextX, nextZ))
        {
            curX = nextX;
            curZ = nextZ;
            continue;
        }

        // Solid-support invariant: never create floating soil.
        if (candidateY > 0 && GetMaterial(curX, candidateY - 1, curZ) == SoilMaterial::Air)
        {
            return false;
        }

        m_Voxels[VoxelIndex(curX, candidateY, curZ)] = SoilMaterial::Soil;
        UpdateColumnCache(curX, curZ);

        if (outX) *outX = curX;
        if (outY) *outY = candidateY;
        if (outZ) *outZ = curZ;
        return true;
    }

    // Fallback: deposit at lowest stable resting column reached if within bounds.
    const int finalY = m_ColumnCache[ColumnIndex(curX, curZ)].TopSolidY + 1;
    if (finalY >= 0 && finalY < m_Params.Ny)
    {
        m_Voxels[VoxelIndex(curX, finalY, curZ)] = SoilMaterial::Soil;
        UpdateColumnCache(curX, curZ);
        if (outX) *outX = curX;
        if (outY) *outY = finalY;
        if (outZ) *outZ = curZ;
        return true;
    }

    return false;
}

int GranularSoilDeposition::DepositFromSource(int sourceX, int sourceZ, int count)
{
    int placed = 0;
    for (int i = 0; i < count; ++i)
    {
        if (DepositGrain(sourceX, sourceZ))
        {
            ++placed;
        }
        else
        {
            break;
        }
    }
    return placed;
}

bool GranularSoilDeposition::ExcavateTopSoil(int x, int z)
{
    if (!IsInsideXZ(x, z))
    {
        return false;
    }
    const int topY = m_ColumnCache[ColumnIndex(x, z)].TopSolidY;
    if (topY < 0 || m_Voxels[VoxelIndex(x, topY, z)] != SoilMaterial::Soil)
    {
        return false;
    }
    m_Voxels[VoxelIndex(x, topY, z)] = SoilMaterial::Air;
    UpdateColumnCache(x, z);
    return true;
}

int GranularSoilDeposition::RelaxAvalanche(int maxIterations)
{
    int movedTotal = 0;

    for (int iter = 0; iter < maxIterations; ++iter)
    {
        int movedThisPass = 0;
        for (int z = 0; z < m_Params.Nz; ++z)
        {
            for (int x = 0; x < m_Params.Nx; ++x)
            {
                const int topY = m_ColumnCache[ColumnIndex(x, z)].TopSolidY;
                if (topY < 0 || m_Voxels[VoxelIndex(x, topY, z)] != SoilMaterial::Soil)
                {
                    continue;
                }
                int nextX = x;
                int nextZ = z;
                if (FindSteepestReposeViolation(x, z, x, z, topY, nextX, nextZ))
                {
                    const int dstY = m_ColumnCache[ColumnIndex(nextX, nextZ)].TopSolidY + 1;
                    if (dstY >= 0 && dstY < m_Params.Ny && dstY < topY)
                    {
                        m_Voxels[VoxelIndex(x, topY, z)] = SoilMaterial::Air;
                        m_Voxels[VoxelIndex(nextX, dstY, nextZ)] = SoilMaterial::Soil;
                        UpdateColumnCache(x, z);
                        UpdateColumnCache(nextX, nextZ);
                        ++movedThisPass;
                    }
                }
            }
        }
        movedTotal += movedThisPass;
        if (movedThisPass == 0)
        {
            break;
        }
    }

    return movedTotal;
}

int GranularSoilDeposition::CountNeedleSpikes() const
{
    int count = 0;
    for (int z = 0; z < m_Params.Nz; ++z)
    {
        for (int x = 0; x < m_Params.Nx; ++x)
        {
            const int topY = m_ColumnCache[ColumnIndex(x, z)].TopSolidY;
            if (topY < 0 || m_Voxels[VoxelIndex(x, topY, z)] != SoilMaterial::Soil)
            {
                continue;
            }
            int maxNeighbor = std::numeric_limits<int>::min();
            bool hasNeighbor = false;
            for (const auto& [dx, dz] : kOrthoNeighbors)
            {
                const int nx = x + dx;
                const int nz = z + dz;
                if (!IsInsideXZ(nx, nz))
                {
                    continue;
                }
                hasNeighbor = true;
                maxNeighbor = std::max(maxNeighbor, m_ColumnCache[ColumnIndex(nx, nz)].TopSolidY);
            }
            if (hasNeighbor && topY - maxNeighbor >= 2)
            {
                ++count;
            }
        }
    }
    return count;
}

int GranularSoilDeposition::CountFloatingSoilVoxels() const
{
    int floating = 0;
    for (int z = 0; z < m_Params.Nz; ++z)
    {
        for (int x = 0; x < m_Params.Nx; ++x)
        {
            for (int y = 1; y < m_Params.Ny; ++y)
            {
                if (m_Voxels[VoxelIndex(x, y, z)] == SoilMaterial::Soil &&
                    m_Voxels[VoxelIndex(x, y - 1, z)] == SoilMaterial::Air)
                {
                    ++floating;
                }
            }
        }
    }
    return floating;
}

float GranularSoilDeposition::EstimateSlopeAngleFromSourceDeg(int sourceX, int sourceZ) const
{
    if (!IsInsideXZ(sourceX, sourceZ))
    {
        return 0.0f;
    }
    const int peakY = m_ColumnCache[ColumnIndex(sourceX, sourceZ)].TopSolidY;
    if (peakY < 0)
    {
        return 0.0f;
    }

    double sumSlope = 0.0;
    int samples = 0;

    for (const auto& [dx, dz] : kOrthoNeighbors)
    {
        int r = 1;
        while (IsInsideXZ(sourceX + dx * r, sourceZ + dz * r))
        {
            const int h = m_ColumnCache[ColumnIndex(sourceX + dx * r, sourceZ + dz * r)].TopSolidY;
            if (h <= 0)
            {
                sumSlope += static_cast<double>(peakY - h) / static_cast<double>(r);
                ++samples;
                break;
            }
            ++r;
        }
    }

    if (samples == 0)
    {
        return 0.0f;
    }
    const double avgSlope = sumSlope / static_cast<double>(samples);
    return static_cast<float>(std::atan(avgSlope) * (180.0 / std::numbers::pi_v<double>));
}

SoilDiagnostics GranularSoilDeposition::ComputeDiagnostics(int sourceX, int sourceZ) const
{
    SoilDiagnostics diag;
    for (SoilMaterial m : m_Voxels)
    {
        if (m == SoilMaterial::Soil) ++diag.SoilVoxelCount;
        else if (m == SoilMaterial::Bedrock) ++diag.BedrockVoxelCount;
    }
    for (const SoilColumnCache& col : m_ColumnCache)
    {
        diag.MaxHeight = std::max(diag.MaxHeight, col.TopSolidY);
    }
    diag.NeedleSpikeCount = CountNeedleSpikes();
    diag.FloatingSoilCount = CountFloatingSoilVoxels();
    diag.EstimatedSlopeDeg = EstimateSlopeAngleFromSourceDeg(sourceX, sourceZ);
    diag.ColumnCacheValid = VerifyColumnCache();
    return diag;
}

Mathematics::Vector3 GranularSoilDeposition::VoxelToWorld(int x, int y, int z) const
{
    const float s = m_Params.VoxelSize;
    return Mathematics::Vector3{
        (static_cast<float>(x) + 0.5f) * s,
        (static_cast<float>(y) + 0.5f) * s,
        (static_cast<float>(z) + 0.5f) * s};
}

} // namespace GameEngine::FluidPhysics
