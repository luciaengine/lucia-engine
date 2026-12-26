#include "SpriteAutoMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <utility>

namespace GameEngine::PixelAndTileTools
{
namespace
{

constexpr float kEpsilon = 1.0e-5f;
constexpr float kMaxMiterScale = 2.5f;

struct QuantizedPointKey
{
    std::int32_t X = 0;
    std::int32_t Y = 0;

    bool operator==(const QuantizedPointKey&) const = default;
};

struct QuantizedPointHash
{
    std::size_t operator()(const QuantizedPointKey& key) const noexcept
    {
        const std::uint64_t packed =
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.X)) << 32u) |
            static_cast<std::uint32_t>(key.Y);
        return std::hash<std::uint64_t>{}(packed);
    }
};

struct DirectedEdge
{
    Mathematics::Vector2 Start;
    Mathematics::Vector2 End;
    QuantizedPointKey StartKey;
    QuantizedPointKey EndKey;
    bool Used = false;
};

float SanitizeFinite(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

float Cross2D(Mathematics::Vector2 a, Mathematics::Vector2 b, Mathematics::Vector2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

QuantizedPointKey QuantizeHalfPixel(Mathematics::Vector2 pt)
{
    return {
        static_cast<std::int32_t>(std::lround(pt.x * 2.0f)),
        static_cast<std::int32_t>(std::lround(pt.y * 2.0f))};
}

Mathematics::Vector2 SafeNormalize(Mathematics::Vector2 v, Mathematics::Vector2 fallback = {0.0f, 0.0f})
{
    const float lenSq = v.x * v.x + v.y * v.y;
    if (lenSq <= 1.0e-10f)
        return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return {v.x * invLen, v.y * invLen};
}

bool PointInTriangleInclusive(Mathematics::Vector2 p,
                              Mathematics::Vector2 a,
                              Mathematics::Vector2 b,
                              Mathematics::Vector2 c)
{
    const float c1 = Cross2D(a, b, p);
    const float c2 = Cross2D(b, c, p);
    const float c3 = Cross2D(c, a, p);
    return c1 >= -kEpsilon && c2 >= -kEpsilon && c3 >= -kEpsilon;
}

void RdpRecursive(std::span<const Mathematics::Vector2> points,
                  std::size_t startIdx,
                  std::size_t endIdx,
                  float epsilon,
                  std::vector<bool>& keep)
{
    if (endIdx <= startIdx + 1u)
        return;

    float maxDistance = -1.0f;
    std::size_t splitIdx = startIdx;
    const Mathematics::Vector2 segA = points[startIdx];
    const Mathematics::Vector2 segB = points[endIdx];
    for (std::size_t i = startIdx + 1u; i < endIdx; ++i)
    {
        const float dist = DistancePointToSegment2D(points[i], segA, segB);
        if (dist > maxDistance)
        {
            maxDistance = dist;
            splitIdx = i;
        }
    }

    if (maxDistance > epsilon)
    {
        keep[splitIdx] = true;
        RdpRecursive(points, startIdx, splitIdx, epsilon, keep);
        RdpRecursive(points, splitIdx, endIdx, epsilon, keep);
    }
}

void NormalizeAndPackWeights(const std::vector<float>& rawWeights,
                             std::span<const std::uint16_t> boneIdMap,
                             float pruneThreshold,
                             SkinWeightEntry& outEntry)
{
    struct Candidate
    {
        std::uint16_t BoneIndex = 0;
        float Weight = 0.0f;
    };

    std::vector<Candidate> candidates;
    candidates.reserve(rawWeights.size());
    for (std::size_t i = 0; i < rawWeights.size(); ++i)
    {
        const float w = SanitizeFinite(rawWeights[i], 0.0f);
        if (w > 0.0f)
        {
            candidates.push_back({boneIdMap[i], w});
        }
    }

    outEntry = SkinWeightEntry{};
    if (candidates.empty())
    {
        if (!boneIdMap.empty())
        {
            outEntry.BoneIndices[0] = boneIdMap[0];
            outEntry.Weights[0] = 1.0f;
            outEntry.InfluenceCount = 1;
        }
        return;
    }

    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.Weight != b.Weight)
            return a.Weight > b.Weight;
        return a.BoneIndex < b.BoneIndex;
    });

    const std::size_t keptCount = std::min(candidates.size(), SkinWeightEntry::kMaxInfluences);
    candidates.resize(keptCount);

    float preSum = 0.0f;
    for (const Candidate& c : candidates)
        preSum += c.Weight;

    if (preSum <= 1.0e-8f)
    {
        outEntry.BoneIndices[0] = candidates[0].BoneIndex;
        outEntry.Weights[0] = 1.0f;
        outEntry.InfluenceCount = 1;
        return;
    }

    // Prune influences below threshold, always preserving the strongest influence.
    std::vector<Candidate> pruned;
    pruned.reserve(keptCount);
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        const float normalized = candidates[i].Weight / preSum;
        if (i == 0 || normalized >= pruneThreshold)
        {
            pruned.push_back({candidates[i].BoneIndex, normalized});
        }
    }

    float finalSum = 0.0f;
    for (const Candidate& c : pruned)
        finalSum += c.Weight;

    const float invSum = (finalSum > 1.0e-8f) ? (1.0f / finalSum) : 1.0f;
    outEntry.InfluenceCount = static_cast<std::uint8_t>(pruned.size());
    for (std::size_t i = 0; i < pruned.size(); ++i)
    {
        outEntry.BoneIndices[i] = pruned[i].BoneIndex;
        outEntry.Weights[i] = pruned[i].Weight * invSum;
    }
}

} // namespace

