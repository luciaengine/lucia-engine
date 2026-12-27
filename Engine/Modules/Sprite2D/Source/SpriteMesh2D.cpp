#include "Sprite2D/SpriteMesh2D.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace GameEngine::Sprite2D
{

namespace
{

float32 PointToSegmentDistance(const Mathematics::Vector2& p,
                               const Mathematics::Vector2& a,
                               const Mathematics::Vector2& b)
{
    const float32 abX = b.x - a.x;
    const float32 abY = b.y - a.y;
    const float32 lenSq = abX * abX + abY * abY;
    float32 t = 0.0f;
    if (lenSq > 1e-8f)
        t = Math::Clamp01(((p.x - a.x) * abX + (p.y - a.y) * abY) / lenSq);
    const float32 cX = a.x + abX * t;
    const float32 cY = a.y + abY * t;
    const float32 dx = p.x - cX;
    const float32 dy = p.y - cY;
    return std::sqrt(dx * dx + dy * dy);
}

bool CellHasOpaquePixel(const uint8* rgba, uint32 imgW, uint32 imgH,
                        float32 u0, float32 v0, float32 u1, float32 v1,
                        uint8 alphaThreshold)
{
    if (!rgba || imgW == 0 || imgH == 0)
        return true;
    const uint32 x0 = std::min(imgW - 1, static_cast<uint32>(std::floor(u0 * static_cast<float32>(imgW))));
    const uint32 x1 = std::min(imgW, static_cast<uint32>(std::ceil(u1 * static_cast<float32>(imgW))));
    const uint32 y0 = std::min(imgH - 1, static_cast<uint32>(std::floor(v0 * static_cast<float32>(imgH))));
    const uint32 y1 = std::min(imgH, static_cast<uint32>(std::ceil(v1 * static_cast<float32>(imgH))));
    for (uint32 y = y0; y < std::max(y0 + 1, y1); ++y)
    {
        for (uint32 x = x0; x < std::max(x0 + 1, x1); ++x)
        {
            const uint8 a = rgba[(static_cast<size_t>(y) * imgW + x) * 4u + 3u];
            if (a >= alphaThreshold)
                return true;
        }
    }
    return false;
}

} // namespace

SpriteMesh2D BuildSpriteMeshGrid2D(uint32 cols,
                                   uint32 rows,
                                   float32 width,
                                   float32 height,
                                   const Mathematics::Vector2& pivot,
                                   const uint8* rgbaOpt,
                                   uint32 imgW,
                                   uint32 imgH,
                                   uint8 alphaThreshold)
{
    SpriteMesh2D mesh;
    if (cols == 0 || rows == 0 || width <= 0.0f || height <= 0.0f)
        return mesh;

    const uint32 stride = cols + 1;
    std::unordered_map<uint64, uint32> vertexMap;
    auto getOrAddVertex = [&](uint32 gx, uint32 gy) -> uint32
    {
        const uint64 key = (static_cast<uint64>(gy) << 32) | static_cast<uint64>(gx);
        if (const auto it = vertexMap.find(key); it != vertexMap.end())
            return it->second;
        const float32 u = static_cast<float32>(gx) / static_cast<float32>(cols);
        // Top-down image UV v=0 at top, bottom-up world Y.
        const float32 v = static_cast<float32>(gy) / static_cast<float32>(rows);
        const float32 localX = (u - pivot.x) * width;
        const float32 localY = ((1.0f - v) - pivot.y) * height;
        const uint32 index = static_cast<uint32>(mesh.Vertices.size());
        SpriteMeshVertex2D vert{};
        vert.RestPosition = {localX, localY};
        vert.UV = {u, v};
        mesh.Vertices.push_back(vert);
        vertexMap.emplace(key, index);
        return index;
    };

    for (uint32 gy = 0; gy < rows; ++gy)
    {
        for (uint32 gx = 0; gx < cols; ++gx)
        {
            const float32 u0 = static_cast<float32>(gx) / static_cast<float32>(cols);
            const float32 u1 = static_cast<float32>(gx + 1) / static_cast<float32>(cols);
            const float32 v0 = static_cast<float32>(gy) / static_cast<float32>(rows);
            const float32 v1 = static_cast<float32>(gy + 1) / static_cast<float32>(rows);
            if (!CellHasOpaquePixel(rgbaOpt, imgW, imgH, u0, v0, u1, v1, alphaThreshold))
                continue;

            const uint32 tl = getOrAddVertex(gx, gy);
            const uint32 tr = getOrAddVertex(gx + 1, gy);
            const uint32 bl = getOrAddVertex(gx, gy + 1);
            const uint32 br = getOrAddVertex(gx + 1, gy + 1);
            mesh.Indices.push_back(tl);
            mesh.Indices.push_back(bl);
            mesh.Indices.push_back(tr);
            mesh.Indices.push_back(tr);
            mesh.Indices.push_back(bl);
            mesh.Indices.push_back(br);
        }
    }
    (void)stride;
    return mesh;
}

void BindSpriteMeshWeights2D(SpriteMesh2D& mesh,
                             const Skeleton2D& restSkeleton,
                             float32 falloffPower)
{
    if (mesh.Vertices.empty() || restSkeleton.Bones.empty())
        return;

    const std::vector<BoneWorldPose2D> bindPoses = restSkeleton.ComputeBindPoses();
    if (bindPoses.empty())
        return;

    const float32 p = std::max(0.1f, falloffPower);
    struct Influence
    {
        uint16 Bone = 0;
        float32 Weight = 0.0f;
    };
    std::vector<Influence> influences;
    influences.reserve(bindPoses.size());

    for (auto& vertex : mesh.Vertices)
    {
        influences.clear();
        for (size_t b = 0; b < bindPoses.size(); ++b)
        {
            const float32 dist = PointToSegmentDistance(vertex.RestPosition, bindPoses[b].Position, bindPoses[b].TipPosition);
            const float32 safeDist = std::max(dist, 1e-4f);
            const float32 weight = 1.0f / std::pow(safeDist, p);
            influences.push_back({static_cast<uint16>(b), weight});
        }
        std::sort(influences.begin(), influences.end(),
                  [](const Influence& a, const Influence& b) { return a.Weight > b.Weight; });

        const size_t keep = std::min<size_t>(4, influences.size());
        float32 sum = 0.0f;
        for (size_t i = 0; i < keep; ++i)
            sum += influences[i].Weight;
        const float32 invSum = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
        for (size_t i = 0; i < 4; ++i)
        {
            if (i < keep)
            {
                vertex.BoneIndices[i] = influences[i].Bone;
                vertex.BoneWeights[i] = influences[i].Weight * invSum;
            }
            else
            {
                vertex.BoneIndices[i] = 0;
                vertex.BoneWeights[i] = 0.0f;
            }
        }
    }
}

void SkinSpriteMesh2D(const SpriteMesh2D& mesh,
                      std::span<const BoneWorldPose2D> bindPoses,
                      std::span<const BoneWorldPose2D> currentPoses,
                      std::vector<Mathematics::Vector2>& outPositions)
{
    outPositions.resize(mesh.Vertices.size());
    const size_t boneCount = std::min(bindPoses.size(), currentPoses.size());
    for (size_t v = 0; v < mesh.Vertices.size(); ++v)
    {
        const SpriteMeshVertex2D& vert = mesh.Vertices[v];
        if (boneCount == 0)
        {
            outPositions[v] = vert.RestPosition;
            continue;
        }
        Mathematics::Vector2 skinned{0.0f, 0.0f};
        float32 totalWeight = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            const float32 w = vert.BoneWeights[i];
            if (w <= 0.0f)
                continue;
            const size_t b = vert.BoneIndices[i];
            if (b >= boneCount)
                continue;
            const Mathematics::Vector2 local = bindPoses[b].InverseTransformPoint(vert.RestPosition);
            const Mathematics::Vector2 moved = currentPoses[b].TransformPoint(local);
            skinned.x += moved.x * w;
            skinned.y += moved.y * w;
            totalWeight += w;
        }
        outPositions[v] = (totalWeight > 0.0f) ? Mathematics::Vector2(skinned.x / totalWeight, skinned.y / totalWeight)
                                               : vert.RestPosition;
    }
}

} // namespace GameEngine::Sprite2D
