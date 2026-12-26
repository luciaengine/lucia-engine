#include "AssetBakers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <tuple>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

struct Aabb
{
    Mathematics::Vector3 Min{std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::max(),
                             std::numeric_limits<float>::max()};
    Mathematics::Vector3 Max{std::numeric_limits<float>::lowest(),
                             std::numeric_limits<float>::lowest(),
                             std::numeric_limits<float>::lowest()};

    void Expand(const Mathematics::Vector3& p)
    {
        Min.x = std::min(Min.x, p.x);
        Min.y = std::min(Min.y, p.y);
        Min.z = std::min(Min.z, p.z);
        Max.x = std::max(Max.x, p.x);
        Max.y = std::max(Max.y, p.y);
        Max.z = std::max(Max.z, p.z);
    }

    void Expand(const Aabb& other)
    {
        Expand(other.Min);
        Expand(other.Max);
    }

    bool IntersectRay(const Mathematics::Vector3& origin,
                      const Mathematics::Vector3& invDir,
                      float maxDist) const
    {
        float tMin = 0.0f;
        float tMax = maxDist;
        for (int axis = 0; axis < 3; ++axis)
        {
            const float o = origin[static_cast<std::size_t>(axis)];
            const float id = invDir[static_cast<std::size_t>(axis)];
            float t0 = (Min[static_cast<std::size_t>(axis)] - o) * id;
            float t1 = (Max[static_cast<std::size_t>(axis)] - o) * id;
            if (t0 > t1)
                std::swap(t0, t1);
            tMin = std::max(tMin, t0);
            tMax = std::min(tMax, t1);
            if (tMax < tMin)
                return false;
        }
        return true;
    }
};

struct TriRef
{
    Mathematics::Vector3 V0;
    Mathematics::Vector3 V1;
    Mathematics::Vector3 V2;
    Mathematics::Vector3 Center;
    Aabb Bounds;
};

struct BvhNode
{
    Aabb Bounds;
    std::int32_t Left = -1;
    std::int32_t Right = -1;
    std::uint32_t Start = 0;
    std::uint32_t Count = 0;
};

class TriangleBvh
{
public:
    explicit TriangleBvh(const MeshData& mesh)
    {
        const std::size_t triCount = mesh.TriangleCount();
        m_Triangles.reserve(triCount);
        for (std::size_t t = 0; t < triCount; ++t)
        {
            const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
            const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
            const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
            if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
                continue;
            TriRef ref;
            ref.V0 = mesh.Positions[i0];
            ref.V1 = mesh.Positions[i1];
            ref.V2 = mesh.Positions[i2];
            ref.Center = (ref.V0 + ref.V1 + ref.V2) * (1.0f / 3.0f);
            ref.Bounds.Expand(ref.V0);
            ref.Bounds.Expand(ref.V1);
            ref.Bounds.Expand(ref.V2);
            m_Triangles.push_back(ref);
        }
        if (!m_Triangles.empty())
        {
            m_Nodes.reserve(m_Triangles.size() * 2u);
            BuildNode(0u, static_cast<std::uint32_t>(m_Triangles.size()));
        }
    }