void AutoMeshSettings::Sanitize()
{
    PaddingPixels = std::clamp(SanitizeFinite(PaddingPixels, 0.5f), 0.0f, 32.0f);
    SimplifyEpsilon = std::clamp(SanitizeFinite(SimplifyEpsilon, 1.0f), 0.0f, 64.0f);
}

void SkinWeightSettings::Sanitize()
{
    WeightPower = std::clamp(SanitizeFinite(WeightPower, 2.0f), 0.5f, 8.0f);
    Epsilon = std::clamp(SanitizeFinite(Epsilon, 0.25f), 1.0e-4f, 16.0f);
    PruneThreshold = std::clamp(SanitizeFinite(PruneThreshold, 0.02f), 0.0f, 0.45f);
    SmoothIterations = std::clamp(SmoothIterations, 0, 16);
    SmoothFactor = std::clamp(SanitizeFinite(SmoothFactor, 0.35f), 0.0f, 1.0f);
}

float SkinWeightEntry::WeightSum() const
{
    float sum = 0.0f;
    for (std::uint8_t i = 0; i < InfluenceCount && i < kMaxInfluences; ++i)
    {
        sum += Weights[i];
    }
    return sum;
}

float SignedPolygonArea(std::span<const Mathematics::Vector2> polygon)
{
    if (polygon.size() < 3)
        return 0.0f;

    float area2 = 0.0f;
    const std::size_t count = polygon.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const Mathematics::Vector2 a = polygon[i];
        const Mathematics::Vector2 b = polygon[(i + 1u) % count];
        area2 += (a.x * b.y) - (b.x * a.y);
    }
    return area2 * 0.5f;
}

float DistancePointToSegment2D(Mathematics::Vector2 point,
                               Mathematics::Vector2 segStart,
                               Mathematics::Vector2 segEnd)
{
    const float vx = segEnd.x - segStart.x;
    const float vy = segEnd.y - segStart.y;
    const float lenSq = vx * vx + vy * vy;
    if (lenSq <= 1.0e-10f)
    {
        const float dx = point.x - segStart.x;
        const float dy = point.y - segStart.y;
        return std::sqrt(dx * dx + dy * dy);
    }

    const float t = std::clamp(((point.x - segStart.x) * vx + (point.y - segStart.y) * vy) / lenSq, 0.0f, 1.0f);
    const float projX = segStart.x + t * vx;
    const float projY = segStart.y + t * vy;
    const float dx = point.x - projX;
    const float dy = point.y - projY;
    return std::sqrt(dx * dx + dy * dy);
}

