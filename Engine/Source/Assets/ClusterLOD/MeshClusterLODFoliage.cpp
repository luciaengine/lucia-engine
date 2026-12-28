#include "Assets/ClusterLOD/MeshClusterLODFoliage.h"

#include "Mathematics/HalfFloat.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace GameEngine
{
namespace
{

uint32 PackHalf2(float lo, float hi)
{
    const uint32 hLo = static_cast<uint32>(Mathematics::FloatToHalf(lo));
    const uint32 hHi = static_cast<uint32>(Mathematics::FloatToHalf(hi));
    return hLo | (hHi << 16u);
}

float SampleAlphaNearestRepeat(std::span<const uint8> rgba8Pixels,
                               uint32 width,
                               uint32 height,
                               float u,
                               float v)
{
    if (rgba8Pixels.empty() || width == 0u || height == 0u)
        return 1.0f;
    const float wu = u - std::floor(u);
    const float wv = v - std::floor(v);
    const uint32 px = std::min(width - 1u, static_cast<uint32>(wu * static_cast<float>(width)));
    const uint32 py = std::min(height - 1u, static_cast<uint32>(wv * static_cast<float>(height)));
    const size_t idx = (static_cast<size_t>(py) * width + px) * 4u + 3u;
    if (idx >= rgba8Pixels.size())
        return 1.0f;
    return static_cast<float>(rgba8Pixels[idx]) * (1.0f / 255.0f);
}

Mathematics::Vector3 LoadPos(const Vertex& v)
{
    return Mathematics::Vector3(v.Position[0], v.Position[1], v.Position[2]);
}

void StorePos(Vertex& v, const Mathematics::Vector3& p)
{
    v.Position[0] = p.x;
    v.Position[1] = p.y;
    v.Position[2] = p.z;
}

void SetVoxelBit(uint32& lo, uint32& hi, uint32 vx, uint32 vy, uint32 vz)
{
    const uint32 bit = vx + vy * 4u + vz * 16u;
    if (bit < 32u)
        lo |= (1u << bit);
    else
        hi |= (1u << (bit - 32u));
}

} // namespace

AlphaCutoutRect ComputeTightAlphaRect(std::span<const uint8> rgba8Pixels,
                                      uint32 width,
                                      uint32 height,
                                      float alphaCutoff,
                                      uint32 guardTexels)
{
    AlphaCutoutRect out{};
    if (width == 0u || height == 0u || rgba8Pixels.size() < static_cast<size_t>(width) * height * 4u)
        return out;

    const float cutoff = Math::Clamp01(alphaCutoff);
    const uint32 cutoffByte = static_cast<uint32>(std::clamp(std::ceil(cutoff * 255.0f), 1.0f, 255.0f));
    uint32 minX = width;
    uint32 minY = height;
    uint32 maxX = 0u;
    uint32 maxY = 0u;
    bool found = false;

    for (uint32 py = 0u; py < height; ++py)
    {
        for (uint32 px = 0u; px < width; ++px)
        {
            const uint8 a = rgba8Pixels[(static_cast<size_t>(py) * width + px) * 4u + 3u];
            if (static_cast<uint32>(a) >= cutoffByte)
            {
                minX = std::min(minX, px);
                minY = std::min(minY, py);
                maxX = std::max(maxX, px);
                maxY = std::max(maxY, py);
                found = true;
            }
        }
    }

    if (!found)
    {
        out.UMin = 0.0f;
        out.VMin = 0.0f;
        out.UMax = 0.0f;
        out.VMax = 0.0f;
        out.AreaSavedRatio = 1.0f;
        out.FoundOpaque = false;
        return out;
    }

    minX = (minX > guardTexels) ? (minX - guardTexels) : 0u;
    minY = (minY > guardTexels) ? (minY - guardTexels) : 0u;
    maxX = std::min(width - 1u, maxX + guardTexels);
    maxY = std::min(height - 1u, maxY + guardTexels);

    const float invW = 1.0f / static_cast<float>(width);
    const float invH = 1.0f / static_cast<float>(height);
    out.UMin = static_cast<float>(minX) * invW;
    out.VMin = static_cast<float>(minY) * invH;
    out.UMax = static_cast<float>(maxX + 1u) * invW;
    out.VMax = static_cast<float>(maxY + 1u) * invH;
    const float keptArea = std::max(0.0f, out.UMax - out.UMin) * std::max(0.0f, out.VMax - out.VMin);
    out.AreaSavedRatio = Math::Clamp01(1.0f - keptArea);
    out.FoundOpaque = true;
    return out;
}

bool TrimAlphaCutoutQuadPositionsAndUvs(std::span<Vertex> quadVertices, const AlphaCutoutRect& rect)
{
    if (quadVertices.size() != 4u || !rect.FoundOpaque)
        return false;

    float u0 = quadVertices[0].TexCoords[0];
    float u1 = u0;
    float v0 = quadVertices[0].TexCoords[1];
    float v1 = v0;
    for (size_t idx = 1u; idx < 4u; ++idx)
    {
        u0 = std::min(u0, quadVertices[idx].TexCoords[0]);
        u1 = std::max(u1, quadVertices[idx].TexCoords[0]);
        v0 = std::min(v0, quadVertices[idx].TexCoords[1]);
        v1 = std::max(v1, quadVertices[idx].TexCoords[1]);
    }
    const float du = u1 - u0;
    const float dv = v1 - v0;
    if (du <= 1.0e-5f || dv <= 1.0e-5f)
        return false;

    // Identify the corner closest to (u0, v0), (u1, v0), and (u0, v1) to form a bilinear basis.
    size_t idx00 = 0u;
    size_t idx10 = 0u;
    size_t idx01 = 0u;
    size_t idx11 = 0u;
    float best00 = 1.0e9f;
    float best10 = 1.0e9f;
    float best01 = 1.0e9f;
    float best11 = 1.0e9f;
    for (size_t idx = 0u; idx < 4u; ++idx)
    {
        const float su = (quadVertices[idx].TexCoords[0] - u0) / du;
        const float sv = (quadVertices[idx].TexCoords[1] - v0) / dv;
        const float d00 = su * su + sv * sv;
        const float d10 = (1.0f - su) * (1.0f - su) + sv * sv;
        const float d01 = su * su + (1.0f - sv) * (1.0f - sv);
        const float d11 = (1.0f - su) * (1.0f - su) + (1.0f - sv) * (1.0f - sv);
        if (d00 < best00) { best00 = d00; idx00 = idx; }
        if (d10 < best10) { best10 = d10; idx10 = idx; }
        if (d01 < best01) { best01 = d01; idx01 = idx; }
        if (d11 < best11) { best11 = d11; idx11 = idx; }
    }

    const Mathematics::Vector3 p00 = LoadPos(quadVertices[idx00]);
    const Mathematics::Vector3 p10 = LoadPos(quadVertices[idx10]);
    const Mathematics::Vector3 p01 = LoadPos(quadVertices[idx01]);
    const Mathematics::Vector3 p11 = LoadPos(quadVertices[idx11]);

    const float tU0 = Math::Clamp01((rect.UMin - u0) / du);
    const float tU1 = Math::Clamp01((rect.UMax - u0) / du);
    const float tV0 = Math::Clamp01((rect.VMin - v0) / dv);
    const float tV1 = Math::Clamp01((rect.VMax - v0) / dv);
    const float newU0 = u0 + du * tU0;
    const float newU1 = u0 + du * tU1;
    const float newV0 = v0 + dv * tV0;
    const float newV1 = v0 + dv * tV1;

    const auto evalPos = [&](float su, float sv) -> Mathematics::Vector3
    {
        const Mathematics::Vector3 bot = p00 * (1.0f - su) + p10 * su;
        const Mathematics::Vector3 top = p01 * (1.0f - su) + p11 * su;
        return bot * (1.0f - sv) + top * sv;
    };

    for (size_t idx = 0u; idx < 4u; ++idx)
    {
        const float suOld = (quadVertices[idx].TexCoords[0] - u0) / du;
        const float svOld = (quadVertices[idx].TexCoords[1] - v0) / dv;
        const float suNew = (suOld < 0.5f) ? tU0 : tU1;
        const float svNew = (svOld < 0.5f) ? tV0 : tV1;
        StorePos(quadVertices[idx], evalPos(suNew, svNew));
        quadVertices[idx].TexCoords[0] = (suOld < 0.5f) ? newU0 : newU1;
        quadVertices[idx].TexCoords[1] = (svOld < 0.5f) ? newV0 : newV1;
    }
    return true;
}

ClusterLODVoxelBrickGPU BuildClusterLODVoxelBrick(std::span<const Vertex> vertices,
                                                  std::span<const uint32> indices,
                                                  const Mathematics::Vector3& aabbMin,
                                                  const Mathematics::Vector3& aabbMax,
                                                  std::span<const uint8> rgba8Pixels,
                                                  uint32 texWidth,
                                                  uint32 texHeight,
                                                  float alphaCutoff,
                                                  uint32 materialIndex)
{
    ClusterLODVoxelBrickGPU brick{};
    const float extentX = std::max(1.0e-4f, aabbMax.x - aabbMin.x);
    const float extentY = std::max(1.0e-4f, aabbMax.y - aabbMin.y);
    const float extentZ = std::max(1.0e-4f, aabbMax.z - aabbMin.z);
    const float vxSize = extentX * 0.25f;
    const float vySize = extentY * 0.25f;
    const float vzSize = extentZ * 0.25f;
    const float minVoxel = std::min(vxSize, std::min(vySize, vzSize));

    brick.AabbMinAndVoxelSizeX = Mathematics::Vector4(aabbMin.x, aabbMin.y, aabbMin.z, vxSize);
    brick.VoxelSizeYZPacked = PackHalf2(vySize, vzSize);

    const bool useAlpha = !rgba8Pixels.empty() && texWidth > 0u && texHeight > 0u;
    const float cutoff = Math::Clamp01(alphaCutoff);
    uint64 totalSamples = 0u;
    uint64 hitSamples = 0u;

    for (size_t tri = 0u; tri + 2u < indices.size(); tri += 3u)
    {
        const uint32 i0 = indices[tri + 0u];
        const uint32 i1 = indices[tri + 1u];
        const uint32 i2 = indices[tri + 2u];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
            continue;

        const Mathematics::Vector3 p0 = LoadPos(vertices[i0]);
        const Mathematics::Vector3 p1 = LoadPos(vertices[i1]);
        const Mathematics::Vector3 p2 = LoadPos(vertices[i2]);
        const float maxEdge = std::max({(p1 - p0).Length(), (p2 - p0).Length(), (p2 - p1).Length()});
        const uint32 steps = std::clamp(static_cast<uint32>(std::ceil((maxEdge / minVoxel) * 2.0f)), 2u, 24u);
        const float invSteps = 1.0f / static_cast<float>(steps);

        for (uint32 sy = 0u; sy <= steps; ++sy)
        {
            for (uint32 sx = 0u; sx <= steps - sy; ++sx)
            {
                const float b1 = (static_cast<float>(sx) + 0.25f) * invSteps;
                const float b2 = (static_cast<float>(sy) + 0.25f) * invSteps;
                if (b1 + b2 > 1.0f)
                    continue;
                const float b0 = 1.0f - b1 - b2;
                ++totalSamples;

                if (useAlpha)
                {
                    const float u = vertices[i0].TexCoords[0] * b0 +
                                    vertices[i1].TexCoords[0] * b1 +
                                    vertices[i2].TexCoords[0] * b2;
                    const float v = vertices[i0].TexCoords[1] * b0 +
                                    vertices[i1].TexCoords[1] * b1 +
                                    vertices[i2].TexCoords[1] * b2;
                    if (SampleAlphaNearestRepeat(rgba8Pixels, texWidth, texHeight, u, v) < cutoff)
                        continue;
                }

                ++hitSamples;
                const Mathematics::Vector3 p = p0 * b0 + p1 * b1 + p2 * b2;
                const uint32 vx = std::min(3u, static_cast<uint32>(std::max(0.0f, (p.x - aabbMin.x) / vxSize)));
                const uint32 vy = std::min(3u, static_cast<uint32>(std::max(0.0f, (p.y - aabbMin.y) / vySize)));
                const uint32 vz = std::min(3u, static_cast<uint32>(std::max(0.0f, (p.z - aabbMin.z) / vzSize)));
                SetVoxelBit(brick.OccupancyLo, brick.OccupancyHi, vx, vy, vz);
            }
        }
    }

    const uint32 occupied = CountOccupiedVoxels(brick);
    const float coverage = (totalSamples > 0u)
                               ? (static_cast<float>(hitSamples) / static_cast<float>(totalSamples))
                               : 0.0f;
    const uint32 coverageByte = std::min(255u, static_cast<uint32>(std::round(Math::Clamp01(coverage) * 255.0f)));
    brick.FlagsAndAlpha = coverageByte | ((materialIndex & 0xFFFFu) << 8u) |
                          ((occupied > 0u) ? kClusterLODVoxelFlagValid : 0u);
    return brick;
}

uint32 CountOccupiedVoxels(const ClusterLODVoxelBrickGPU& brick)
{
    return static_cast<uint32>(std::popcount(brick.OccupancyLo) + std::popcount(brick.OccupancyHi));
}

} // namespace GameEngine
