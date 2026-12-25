#include "GaussianSplatting/SplatCollisionBaker.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <queue>
#include <vector>

namespace GameEngine::GaussianSplatting
{
namespace
{

constexpr float32 kEdtInfinity = 1.0e20f;

// Exact 1D squared Euclidean distance transform (Felzenszwalb-Huttenlocher lower envelope).
void ComputeDistanceTransform1D(const std::vector<float32>& f,
                                uint32 n,
                                std::vector<float32>& dOut,
                                std::vector<int32>& vScratch,
                                std::vector<float32>& zScratch)
{
    int32 k = -1;
    for (uint32 q = 0u; q < n; ++q)
    {
        if (f[q] >= kEdtInfinity * 0.5f)
            continue;

        const float32 fq = f[q] + static_cast<float32>(q) * static_cast<float32>(q);
        if (k < 0)
        {
            k = 0;
            vScratch[0] = static_cast<int32>(q);
            zScratch[0] = -std::numeric_limits<float32>::infinity();
            zScratch[1] = std::numeric_limits<float32>::infinity();
            continue;
        }

        float32 s = 0.0f;
        while (true)
        {
            const int32 vk = vScratch[static_cast<size_t>(k)];
            const float32 vkf = static_cast<float32>(vk);
            const float32 fv = f[static_cast<size_t>(vk)] + vkf * vkf;
            s = (fq - fv) / (2.0f * (static_cast<float32>(q) - vkf));
            if (k > 0 && s <= zScratch[static_cast<size_t>(k)])
                --k;
            else
                break;
        }
        ++k;
        vScratch[static_cast<size_t>(k)] = static_cast<int32>(q);
        zScratch[static_cast<size_t>(k)] = s;
        zScratch[static_cast<size_t>(k + 1)] = std::numeric_limits<float32>::infinity();
    }

    if (k < 0)
    {
        std::fill_n(dOut.begin(), n, kEdtInfinity);
        return;
    }

    k = 0;
    for (uint32 q = 0u; q < n; ++q)
    {
        while (zScratch[static_cast<size_t>(k + 1)] < static_cast<float32>(q))
            ++k;
        const int32 vk = vScratch[static_cast<size_t>(k)];
        const float32 diff = static_cast<float32>(static_cast<int32>(q) - vk);
        dOut[q] = diff * diff + f[static_cast<size_t>(vk)];
    }
}

std::vector<float32> ComputeUnsignedEdt2D(const std::vector<uint8>& featureMask,
                                          uint32 width,
                                          uint32 height,
                                          float32 cellSize)
{
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float32> grid(total, kEdtInfinity);
    for (size_t i = 0; i < total; ++i)
    {
        if (featureMask[i] != 0u)
            grid[i] = 0.0f;
    }

    const uint32 maxDim = std::max(width, height);
    std::vector<float32> lineIn(maxDim, 0.0f);
    std::vector<float32> lineOut(maxDim, 0.0f);
    std::vector<int32> vScratch(maxDim + 1u, 0);
    std::vector<float32> zScratch(maxDim + 2u, 0.0f);

    // Transform columns (Z axis).
    for (uint32 x = 0u; x < width; ++x)
    {
        for (uint32 z = 0u; z < height; ++z)
            lineIn[z] = grid[static_cast<size_t>(z) * width + x];
        ComputeDistanceTransform1D(lineIn, height, lineOut, vScratch, zScratch);
        for (uint32 z = 0u; z < height; ++z)
            grid[static_cast<size_t>(z) * width + x] = lineOut[z];
    }

    // Transform rows (X axis).
    for (uint32 z = 0u; z < height; ++z)
    {
        for (uint32 x = 0u; x < width; ++x)
            lineIn[x] = grid[static_cast<size_t>(z) * width + x];
        ComputeDistanceTransform1D(lineIn, width, lineOut, vScratch, zScratch);
        for (uint32 x = 0u; x < width; ++x)
            grid[static_cast<size_t>(z) * width + x] = std::sqrt(lineOut[x]) * cellSize;
    }

    return grid;
}

std::array<float32, 4> BSplineWeights(float32 t)
{
    const float32 t2 = t * t;
    const float32 t3 = t2 * t;
    const float32 omt = 1.0f - t;
    constexpr float32 kInv6 = 1.0f / 6.0f;
    return {
        (omt * omt * omt) * kInv6,
        (3.0f * t3 - 6.0f * t2 + 4.0f) * kInv6,
        (-3.0f * t3 + 3.0f * t2 + 3.0f * t + 1.0f) * kInv6,
        t3 * kInv6};
}

std::array<float32, 4> BSplineDerivatives(float32 t)
{
    const float32 t2 = t * t;
    const float32 omt = 1.0f - t;
    return {
        -0.5f * omt * omt,
        0.5f * (3.0f * t2 - 4.0f * t),
        0.5f * (-3.0f * t2 + 2.0f * t + 1.0f),
        0.5f * t2};
}

} // namespace

bool SplatCollisionField::IsWalkable(int32 cx, int32 cz) const
{
    if (!Valid() || cx < 0 || cz < 0 ||
        cx >= static_cast<int32>(Width) || cz >= static_cast<int32>(Height))
        return false;
    return WalkableMask[static_cast<size_t>(cz) * Width + static_cast<size_t>(cx)] != 0u;
}

bool SplatCollisionField::IsWall(int32 cx, int32 cz) const
{
    if (!Valid() || cx < 0 || cz < 0 ||
        cx >= static_cast<int32>(Width) || cz >= static_cast<int32>(Height))
        return true;
    return WallMask[static_cast<size_t>(cz) * Width + static_cast<size_t>(cx)] != 0u;
}

bool SplatCollisionField::SampleGroundHeight(const Mathematics::Vector2& worldXZ,
                                             float32& outHeight) const
{
    if (!Valid() || WalkableCellCount == 0u)
        return false;

    const float32 fx = (worldXZ.x - OriginXZ.x) / CellSizeMeters - 0.5f;
    const float32 fz = (worldXZ.y - OriginXZ.y) / CellSizeMeters - 0.5f;
    if (fx < -0.5f || fz < -0.5f ||
        fx > static_cast<float32>(Width) - 0.5f || fz > static_cast<float32>(Height) - 0.5f)
        return false;

    const float32 clampedX = std::clamp(fx, 0.0f, static_cast<float32>(Width - 1u));
    const float32 clampedZ = std::clamp(fz, 0.0f, static_cast<float32>(Height - 1u));
    const uint32 x0 = static_cast<uint32>(std::floor(clampedX));
    const uint32 z0 = static_cast<uint32>(std::floor(clampedZ));
    const uint32 x1 = std::min(x0 + 1u, Width - 1u);
    const uint32 z1 = std::min(z0 + 1u, Height - 1u);
    const float32 tx = clampedX - static_cast<float32>(x0);
    const float32 tz = clampedZ - static_cast<float32>(z0);

    const float32 h00 = GroundHeight[static_cast<size_t>(z0) * Width + x0];
    const float32 h10 = GroundHeight[static_cast<size_t>(z0) * Width + x1];
    const float32 h01 = GroundHeight[static_cast<size_t>(z1) * Width + x0];
    const float32 h11 = GroundHeight[static_cast<size_t>(z1) * Width + x1];

    const float32 h0 = Math::Lerp(h00, h10, tx);
    const float32 h1 = Math::Lerp(h01, h11, tx);
    outHeight = Math::Lerp(h0, h1, tz);
    return true;
}

float32 SplatCollisionField::SampleWallDistanceBSpline(const Mathematics::Vector2& worldXZ) const
{
    if (!Valid())
        return 0.0f;

    const float32 gx = (worldXZ.x - OriginXZ.x) / CellSizeMeters - 0.5f;
    const float32 gz = (worldXZ.y - OriginXZ.y) / CellSizeMeters - 0.5f;
    const int32 ix = static_cast<int32>(std::floor(gx));
    const int32 iz = static_cast<int32>(std::floor(gz));
    const float32 tx = gx - static_cast<float32>(ix);
    const float32 tz = gz - static_cast<float32>(iz);

    const std::array<float32, 4> wx = BSplineWeights(tx);
    const std::array<float32, 4> wz = BSplineWeights(tz);

    float32 sum = 0.0f;
    for (int32 j = 0; j < 4; ++j)
    {
        const int32 cz = std::clamp(iz + j - 1, 0, static_cast<int32>(Height) - 1);
        for (int32 i = 0; i < 4; ++i)
        {
            const int32 cx = std::clamp(ix + i - 1, 0, static_cast<int32>(Width) - 1);
            sum += wx[static_cast<size_t>(i)] * wz[static_cast<size_t>(j)] *
                   WallDistance[static_cast<size_t>(cz) * Width + static_cast<size_t>(cx)];
        }
    }
    return sum;
}

Mathematics::Vector2 SplatCollisionField::SampleWallGradientBSpline(
    const Mathematics::Vector2& worldXZ) const
{
    if (!Valid())
        return Mathematics::Vector2{0.0f, 0.0f};

    const float32 gx = (worldXZ.x - OriginXZ.x) / CellSizeMeters - 0.5f;
    const float32 gz = (worldXZ.y - OriginXZ.y) / CellSizeMeters - 0.5f;
    const int32 ix = static_cast<int32>(std::floor(gx));
    const int32 iz = static_cast<int32>(std::floor(gz));
    const float32 tx = gx - static_cast<float32>(ix);
    const float32 tz = gz - static_cast<float32>(iz);

    const std::array<float32, 4> wx = BSplineWeights(tx);
    const std::array<float32, 4> wz = BSplineWeights(tz);
    const std::array<float32, 4> dwx = BSplineDerivatives(tx);
    const std::array<float32, 4> dwz = BSplineDerivatives(tz);

    float32 ddx = 0.0f;
    float32 ddz = 0.0f;
    for (int32 j = 0; j < 4; ++j)
    {
        const int32 cz = std::clamp(iz + j - 1, 0, static_cast<int32>(Height) - 1);
        for (int32 i = 0; i < 4; ++i)
        {
            const int32 cx = std::clamp(ix + i - 1, 0, static_cast<int32>(Width) - 1);
            const float32 v = WallDistance[static_cast<size_t>(cz) * Width + static_cast<size_t>(cx)];
            ddx += dwx[static_cast<size_t>(i)] * wz[static_cast<size_t>(j)] * v;
            ddz += wx[static_cast<size_t>(i)] * dwz[static_cast<size_t>(j)] * v;
        }
    }

    const float32 invCell = 1.0f / CellSizeMeters;
    return Mathematics::Vector2{ddx * invCell, ddz * invCell};
}

SplatCollisionField BakeSplatCollisionField(const SplatCloud& cloud,
                                            const SplatCollisionBakeConfig& config)
{
    SplatCollisionField field;
    if (cloud.Empty())
        return field;

    float32 minX = std::numeric_limits<float32>::max();
    float32 maxX = std::numeric_limits<float32>::lowest();
    float32 minZ = std::numeric_limits<float32>::max();
    float32 maxZ = std::numeric_limits<float32>::lowest();
    uint32 validSplats = 0u;

    for (const SplatGaussian& g : cloud.Splats)
    {
        if (g.Opacity < config.MinOpacity)
            continue;
        minX = std::min(minX, g.Position.x);
        maxX = std::max(maxX, g.Position.x);
        minZ = std::min(minZ, g.Position.z);
        maxZ = std::max(maxZ, g.Position.z);
        ++validSplats;
    }

    if (validSplats == 0u)
        return field;

    const float32 pad = std::max(config.PaddingMeters, 0.0f);
    minX -= pad;
    maxX += pad;
    minZ -= pad;
    maxZ += pad;

    float32 cellSize = std::max(config.CellSizeMeters, 0.02f);
    const float32 spanX = std::max(maxX - minX, cellSize);
    const float32 spanZ = std::max(maxZ - minZ, cellSize);
    const uint32 maxRes = std::max(config.MaxResolution, 4u);

    uint32 width = static_cast<uint32>(std::ceil(spanX / cellSize));
    uint32 height = static_cast<uint32>(std::ceil(spanZ / cellSize));
    if (width > maxRes || height > maxRes)
    {
        const float32 scale = static_cast<float32>(std::max(width, height)) / static_cast<float32>(maxRes);
        cellSize *= scale;
        width = std::clamp(static_cast<uint32>(std::ceil(spanX / cellSize)), 1u, maxRes);
        height = std::clamp(static_cast<uint32>(std::ceil(spanZ / cellSize)), 1u, maxRes);
    }

    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    field.OriginXZ = Mathematics::Vector2{minX, minZ};
    field.CellSizeMeters = cellSize;
    field.Width = width;
    field.Height = height;
    field.GroundHeight.assign(total, 0.0f);
    field.WallMask.assign(total, 0u);
    field.WalkableMask.assign(total, 0u);
    field.WallDistance.assign(total, 0.0f);

    std::vector<uint8> hasGround(total, 0u);
    std::vector<float32> minCellY(total, std::numeric_limits<float32>::max());
    const float32 invCell = 1.0f / cellSize;

    // Pass 1: find lowest opaque surface Y in each XZ cell.
    for (const SplatGaussian& g : cloud.Splats)
    {
        if (g.Opacity < config.MinOpacity)
            continue;
        const int32 cx = static_cast<int32>(std::floor((g.Position.x - minX) * invCell));
        const int32 cz = static_cast<int32>(std::floor((g.Position.z - minZ) * invCell));
        if (cx < 0 || cz < 0 || cx >= static_cast<int32>(width) || cz >= static_cast<int32>(height))
            continue;
        const size_t idx = static_cast<size_t>(cz) * width + static_cast<size_t>(cx);
        minCellY[idx] = std::min(minCellY[idx], g.Position.y);
        hasGround[idx] = 1u;
    }

    // Determine global reference ground level (median of occupied cells' minimum Y or seed Y).
    float32 referenceGroundY = 0.0f;
    if (config.UseExplicitSeed)
    {
        referenceGroundY = config.SeedPosition.y;
    }
    else
    {
        std::vector<float32> sampleHeights;
        sampleHeights.reserve(total);
        for (size_t i = 0; i < total; ++i)
        {
            if (hasGround[i])
                sampleHeights.push_back(minCellY[i]);
        }
        if (!sampleHeights.empty())
        {
            const size_t medianIdx = sampleHeights.size() / 4u; // lower quartile resists tall obstacles
            std::nth_element(sampleHeights.begin(), sampleHeights.begin() + static_cast<std::ptrdiff_t>(medianIdx), sampleHeights.end());
            referenceGroundY = sampleHeights[medianIdx];
        }
    }

    // Pass 2: assign per-cell ground height and detect wall splats in body clearance band.
    std::vector<float32> groundWeightSum(total, 0.0f);
    std::vector<float32> groundYSum(total, 0.0f);

    for (const SplatGaussian& g : cloud.Splats)
    {
        if (g.Opacity < config.MinOpacity)
            continue;
        const int32 cx = static_cast<int32>(std::floor((g.Position.x - minX) * invCell));
        const int32 cz = static_cast<int32>(std::floor((g.Position.z - minZ) * invCell));
        if (cx < 0 || cz < 0 || cx >= static_cast<int32>(width) || cz >= static_cast<int32>(height))
            continue;
        const size_t idx = static_cast<size_t>(cz) * width + static_cast<size_t>(cx);

        const float32 baseY = hasGround[idx] ? std::min(minCellY[idx], referenceGroundY + config.MaxStepHeightMeters)
                                             : referenceGroundY;
        const float32 heightAboveBase = g.Position.y - baseY;

        if (heightAboveBase >= config.WallMinHeightAboveGround &&
            heightAboveBase <= config.WallMaxHeightAboveGround)
        {
            field.WallMask[idx] = 1u;
        }
        else if (g.Position.y <= minCellY[idx] + config.MaxStepHeightMeters * 0.5f)
        {
            const float32 w = std::max(g.Opacity, 0.01f);
            groundWeightSum[idx] += w;
            groundYSum[idx] += g.Position.y * w;
        }
    }

    for (size_t i = 0; i < total; ++i)
    {
        if (groundWeightSum[i] > 0.0f)
            field.GroundHeight[i] = groundYSum[i] / groundWeightSum[i];
        else if (hasGround[i])
            field.GroundHeight[i] = minCellY[i];
    }

    // Pass 3: choose flood-fill seed cell.
    int32 seedX = -1;
    int32 seedZ = -1;
    if (config.UseExplicitSeed)
    {
        const int32 sx = std::clamp(static_cast<int32>(std::floor((config.SeedPosition.x - minX) * invCell)),
                                    0, static_cast<int32>(width) - 1);
        const int32 sz = std::clamp(static_cast<int32>(std::floor((config.SeedPosition.z - minZ) * invCell)),
                                    0, static_cast<int32>(height) - 1);
        float32 bestDistSq = std::numeric_limits<float32>::max();
        for (int32 z = 0; z < static_cast<int32>(height); ++z)
        {
            for (int32 x = 0; x < static_cast<int32>(width); ++x)
            {
                const size_t idx = static_cast<size_t>(z) * width + static_cast<size_t>(x);
                if (!hasGround[idx] || field.WallMask[idx])
                    continue;
                const float32 dx = static_cast<float32>(x - sx);
                const float32 dz = static_cast<float32>(z - sz);
                const float32 d2 = dx * dx + dz * dz;
                if (d2 < bestDistSq)
                {
                    bestDistSq = d2;
                    seedX = x;
                    seedZ = z;
                }
            }
        }
    }
    else
    {
        const float32 centerX = 0.5f * static_cast<float32>(width);
        const float32 centerZ = 0.5f * static_cast<float32>(height);
        float32 bestScore = std::numeric_limits<float32>::max();
        for (int32 z = 0; z < static_cast<int32>(height); ++z)
        {
            for (int32 x = 0; x < static_cast<int32>(width); ++x)
            {
                const size_t idx = static_cast<size_t>(z) * width + static_cast<size_t>(x);
                if (!hasGround[idx] || field.WallMask[idx])
                    continue;
                const float32 dx = static_cast<float32>(x) + 0.5f - centerX;
                const float32 dz = static_cast<float32>(z) + 0.5f - centerZ;
                const float32 score = std::fabs(field.GroundHeight[idx] - referenceGroundY) * 10.0f +
                                      std::sqrt(dx * dx + dz * dz) * 0.25f;
                if (score < bestScore)
                {
                    bestScore = score;
                    seedX = x;
                    seedZ = z;
                }
            }
        }
    }

    // Pass 4: 4-connected BFS flood fill across walkable ground cells.
    std::queue<std::pair<int32, int32>> floodQueue;
    if (seedX >= 0 && seedZ >= 0)
    {
        const size_t seedIdx = static_cast<size_t>(seedZ) * width + static_cast<size_t>(seedX);
        field.WalkableMask[seedIdx] = 1u;
        floodQueue.emplace(seedX, seedZ);
    }

    constexpr int32 kDx[4] = {-1, 1, 0, 0};
    constexpr int32 kDz[4] = {0, 0, -1, 1};

    while (!floodQueue.empty())
    {
        const auto [cx, cz] = floodQueue.front();
        floodQueue.pop();
        const size_t curIdx = static_cast<size_t>(cz) * width + static_cast<size_t>(cx);
        const float32 curH = field.GroundHeight[curIdx];

        for (int dir = 0; dir < 4; ++dir)
        {
            const int32 nx = cx + kDx[dir];
            const int32 nz = cz + kDz[dir];
            if (nx < 0 || nz < 0 || nx >= static_cast<int32>(width) || nz >= static_cast<int32>(height))
                continue;
            const size_t nIdx = static_cast<size_t>(nz) * width + static_cast<size_t>(nx);
            if (field.WalkableMask[nIdx] || !hasGround[nIdx] || field.WallMask[nIdx])
                continue;
            if (std::fabs(field.GroundHeight[nIdx] - curH) > config.MaxStepHeightMeters)
                continue;
            field.WalkableMask[nIdx] = 1u;
            floodQueue.emplace(nx, nz);
        }
    }

    // Pass 5: propagate nearest walkable height into non-walkable cells for smooth interpolation.
    std::vector<uint8> heightFilled = field.WalkableMask;
    std::queue<std::pair<int32, int32>> fillQueue;
    for (uint32 z = 0u; z < height; ++z)
    {
        for (uint32 x = 0u; x < width; ++x)
        {
            const size_t idx = static_cast<size_t>(z) * width + x;
            if (field.WalkableMask[idx])
            {
                ++field.WalkableCellCount;
                fillQueue.emplace(static_cast<int32>(x), static_cast<int32>(z));
            }
            if (field.WallMask[idx])
                ++field.WallCellCount;
        }
    }

    while (!fillQueue.empty())
    {
        const auto [cx, cz] = fillQueue.front();
        fillQueue.pop();
        const float32 curH = field.GroundHeight[static_cast<size_t>(cz) * width + static_cast<size_t>(cx)];
        for (int dir = 0; dir < 4; ++dir)
        {
            const int32 nx = cx + kDx[dir];
            const int32 nz = cz + kDz[dir];
            if (nx < 0 || nz < 0 || nx >= static_cast<int32>(width) || nz >= static_cast<int32>(height))
                continue;
            const size_t nIdx = static_cast<size_t>(nz) * width + static_cast<size_t>(nx);
            if (heightFilled[nIdx])
                continue;
            heightFilled[nIdx] = 1u;
            field.GroundHeight[nIdx] = curH;
            fillQueue.emplace(nx, nz);
        }
    }

    // Pass 6: signed Euclidean distance field to walls (and optionally non-walkable voids).
    std::vector<uint8> solidMask(total, 0u);
    std::vector<uint8> freeMask(total, 0u);
    bool anySolid = false;
    bool anyFree = false;

    for (size_t i = 0; i < total; ++i)
    {
        const bool isSolid = (field.WallMask[i] != 0u) ||
                             (config.TreatNonWalkableAsWall && field.WalkableMask[i] == 0u);
        solidMask[i] = isSolid ? 1u : 0u;
        freeMask[i] = isSolid ? 0u : 1u;
        anySolid = anySolid || isSolid;
        anyFree = anyFree || !isSolid;
    }

    const float32 maxDist = std::max(config.MaxWallDistanceMeters, cellSize);
    if (!anySolid)
    {
        field.WallDistance.assign(total, maxDist);
    }
    else if (!anyFree)
    {
        field.WallDistance.assign(total, -maxDist);
    }
    else
    {
        const std::vector<float32> distToWall = ComputeUnsignedEdt2D(solidMask, width, height, cellSize);
        const std::vector<float32> distToFree = ComputeUnsignedEdt2D(freeMask, width, height, cellSize);
        const float32 halfCell = 0.5f * cellSize;
        for (size_t i = 0; i < total; ++i)
        {
            const float32 signedDist = solidMask[i] ? -(distToFree[i] - halfCell)
                                                    : (distToWall[i] - halfCell);
            field.WallDistance[i] = std::clamp(signedDist, -maxDist, maxDist);
        }
    }

    return field;
}

SplatCollisionMoveResult ResolveSlidingBodyCollision(const SplatCollisionField& field,
                                                     const SplatCollisionBody& body,
                                                     const Mathematics::Vector2& desiredDeltaXZ,
                                                     uint32 maxIterations)
{
    SplatCollisionMoveResult result;
    result.Position = body.Position;
    const Mathematics::Vector2 startXZ{body.Position.x, body.Position.z};
    Mathematics::Vector2 posXZ = startXZ;

    if (!field.Valid())
    {
        posXZ = startXZ + desiredDeltaXZ;
        result.Position.x = posXZ.x;
        result.Position.z = posXZ.y;
        result.AppliedDisplacementXZ = desiredDeltaXZ;
        return result;
    }

    const float32 deltaLen = desiredDeltaXZ.Length();
    const float32 maxSubstep = std::max(field.CellSizeMeters * 0.5f, body.Radius * 0.25f);
    const uint32 substepCount = (deltaLen > 1.0e-6f && maxSubstep > 1.0e-6f)
        ? std::clamp(static_cast<uint32>(std::ceil(deltaLen / maxSubstep)), 1u, 64u)
        : 1u;
    const Mathematics::Vector2 stepDelta = desiredDeltaXZ * (1.0f / static_cast<float32>(substepCount));
    const uint32 iters = std::max(maxIterations, 1u);

    for (uint32 step = 0u; step < substepCount; ++step)
    {
        posXZ = posXZ + stepDelta;
        for (uint32 iter = 0u; iter < iters; ++iter)
        {
            const float32 dist = field.SampleWallDistanceBSpline(posXZ);
            if (dist >= body.Radius)
                break;

            const float32 penetration = body.Radius - dist;
            Mathematics::Vector2 grad = field.SampleWallGradientBSpline(posXZ);
            const float32 gradLen = grad.Length();
            Mathematics::Vector2 normal = (gradLen > 1.0e-5f)
                ? (grad * (1.0f / gradLen))
                : Mathematics::Vector2{0.0f, 0.0f};

            if (gradLen <= 1.0e-5f)
            {
                normal = (deltaLen > 1.0e-5f)
                    ? (desiredDeltaXZ * (-1.0f / deltaLen))
                    : Mathematics::Vector2{1.0f, 0.0f};
            }

            posXZ = posXZ + normal * penetration;
            result.HitWall = true;
            result.WallNormalXZ = normal;
            result.WallPenetration = std::max(result.WallPenetration, penetration);
        }
    }

    float32 groundY = body.Position.y;
    if (field.SampleGroundHeight(posXZ, groundY))
    {
        if (groundY <= body.Position.y + body.StepHeight)
        {
            result.Position.y = groundY;
            result.Grounded = true;
        }
    }

    result.Position.x = posXZ.x;
    result.Position.z = posXZ.y;
    result.AppliedDisplacementXZ = posXZ - startXZ;
    return result;
}

} // namespace GameEngine::GaussianSplatting