    float QueryNearestHit(const Mathematics::Vector3& origin,
                          const Mathematics::Vector3& direction,
                          float maxDistance) const
    {
        if (m_Nodes.empty())
            return -1.0f;

        const Mathematics::Vector3 invDir(
            std::fabs(direction.x) > 1.0e-8f ? (1.0f / direction.x) : (direction.x >= 0.0f ? 1.0e8f : -1.0e8f),
            std::fabs(direction.y) > 1.0e-8f ? (1.0f / direction.y) : (direction.y >= 0.0f ? 1.0e8f : -1.0e8f),
            std::fabs(direction.z) > 1.0e-8f ? (1.0f / direction.z) : (direction.z >= 0.0f ? 1.0e8f : -1.0e8f));

        float closest = maxDistance;
        bool hitAny = false;
        std::array<std::int32_t, 64> stack{};
        int stackPtr = 0;
        stack[stackPtr++] = 0;

        while (stackPtr > 0)
        {
            const BvhNode& node = m_Nodes[static_cast<std::size_t>(stack[--stackPtr])];
            if (!node.Bounds.IntersectRay(origin, invDir, closest))
                continue;

            if (node.Count > 0)
            {
                for (std::uint32_t i = 0; i < node.Count; ++i)
                {
                    const TriRef& tri = m_Triangles[node.Start + i];
                    float tHit = 0.0f;
                    if (IntersectRayTriangle(origin, direction, tri.V0, tri.V1, tri.V2, closest, tHit))
                    {
                        closest = tHit;
                        hitAny = true;
                    }
                }
            }
            else if (stackPtr + 2 <= static_cast<int>(stack.size()))
            {
                if (node.Left >= 0)
                    stack[stackPtr++] = node.Left;
                if (node.Right >= 0)
                    stack[stackPtr++] = node.Right;
            }
        }
        return hitAny ? closest : -1.0f;
    }

private:
    std::int32_t BuildNode(std::uint32_t start, std::uint32_t count)
    {
        const std::int32_t nodeIdx = static_cast<std::int32_t>(m_Nodes.size());
        m_Nodes.emplace_back();

        Aabb bounds;
        Aabb centerBounds;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            bounds.Expand(m_Triangles[start + i].Bounds);
            centerBounds.Expand(m_Triangles[start + i].Center);
        }
        m_Nodes[static_cast<std::size_t>(nodeIdx)].Bounds = bounds;

        if (count <= 4u)
        {
            m_Nodes[static_cast<std::size_t>(nodeIdx)].Start = start;
            m_Nodes[static_cast<std::size_t>(nodeIdx)].Count = count;
            return nodeIdx;
        }

        const float dx = centerBounds.Max.x - centerBounds.Min.x;
        const float dy = centerBounds.Max.y - centerBounds.Min.y;
        const float dz = centerBounds.Max.z - centerBounds.Min.z;
        const std::size_t axis = (dx >= dy && dx >= dz) ? 0u : (dy >= dz ? 1u : 2u);
        const std::uint32_t mid = start + count / 2u;

        std::nth_element(
            m_Triangles.begin() + static_cast<std::ptrdiff_t>(start),
            m_Triangles.begin() + static_cast<std::ptrdiff_t>(mid),
            m_Triangles.begin() + static_cast<std::ptrdiff_t>(start + count),
            [axis](const TriRef& a, const TriRef& b) { return a.Center[axis] < b.Center[axis]; });

        const std::int32_t left = BuildNode(start, mid - start);
        const std::int32_t right = BuildNode(mid, start + count - mid);
        m_Nodes[static_cast<std::size_t>(nodeIdx)].Left = left;
        m_Nodes[static_cast<std::size_t>(nodeIdx)].Right = right;
        return nodeIdx;
    }

    std::vector<TriRef> m_Triangles;
    std::vector<BvhNode> m_Nodes;
};