std::vector<std::vector<Mathematics::Vector2>> ExtractAlphaContours(const SpriteImageView& image,
                                                                    std::uint8_t alphaThreshold)
{
    std::vector<std::vector<Mathematics::Vector2>> contours;
    if (!image.IsValid())
        return contours;

    const int width = static_cast<int>(image.Width);
    const int height = static_cast<int>(image.Height);
    const auto isSolid = [&](int x, int y) -> bool {
        if (x < 0 || y < 0 || x >= width || y >= height)
            return false;
        return image.AlphaAt(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) >= alphaThreshold;
    };

    std::vector<DirectedEdge> edges;
    auto emitEdge = [&](Mathematics::Vector2 start, Mathematics::Vector2 end) {
        edges.push_back({start, end, QuantizeHalfPixel(start), QuantizeHalfPixel(end), false});
    };

    // Marching squares over pixel centers with a 1-pixel zero-alpha margin so border sprites close cleanly.
    for (int cy = -1; cy < height; ++cy)
    {
        for (int cx = -1; cx < width; ++cx)
        {
            const int mask =
                (isSolid(cx, cy) ? 8 : 0) |
                (isSolid(cx + 1, cy) ? 4 : 0) |
                (isSolid(cx + 1, cy + 1) ? 2 : 0) |
                (isSolid(cx, cy + 1) ? 1 : 0);
            if (mask == 0 || mask == 15)
                continue;

            const float fx = static_cast<float>(cx);
            const float fy = static_cast<float>(cy);
            const Mathematics::Vector2 top{fx + 1.0f, fy + 0.5f};
            const Mathematics::Vector2 right{fx + 1.5f, fy + 1.0f};
            const Mathematics::Vector2 bottom{fx + 1.0f, fy + 1.5f};
            const Mathematics::Vector2 left{fx + 0.5f, fy + 1.0f};

            switch (mask)
            {
            case 1:
                emitEdge(left, bottom);
                break;
            case 2:
                emitEdge(bottom, right);
                break;
            case 3:
                emitEdge(left, right);
                break;
            case 4:
                emitEdge(right, top);
                break;
            case 5:
                emitEdge(left, bottom);
                emitEdge(right, top);
                break;
            case 6:
                emitEdge(bottom, top);
                break;
            case 7:
                emitEdge(left, top);
                break;
            case 8:
                emitEdge(top, left);
                break;
            case 9:
                emitEdge(top, bottom);
                break;
            case 10:
                emitEdge(top, left);
                emitEdge(bottom, right);
                break;
            case 11:
                emitEdge(top, right);
                break;
            case 12:
                emitEdge(right, left);
                break;
            case 13:
                emitEdge(right, bottom);
                break;
            case 14:
                emitEdge(bottom, left);
                break;
            default:
                break;
            }
        }
    }

    if (edges.empty())
        return contours;

    std::unordered_map<QuantizedPointKey, std::vector<std::size_t>, QuantizedPointHash> outgoing;
    outgoing.reserve(edges.size());
    for (std::size_t i = 0; i < edges.size(); ++i)
    {
        outgoing[edges[i].StartKey].push_back(i);
    }

    for (std::size_t seed = 0; seed < edges.size(); ++seed)
    {
        if (edges[seed].Used)
            continue;

        std::vector<Mathematics::Vector2> loop;
        std::size_t current = seed;
        while (!edges[current].Used)
        {
            edges[current].Used = true;
            loop.push_back(edges[current].Start);

            const auto it = outgoing.find(edges[current].EndKey);
            if (it == outgoing.end())
                break;

            std::size_t nextEdge = edges.size();
            for (const std::size_t candidate : it->second)
            {
                if (!edges[candidate].Used)
                {
                    nextEdge = candidate;
                    break;
                }
            }
            if (nextEdge == edges.size())
                break;
            current = nextEdge;
        }

        // Keep outer contours (positive signed area under our verified marching-squares table).
        if (loop.size() >= 3 && SignedPolygonArea(loop) > 0.1f)
        {
            contours.push_back(std::move(loop));
        }
    }

    return contours;
}

