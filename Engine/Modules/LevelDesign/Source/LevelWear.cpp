// Procedural wear/grime/streak mask baking adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/LevelWear.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::LevelDesign
{
namespace
{

float32 HashNoise3(const Mathematics::Vector3& p, uint32 seed)
{
    const int32 ix = static_cast<int32>(std::floor(p.x));
    const int32 iy = static_cast<int32>(std::floor(p.y));
    const int32 iz = static_cast<int32>(std::floor(p.z));
    uint32 h = static_cast<uint32>(ix) * 374761393u + static_cast<uint32>(iy) * 668265263u +
               static_cast<uint32>(iz) * 2147483647u + seed * 1274126177u;
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    return static_cast<float32>(h >> 8u) / static_cast<float32>(1u << 24u);
}

uint8 ToByte(float32 v)
{
    return static_cast<uint8>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}

} // namespace

WearMaskImage BakeWearMask(const PolyMesh& mesh, const WearSettings& settings)
{
    const uint32 res = std::clamp(settings.Resolution, 8u, 2048u);
    WearMaskImage img;
    img.Width = res;
    img.Height = res;
    img.Rgba.assign(static_cast<size_t>(res) * res * 4u, 0u);
    if (mesh.Empty())
        return img;

    const BuiltLevelMesh built = BuildLevelMesh(mesh);
    const Mathematics::AABB bounds = mesh.ComputeBounds();
    const float32 cosSharp = std::cos(settings.SharpAngleDeg * std::numbers::pi_v<float32> / 180.0f);

    // Measure per-vertex edge sharpness across adjacent faces.
    std::vector<float32> vertexEdgeWear(mesh.Positions.size(), 0.0f);
    std::vector<float32> vertexCreviceGrime(mesh.Positions.size(), 0.0f);
    std::vector<Mathematics::Vector3> faceNormals(mesh.Faces.size());
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
        faceNormals[fi] = mesh.ComputeFaceNormal(fi);

    struct EdgeInfo
    {
        uint32 Face = 0;
        uint32 A = 0;
        uint32 B = 0;
    };
    FlatMap<uint64, EdgeInfo> edges;
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 a = mesh.Corners[f.FirstCorner + c];
            const uint32 b = mesh.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)];
            const uint64 opp = (static_cast<uint64>(b) << 32u) | static_cast<uint64>(a);
            if (const EdgeInfo* other = edges.Find(opp))
            {
                const Mathematics::Vector3& n1 = faceNormals[fi];
                const Mathematics::Vector3& n2 = faceNormals[other->Face];
                const float32 dot = std::clamp(Mathematics::Vector3::Dot(n1, n2), -1.0f, 1.0f);
                if (dot < cosSharp)
                {
                    const Mathematics::Vector3 edgeDir = (mesh.Positions[b] - mesh.Positions[a]).NormalizeOrZero();
                    const float32 convexSign =
                        Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(n1, n2), edgeDir);
                    const float32 strength = std::clamp((1.0f - dot) * 0.7f, 0.0f, 1.0f);
                    if (convexSign >= -0.05f)
                    {
                        vertexEdgeWear[a] = std::max(vertexEdgeWear[a], strength);
                        vertexEdgeWear[b] = std::max(vertexEdgeWear[b], strength);
                    }
                    else
                    {
                        vertexCreviceGrime[a] = std::max(vertexCreviceGrime[a], strength);
                        vertexCreviceGrime[b] = std::max(vertexCreviceGrime[b], strength);
                    }
                }
            }
            else
            {
                edges.InsertOrAssign((static_cast<uint64>(a) << 32u) | static_cast<uint64>(b),
                                     EdgeInfo{fi, a, b});
            }
        }
    }

    // Rasterize mesh triangles into [0, 1]^2 mask space (UV1 if present, else UV0).
    const bool useUv1 = mesh.CornerUv1.size() == mesh.Corners.size();
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        if (f.CornerCount < 3u)
            continue;
        for (uint32 t = 1u; t + 1u < f.CornerCount; ++t)
        {
            const uint32 vIdx[3] = {
                mesh.Corners[f.FirstCorner + 0u],
                mesh.Corners[f.FirstCorner + t],
                mesh.Corners[f.FirstCorner + t + 1u],
            };
            Mathematics::Vector2 uvs[3]{};
            for (int k = 0; k < 3; ++k)
            {
                const uint32 ci = f.FirstCorner + (k == 0 ? 0u : (k == 1 ? t : t + 1u));
                if (useUv1)
                {
                    uvs[k] = mesh.CornerUv1[ci];
                }
                else
                {
                    // Map position onto unit cube coordinates as deterministic fallback UV.
                    const Mathematics::Vector3& p = mesh.Positions[vIdx[k]];
                    const Mathematics::Vector3 span = bounds.max - bounds.min;
                    uvs[k] = Mathematics::Vector2(
                        span.x > 1.0e-4f ? (p.x - bounds.min.x) / span.x : 0.5f,
                        span.y > 1.0e-4f ? (p.y - bounds.min.y) / span.y : 0.5f);
                }
            }

            const float32 minX = std::min({uvs[0].x, uvs[1].x, uvs[2].x}) * static_cast<float32>(res);
            const float32 maxX = std::max({uvs[0].x, uvs[1].x, uvs[2].x}) * static_cast<float32>(res);
            const float32 minY = std::min({uvs[0].y, uvs[1].y, uvs[2].y}) * static_cast<float32>(res);
            const float32 maxY = std::max({uvs[0].y, uvs[1].y, uvs[2].y}) * static_cast<float32>(res);

            const int32 x0 = std::clamp(static_cast<int32>(std::floor(minX)), 0, static_cast<int32>(res) - 1);
            const int32 x1 = std::clamp(static_cast<int32>(std::ceil(maxX)), 0, static_cast<int32>(res) - 1);
            const int32 y0 = std::clamp(static_cast<int32>(std::floor(minY)), 0, static_cast<int32>(res) - 1);
            const int32 y1 = std::clamp(static_cast<int32>(std::ceil(maxY)), 0, static_cast<int32>(res) - 1);

            const float32 denom =
                (uvs[1].y - uvs[2].y) * (uvs[0].x - uvs[2].x) +
                (uvs[2].x - uvs[1].x) * (uvs[0].y - uvs[2].y);
            if (std::fabs(denom) < 1.0e-8f)
                continue;

            for (int32 py = y0; py <= y1; ++py)
            {
                for (int32 px = x0; px <= x1; ++px)
                {
                    const float32 u = (static_cast<float32>(px) + 0.5f) / static_cast<float32>(res);
                    const float32 v = (static_cast<float32>(py) + 0.5f) / static_cast<float32>(res);
                    const float32 w0 = ((uvs[1].y - uvs[2].y) * (u - uvs[2].x) +
                                        (uvs[2].x - uvs[1].x) * (v - uvs[2].y)) /
                                       denom;
                    const float32 w1 = ((uvs[2].y - uvs[0].y) * (u - uvs[2].x) +
                                        (uvs[0].x - uvs[2].x) * (v - uvs[2].y)) /
                                       denom;
                    const float32 w2 = 1.0f - w0 - w1;
                    if (w0 < -0.01f || w1 < -0.01f || w2 < -0.01f)
                        continue;

                    const Mathematics::Vector3 worldPos =
                        mesh.Positions[vIdx[0]] * w0 + mesh.Positions[vIdx[1]] * w1 +
                        mesh.Positions[vIdx[2]] * w2;
                    const float32 nMod = 0.6f + 0.4f * HashNoise3(worldPos * 6.0f, settings.Seed);

                    const float32 edge =
                        std::clamp((vertexEdgeWear[vIdx[0]] * w0 + vertexEdgeWear[vIdx[1]] * w1 +
                                    vertexEdgeWear[vIdx[2]] * w2) *
                                       settings.EdgeStrength * nMod,
                                   0.0f, 1.0f);

                    const float32 footT =
                        1.0f - std::clamp((worldPos.y - bounds.min.y) /
                                              std::max(0.05f, settings.FootHeight),
                                          0.0f, 1.0f);
                    const float32 crevice =
                        vertexCreviceGrime[vIdx[0]] * w0 + vertexCreviceGrime[vIdx[1]] * w1 +
                        vertexCreviceGrime[vIdx[2]] * w2;
                    const float32 grime =
                        std::clamp(std::max(footT, crevice) * settings.GrimeStrength * nMod, 0.0f, 1.0f);

                    const float32 streakNoise = HashNoise3(
                        Mathematics::Vector3(worldPos.x * 12.0f, worldPos.y * 1.2f, worldPos.z * 12.0f),
                        settings.Seed + 99u);
                    const float32 streaks =
                        std::clamp(edge * streakNoise * settings.StreakStrength, 0.0f, 1.0f);
                    const float32 combined = std::clamp(std::max({edge, grime, streaks}), 0.0f, 1.0f);

                    const size_t dst = (static_cast<size_t>(py) * res + static_cast<size_t>(px)) * 4u;
                    img.Rgba[dst + 0u] = std::max(img.Rgba[dst + 0u], ToByte(edge));
                    img.Rgba[dst + 1u] = std::max(img.Rgba[dst + 1u], ToByte(grime));
                    img.Rgba[dst + 2u] = std::max(img.Rgba[dst + 2u], ToByte(streaks));
                    img.Rgba[dst + 3u] = std::max(img.Rgba[dst + 3u], ToByte(combined));
                }
            }
        }
    }

    (void)built;
    return img;
}

} // namespace GameEngine::LevelDesign