float HashToUnitFloat(std::uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float RadicalInverseBase2(std::uint32_t bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

void BuildOrthonormalBasis(const Mathematics::Vector3& normal,
                           Mathematics::Vector3& outTangent,
                           Mathematics::Vector3& outBitangent)
{
    const Mathematics::Vector3 ref = (std::fabs(normal.y) < 0.99f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outTangent = Mathematics::Vector3::Cross(ref, normal).NormalizeOr({1.0f, 0.0f, 0.0f});
    outBitangent = Mathematics::Vector3::Cross(normal, outTangent).NormalizeOr({0.0f, 0.0f, 1.0f});
}

using PositionKey = std::tuple<std::int64_t, std::int64_t, std::int64_t>;

PositionKey QuantizePosition(const Mathematics::Vector3& p)
{
    constexpr float kScale = 10000.0f;
    return {
        static_cast<std::int64_t>(std::llround(p.x * kScale)),
        static_cast<std::int64_t>(std::llround(p.y * kScale)),
        static_cast<std::int64_t>(std::llround(p.z * kScale))
    };
}

std::vector<float> ComputeVertexCurvatures(const MeshData& mesh, float curvatureScale)
{
    std::vector<float> result(mesh.Positions.size(), 0.5f);
    if (!mesh.IsValid())
        return result;

    // Combine normal divergence across edges and signed dihedral angles, welding duplicate UV-seam vertices.
    std::map<PositionKey, std::vector<std::uint32_t>> weldMap;
    std::vector<std::uint32_t> canonicalId(mesh.Positions.size(), 0u);
    std::vector<Mathematics::Vector3> canonicalPos;
    std::vector<Mathematics::Vector3> canonicalNormal;

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(mesh.Positions.size()); ++i)
    {
        const PositionKey key = QuantizePosition(mesh.Positions[i]);
        auto it = weldMap.find(key);
        if (it == weldMap.end())
        {
            const std::uint32_t cid = static_cast<std::uint32_t>(canonicalPos.size());
            canonicalPos.push_back(mesh.Positions[i]);
            canonicalNormal.push_back(mesh.Normals[i]);
            canonicalId[i] = cid;
            weldMap.emplace(key, std::vector<std::uint32_t>{i});
        }
        else
        {
            const std::uint32_t cid = canonicalId[it->second.front()];
            canonicalId[i] = cid;
            canonicalNormal[cid] = canonicalNormal[cid] + mesh.Normals[i];
            it->second.push_back(i);
        }
    }
    for (Mathematics::Vector3& n : canonicalNormal)
        n = n.NormalizeOr({0.0f, 1.0f, 0.0f});

    struct EdgeInfo
    {
        Mathematics::Vector3 FaceNormal0{0.0f, 0.0f, 0.0f};
        bool HasSecond = false;
        Mathematics::Vector3 FaceNormal1{0.0f, 0.0f, 0.0f};
    };

    std::map<std::pair<std::uint32_t, std::uint32_t>, EdgeInfo> edges;
    std::vector<float> curvatureSum(canonicalPos.size(), 0.0f);
    std::vector<float> curvatureWeight(canonicalPos.size(), 0.0f);

    const std::size_t triCount = mesh.TriangleCount();
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const Mathematics::Vector3 p0 = mesh.Positions[i0];
        const Mathematics::Vector3 p1 = mesh.Positions[i1];
        const Mathematics::Vector3 p2 = mesh.Positions[i2];
        const Mathematics::Vector3 fn = Mathematics::Vector3::Cross(p1 - p0, p2 - p0).NormalizeOr({0.0f, 0.0f, 0.0f});
        if (fn.LengthSquared() < 1.0e-8f)
            continue;

        const std::array<std::uint32_t, 3> cids = {canonicalId[i0], canonicalId[i1], canonicalId[i2]};
        for (int e = 0; e < 3; ++e)
        {
            const std::uint32_t a = cids[static_cast<std::size_t>(e)];
            const std::uint32_t b = cids[static_cast<std::size_t>((e + 1) % 3)];
            if (a == b)
                continue;
            const auto key = std::make_pair(std::min(a, b), std::max(a, b));
            auto& info = edges[key];
            if (info.FaceNormal0.LengthSquared() < 1.0e-8f)
            {
                info.FaceNormal0 = fn;
            }
            else if (!info.HasSecond)
            {
                info.FaceNormal1 = fn;
                info.HasSecond = true;
            }
        }
    }

    // Normal-divergence curvature estimator on every edge + unsigned dihedral modulation.
    for (const auto& [edgeKey, info] : edges)
    {
        const std::uint32_t a = edgeKey.first;
        const std::uint32_t b = edgeKey.second;
        const Mathematics::Vector3 dp = canonicalPos[b] - canonicalPos[a];
        const float distSq = dp.LengthSquared();
        if (distSq < 1.0e-10f)
            continue;
        const float dist = std::sqrt(distSq);
        const Mathematics::Vector3 dn = canonicalNormal[b] - canonicalNormal[a];

        // Positive when normals diverge outward (convex), negative when they converge inward (concave).
        float edgeCurvature = Mathematics::Vector3::Dot(dn, dp) / dist;
        if (info.HasSecond)
        {
            const float cosAngle = std::clamp(Mathematics::Vector3::Dot(info.FaceNormal0, info.FaceNormal1), -1.0f, 1.0f);
            const float dihedral = std::acos(cosAngle);
            const float sign = (edgeCurvature >= 0.0f) ? 1.0f : -1.0f;
            if (std::fabs(edgeCurvature) < 1.0e-4f && dihedral > 1.0e-3f)
            {
                // Hard-edged seam fallback: orient sign using face centroids vs shared normal.
                edgeCurvature = sign * dihedral * 0.5f;
            }
            else
            {
                edgeCurvature = 0.5f * edgeCurvature + 0.5f * sign * dihedral;
            }
        }
        curvatureSum[a] += edgeCurvature;
        curvatureSum[b] += edgeCurvature;
        curvatureWeight[a] += 1.0f;
        curvatureWeight[b] += 1.0f;
    }

    for (std::size_t i = 0; i < mesh.Positions.size(); ++i)
    {
        const std::uint32_t cid = canonicalId[i];
        const float rawK = (curvatureWeight[cid] > 0.0f)
            ? (curvatureSum[cid] / curvatureWeight[cid])
            : 0.0f;
        const float mapped = 0.5f + std::clamp(rawK * curvatureScale, -0.5f, 0.5f);
        result[i] = std::clamp(SanitizeFloat(mapped, 0.5f), 0.0f, 1.0f);
    }

    return result;
}

bool ComputeBarycentricUv(const Mathematics::Vector2& p,
                          const Mathematics::Vector2& a,
                          const Mathematics::Vector2& b,
                          const Mathematics::Vector2& c,
                          float& outW0,
                          float& outW1,
                          float& outW2)
{
    const float v0x = b.x - a.x;
    const float v0y = b.y - a.y;
    const float v1x = c.x - a.x;
    const float v1y = c.y - a.y;
    const float denom = v0x * v1y - v1x * v0y;
    if (std::fabs(denom) < 1.0e-8f)
        return false;
    const float invDenom = 1.0f / denom;
    const float v2x = p.x - a.x;
    const float v2y = p.y - a.y;
    outW1 = (v2x * v1y - v1x * v2y) * invDenom;
    outW2 = (v0x * v2y - v2x * v0y) * invDenom;
    outW0 = 1.0f - outW1 - outW2;
    return true;
}

} // namespace