std::vector<Mathematics::Vector2> ApplyNormalPadding(std::span<const Mathematics::Vector2> closedLoop,
                                                     float paddingPixels)
{
    std::vector<Mathematics::Vector2> padded(closedLoop.begin(), closedLoop.end());
    if (closedLoop.size() < 3 || std::fabs(paddingPixels) <= 1.0e-6f)
        return padded;

    const bool ccw = SignedPolygonArea(closedLoop) >= 0.0f;
    const std::size_t count = closedLoop.size();

    for (std::size_t i = 0; i < count; ++i)
    {
        const Mathematics::Vector2 prev = closedLoop[(i + count - 1u) % count];
        const Mathematics::Vector2 curr = closedLoop[i];
        const Mathematics::Vector2 next = closedLoop[(i + 1u) % count];

        const Mathematics::Vector2 e0{curr.x - prev.x, curr.y - prev.y};
        const Mathematics::Vector2 e1{next.x - curr.x, next.y - curr.y};

        // For positive-area CCW loops, outward normal of edge (dx, dy) is (dy, -dx).
        const Mathematics::Vector2 n0 = SafeNormalize(ccw ? Mathematics::Vector2{e0.y, -e0.x} : Mathematics::Vector2{-e0.y, e0.x});
        const Mathematics::Vector2 n1 = SafeNormalize(ccw ? Mathematics::Vector2{e1.y, -e1.x} : Mathematics::Vector2{-e1.y, e1.x});

        Mathematics::Vector2 miter = SafeNormalize({n0.x + n1.x, n0.y + n1.y}, n0);
        const float denom = std::max(1.0f / kMaxMiterScale, miter.x * n0.x + miter.y * n0.y);
        const float scale = std::min(kMaxMiterScale, 1.0f / denom);
        padded[i] = {
            curr.x + miter.x * paddingPixels * scale,
            curr.y + miter.y * paddingPixels * scale};
    }

    return padded;
}

std::vector<Mathematics::Vector2> SimplifyContourRdp(std::span<const Mathematics::Vector2> closedLoop,
                                                     float epsilon)
{
    if (closedLoop.size() <= 3 || epsilon <= 0.0f)
        return std::vector<Mathematics::Vector2>(closedLoop.begin(), closedLoop.end());

    const std::size_t count = closedLoop.size();
    std::size_t farthestIdx = 1;
    float maxDistSq = -1.0f;
    const Mathematics::Vector2 anchor = closedLoop[0];
    for (std::size_t i = 1; i < count; ++i)
    {
        const float dx = closedLoop[i].x - anchor.x;
        const float dy = closedLoop[i].y - anchor.y;
        const float distSq = dx * dx + dy * dy;
        if (distSq > maxDistSq)
        {
            maxDistSq = distSq;
            farthestIdx = i;
        }
    }

    // Open the closed ring at the farthest point so RDP preserves overall silhouette geometry.
    std::vector<Mathematics::Vector2> ring;
    ring.reserve(count + 1u);
    ring.insert(ring.end(), closedLoop.begin(), closedLoop.end());
    ring.push_back(closedLoop[0]);

    std::vector<bool> keep(ring.size(), false);
    keep[0] = true;
    keep[farthestIdx] = true;
    keep[count] = true;

    RdpRecursive(ring, 0, farthestIdx, epsilon, keep);
    RdpRecursive(ring, farthestIdx, count, epsilon, keep);

    std::vector<Mathematics::Vector2> simplified;
    simplified.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        if (keep[i])
        {
            simplified.push_back(closedLoop[i]);
        }
    }

    if (simplified.size() < 3)
    {
        return {closedLoop[0], closedLoop[count / 3u], closedLoop[(2u * count) / 3u]};
    }
    return simplified;
}