void MeshBakeParams::Sanitize()
{
    AtlasWidth = std::clamp(AtlasWidth, 4u, 2048u);
    AtlasHeight = std::clamp(AtlasHeight, 4u, 2048u);
    AoSamples = std::clamp(AoSamples, 1u, 512u);
    AoMaxDistance = std::max(0.01f, SanitizeFloat(AoMaxDistance, 2.0f));
    NormalBias = std::clamp(SanitizeFloat(NormalBias, 0.004f), 1.0e-5f, 0.25f);
    CurvatureScale = std::clamp(SanitizeFloat(CurvatureScale, 0.5f), 0.01f, 16.0f);
    GutterPixels = std::clamp(GutterPixels, 0u, 32u);
}

MeshBakeResult BakeMeshTextures(const MeshData& sourceMesh, const MeshBakeParams& rawParams)
{
    MeshBakeParams params = rawParams;
    params.Sanitize();

    MeshBakeResult out;
    out.TotalTexels = params.AtlasWidth * params.AtlasHeight;
    out.CoverageMask.assign(out.TotalTexels, 0u);
    out.AmbientOcclusion = ImageBuffer(params.AtlasWidth, params.AtlasHeight, {1.0f, 1.0f, 1.0f, 1.0f});
    out.Curvature = ImageBuffer(params.AtlasWidth, params.AtlasHeight, {0.5f, 0.5f, 0.5f, 1.0f});
    out.Emission = ImageBuffer(params.AtlasWidth, params.AtlasHeight, {0.0f, 0.0f, 0.0f, 1.0f});
    out.Albedo = ImageBuffer(params.AtlasWidth, params.AtlasHeight, {0.0f, 0.0f, 0.0f, 1.0f});

    if (!sourceMesh.IsValid() || sourceMesh.TexCoords.size() != sourceMesh.Positions.size())
        return out;

    // Make a local sanitized copy so sourceMesh is never modified.
    MeshData mesh = sourceMesh;
    mesh.Sanitize();
    mesh.ComputeVertexNormalsIfMissing();

    const bool hasColors = mesh.VertexColors.size() == mesh.Positions.size();
    const bool hasEmissions = mesh.VertexEmissions.size() == mesh.Positions.size();

    const std::vector<float> vertexCurvature = params.BakeCurvature
        ? ComputeVertexCurvatures(mesh, params.CurvatureScale)
        : std::vector<float>{};
    const TriangleBvh bvh(mesh);

    const float wF = static_cast<float>(params.AtlasWidth);
    const float hF = static_cast<float>(params.AtlasHeight);
    const float edgePad = params.ConservativeRaster ? 0.55f : 0.0f;

    double aoSum = 0.0;
    double curvSum = 0.0;

    const std::size_t triCount = mesh.TriangleCount();
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const Mathematics::Vector2 uv0(mesh.TexCoords[i0].x * wF, mesh.TexCoords[i0].y * hF);
        const Mathematics::Vector2 uv1(mesh.TexCoords[i1].x * wF, mesh.TexCoords[i1].y * hF);
        const Mathematics::Vector2 uv2(mesh.TexCoords[i2].x * wF, mesh.TexCoords[i2].y * hF);

        const int minX = std::max(0, static_cast<int>(std::floor(std::min({uv0.x, uv1.x, uv2.x}) - edgePad)));
        const int maxX = std::min(static_cast<int>(params.AtlasWidth) - 1,
                                  static_cast<int>(std::ceil(std::max({uv0.x, uv1.x, uv2.x}) + edgePad)));
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({uv0.y, uv1.y, uv2.y}) - edgePad)));
        const int maxY = std::min(static_cast<int>(params.AtlasHeight) - 1,
                                  static_cast<int>(std::ceil(std::max({uv0.y, uv1.y, uv2.y}) + edgePad)));

        const float triArea2 = std::fabs((uv1.x - uv0.x) * (uv2.y - uv0.y) - (uv2.x - uv0.x) * (uv1.y - uv0.y));
        if (triArea2 < 1.0e-5f)
            continue;
        const float maxEdgeLen = std::max({(uv1 - uv0).Length(), (uv2 - uv1).Length(), (uv0 - uv2).Length()});
        const float baryEps = params.ConservativeRaster
            ? std::clamp((0.6f * maxEdgeLen) / triArea2, 0.0f, 0.12f)
            : 0.0f;

        for (int y = minY; y <= maxY; ++y)
        {
            for (int x = minX; x <= maxX; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y) * params.AtlasWidth + static_cast<std::size_t>(x);
                if (out.CoverageMask[idx] != 0)
                    continue;

                float w0 = 0.0f, w1 = 0.0f, w2 = 0.0f;
                const Mathematics::Vector2 center(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                if (!ComputeBarycentricUv(center, uv0, uv1, uv2, w0, w1, w2))
                    continue;
                if (w0 < -baryEps || w1 < -baryEps || w2 < -baryEps)
                    continue;

                // Clamp barycentrics back to simplex so conservative border samples never extrapolate.
                w0 = std::max(0.0f, w0);
                w1 = std::max(0.0f, w1);
                w2 = std::max(0.0f, w2);
                const float wSum = w0 + w1 + w2;
                if (wSum <= 1.0e-6f)
                    continue;
                w0 /= wSum;
                w1 /= wSum;
                w2 /= wSum;

                out.CoverageMask[idx] = 1u;
                ++out.CoveredTexels;

                const Mathematics::Vector3 worldPos =
                    mesh.Positions[i0] * w0 + mesh.Positions[i1] * w1 + mesh.Positions[i2] * w2;
                const Mathematics::Vector3 worldNormal = (
                    mesh.Normals[i0] * w0 + mesh.Normals[i1] * w1 + mesh.Normals[i2] * w2)
                    .NormalizeOr({0.0f, 1.0f, 0.0f});

                if (params.BakeAo)
                {
                    Mathematics::Vector3 tangent, bitangent;
                    BuildOrthonormalBasis(worldNormal, tangent, bitangent);
                    const Mathematics::Vector3 rayOrigin = worldPos + worldNormal * params.NormalBias;
                    const float rotAngle = HashToUnitFloat(static_cast<std::uint32_t>(idx * 747796405u + 2891336453u)) * kTwoPi;
                    const float cosRot = std::cos(rotAngle);
                    const float sinRot = std::sin(rotAngle);

                    float occluded = 0.0f;
                    for (std::uint32_t s = 0; s < params.AoSamples; ++s)
                    {
                        const float u1 = (static_cast<float>(s) + 0.5f) / static_cast<float>(params.AoSamples);
                        const float u2 = RadicalInverseBase2(s + 1u);
                        const float r = std::sqrt(std::clamp(u1, 0.0f, 1.0f));
                        const float phi = u2 * kTwoPi;
                        const float lx0 = r * std::cos(phi);
                        const float ly0 = r * std::sin(phi);
                        const float lx = lx0 * cosRot - ly0 * sinRot;
                        const float ly = lx0 * sinRot + ly0 * cosRot;
                        const float lz = std::sqrt(std::max(0.0f, 1.0f - u1));

                        const Mathematics::Vector3 rayDir =
                            (tangent * lx + bitangent * ly + worldNormal * lz).NormalizeOr(worldNormal);
                        const float hitDist = bvh.QueryNearestHit(rayOrigin, rayDir, params.AoMaxDistance);
                        if (hitDist > 0.0f)
                            occluded += 1.0f - (hitDist / params.AoMaxDistance);
                    }
                    const float ao = std::clamp(1.0f - occluded / static_cast<float>(params.AoSamples), 0.0f, 1.0f);
                    out.AmbientOcclusion.Pixels[idx] = ColorLinear(ao, ao, ao, 1.0f);
                    aoSum += static_cast<double>(ao);
                }

                if (params.BakeCurvature)
                {
                    const float k = std::clamp(
                        vertexCurvature[i0] * w0 + vertexCurvature[i1] * w1 + vertexCurvature[i2] * w2,
                        0.0f,
                        1.0f);
                    out.Curvature.Pixels[idx] = ColorLinear(k, k, k, 1.0f);
                    curvSum += static_cast<double>(k);
                }

                if (params.BakeEmission && hasEmissions)
                {
                    const ColorLinear& e0 = mesh.VertexEmissions[i0];
                    const ColorLinear& e1 = mesh.VertexEmissions[i1];
                    const ColorLinear& e2 = mesh.VertexEmissions[i2];
                    out.Emission.Pixels[idx] = SanitizeColor(ColorLinear(
                        e0.r * w0 + e1.r * w1 + e2.r * w2,
                        e0.g * w0 + e1.g * w1 + e2.g * w2,
                        e0.b * w0 + e1.b * w1 + e2.b * w2,
                        1.0f));
                }

                if (params.BakeAlbedo && hasColors)
                {
                    const ColorLinear& c0 = mesh.VertexColors[i0];
                    const ColorLinear& c1 = mesh.VertexColors[i1];
                    const ColorLinear& c2 = mesh.VertexColors[i2];
                    out.Albedo.Pixels[idx] = SanitizeColor(ColorLinear(
                        c0.r * w0 + c1.r * w1 + c2.r * w2,
                        c0.g * w0 + c1.g * w1 + c2.g * w2,
                        c0.b * w0 + c1.b * w1 + c2.b * w2,
                        1.0f));
                }
            }
        }
    }

    if (out.CoveredTexels > 0)
    {
        if (params.BakeAo)
            out.MeanAo = static_cast<float>(aoSum / static_cast<double>(out.CoveredTexels));
        if (params.BakeCurvature)
            out.MeanCurvature = static_cast<float>(curvSum / static_cast<double>(out.CoveredTexels));
    }

    if (params.GutterPixels > 0)
    {
        if (params.BakeAo)
            DilateGutters(out.AmbientOcclusion, out.CoverageMask, params.GutterPixels);
        if (params.BakeCurvature)
            DilateGutters(out.Curvature, out.CoverageMask, params.GutterPixels);
        if (params.BakeEmission)
            DilateGutters(out.Emission, out.CoverageMask, params.GutterPixels);
        if (params.BakeAlbedo)
            DilateGutters(out.Albedo, out.CoverageMask, params.GutterPixels);
    }

    return out;
}

} // namespace GameEngine::AssetBakers