std::vector<std::uint32_t> TriangulatePolygonEarClipping(std::span<const Mathematics::Vector2> polygon)
{
    std::vector<std::uint32_t> indices;
    if (polygon.size() < 3)
        return indices;

    std::vector<std::uint32_t> remaining(polygon.size());
    for (std::size_t i = 0; i < polygon.size(); ++i)
        remaining[i] = static_cast<std::uint32_t>(i);

    if (SignedPolygonArea(polygon) < 0.0f)
    {
        std::reverse(remaining.begin(), remaining.end());
    }

    indices.reserve((polygon.size() - 2u) * 3u);
    std::size_t guard = remaining.size() * remaining.size() + 8u;
    while (remaining.size() > 3u && guard-- > 0u)
    {
        bool clipped = false;
        const std::size_t n = remaining.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const std::uint32_t iPrev = remaining[(i + n - 1u) % n];
            const std::uint32_t iCurr = remaining[i];
            const std::uint32_t iNext = remaining[(i + 1u) % n];

            const Mathematics::Vector2 a = polygon[iPrev];
            const Mathematics::Vector2 b = polygon[iCurr];
            const Mathematics::Vector2 c = polygon[iNext];

            // Must be a strictly convex corner (CCW turn).
            if (Cross2D(a, b, c) <= kEpsilon)
                continue;

            bool containsOther = false;
            for (std::size_t k = 0; k < n; ++k)
            {
                const std::uint32_t idx = remaining[k];
                if (idx == iPrev || idx == iCurr || idx == iNext)
                    continue;
                if (PointInTriangleInclusive(polygon[idx], a, b, c))
                {
                    containsOther = true;
                    break;
                }
            }
            if (containsOther)
                continue;

            indices.push_back(iPrev);
            indices.push_back(iCurr);
            indices.push_back(iNext);
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }

        if (!clipped)
        {
            // Remove nearly collinear vertices safely to prevent stalling on degenerate spans.
            bool removedDegenerate = false;
            for (std::size_t i = 0; i < remaining.size(); ++i)
            {
                const std::size_t m = remaining.size();
                const Mathematics::Vector2 a = polygon[remaining[(i + m - 1u) % m]];
                const Mathematics::Vector2 b = polygon[remaining[i]];
                const Mathematics::Vector2 c = polygon[remaining[(i + 1u) % m]];
                if (std::fabs(Cross2D(a, b, c)) <= 1.0e-4f)
                {
                    remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
                    removedDegenerate = true;
                    break;
                }
            }
            if (!removedDegenerate)
                break;
        }
    }

    if (remaining.size() == 3u)
    {
        const Mathematics::Vector2 a = polygon[remaining[0]];
        const Mathematics::Vector2 b = polygon[remaining[1]];
        const Mathematics::Vector2 c = polygon[remaining[2]];
        if (Cross2D(a, b, c) >= 0.0f)
        {
            indices.push_back(remaining[0]);
            indices.push_back(remaining[1]);
            indices.push_back(remaining[2]);
        }
        else
        {
            indices.push_back(remaining[0]);
            indices.push_back(remaining[2]);
            indices.push_back(remaining[1]);
        }
    }

    return indices;
}

SpriteTriangleMesh BuildSpriteAutoMesh(const SpriteImageView& image,
                                       const AutoMeshSettings& settings)
{
    SpriteTriangleMesh mesh;
    if (!image.IsValid())
        return mesh;

    AutoMeshSettings safe = settings;
    safe.Sanitize();

    const float invW = 1.0f / static_cast<float>(image.Width);
    const float invH = 1.0f / static_cast<float>(image.Height);
    const float maxW = static_cast<float>(image.Width);
    const float maxH = static_cast<float>(image.Height);

    const std::vector<std::vector<Mathematics::Vector2>> rawContours =
        ExtractAlphaContours(image, safe.AlphaThreshold);
    for (const auto& raw : rawContours)
    {
        std::vector<Mathematics::Vector2> padded = ApplyNormalPadding(raw, safe.PaddingPixels);
        for (Mathematics::Vector2& pt : padded)
        {
            pt.x = std::clamp(pt.x, 0.0f, maxW);
            pt.y = std::clamp(pt.y, 0.0f, maxH);
        }

        std::vector<Mathematics::Vector2> simplified = SimplifyContourRdp(padded, safe.SimplifyEpsilon);
        if (simplified.size() < 3)
            continue;

        const std::vector<std::uint32_t> localIndices = TriangulatePolygonEarClipping(simplified);
        if (localIndices.empty())
            continue;

        const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
        for (const Mathematics::Vector2& pt : simplified)
        {
            const float u = std::clamp(pt.x * invW, 0.0f, 1.0f);
            const float rawV = std::clamp(pt.y * invH, 0.0f, 1.0f);
            const float v = safe.InvertY ? (1.0f - rawV) : rawV;
            const float posY = safe.InvertY ? (maxH - pt.y) : pt.y;
            mesh.Vertices.push_back({{pt.x, posY}, {u, v}});
        }

        for (const std::uint32_t localIdx : localIndices)
        {
            mesh.Indices.push_back(baseVertex + localIdx);
        }
        mesh.Contours.push_back(std::move(simplified));
    }

    return mesh;
}

std::vector<SkinWeightEntry> ComputeBoneSkinWeights(const SpriteTriangleMesh& mesh,
                                                    std::span<const BoneSegment2D> bones,
                                                    const SkinWeightSettings& settings)
{
    const std::size_t vertexCount = mesh.Vertices.size();
    std::vector<SkinWeightEntry> results(vertexCount);
    if (vertexCount == 0 || bones.empty())
        return results;

    SkinWeightSettings safe = settings;
    safe.Sanitize();

    const std::size_t boneCount = bones.size();
    std::vector<std::uint16_t> boneIdMap(boneCount);
    for (std::size_t b = 0; b < boneCount; ++b)
    {
        boneIdMap[b] = bones[b].BoneIndex;
    }

    std::vector<std::vector<float>> weights(vertexCount, std::vector<float>(boneCount, 0.0f));
    for (std::size_t v = 0; v < vertexCount; ++v)
    {
        const Mathematics::Vector2 pos = mesh.Vertices[v].Position;
        float sum = 0.0f;
        std::size_t nearestBone = 0;
        float nearestDist = 1.0e30f;

        for (std::size_t b = 0; b < boneCount; ++b)
        {
            const float dist = DistancePointToSegment2D(pos, bones[b].Start, bones[b].End);
            if (dist < nearestDist)
            {
                nearestDist = dist;
                nearestBone = b;
            }

            float w = 1.0f / std::pow(dist + safe.Epsilon, safe.WeightPower);
            if (bones[b].FalloffRadius > 0.0f && dist > bones[b].FalloffRadius)
            {
                const float falloffRatio = bones[b].FalloffRadius / dist;
                w *= falloffRatio * falloffRatio;
            }
            weights[v][b] = SanitizeFinite(w, 0.0f);
            sum += weights[v][b];
        }

        if (sum > 1.0e-8f)
        {
            const float invSum = 1.0f / sum;
            for (float& w : weights[v])
                w *= invSum;
        }
        else
        {
            weights[v][nearestBone] = 1.0f;
        }
    }

    // Build triangle-edge vertex adjacency for Laplacian weight smoothing.
    if (safe.SmoothIterations > 0 && safe.SmoothFactor > 0.0f && mesh.Indices.size() >= 3)
    {
        std::vector<std::vector<std::size_t>> neighbors(vertexCount);
        auto addEdge = [&](std::size_t a, std::size_t b) {
            if (a >= vertexCount || b >= vertexCount || a == b)
                return;
            if (std::find(neighbors[a].begin(), neighbors[a].end(), b) == neighbors[a].end())
                neighbors[a].push_back(b);
            if (std::find(neighbors[b].begin(), neighbors[b].end(), a) == neighbors[b].end())
                neighbors[b].push_back(a);
        };

        for (std::size_t i = 0; i + 2u < mesh.Indices.size(); i += 3u)
        {
            const std::size_t i0 = mesh.Indices[i];
            const std::size_t i1 = mesh.Indices[i + 1u];
            const std::size_t i2 = mesh.Indices[i + 2u];
            addEdge(i0, i1);
            addEdge(i1, i2);
            addEdge(i2, i0);
        }

        std::vector<std::vector<float>> nextWeights = weights;
        for (int iter = 0; iter < safe.SmoothIterations; ++iter)
        {
            for (std::size_t v = 0; v < vertexCount; ++v)
            {
                if (neighbors[v].empty())
                {
                    nextWeights[v] = weights[v];
                    continue;
                }

                const float invDeg = 1.0f / static_cast<float>(neighbors[v].size());
                for (std::size_t b = 0; b < boneCount; ++b)
                {
                    float avg = 0.0f;
                    for (const std::size_t nIdx : neighbors[v])
                    {
                        avg += weights[nIdx][b];
                    }
                    avg *= invDeg;
                    nextWeights[v][b] = weights[v][b] * (1.0f - safe.SmoothFactor) + avg * safe.SmoothFactor;
                }
            }
            weights.swap(nextWeights);
        }
    }

    for (std::size_t v = 0; v < vertexCount; ++v)
    {
        NormalizeAndPackWeights(weights[v], boneIdMap, safe.PruneThreshold, results[v]);
    }
    return results;
}

} // namespace GameEngine::PixelAndTileTools
