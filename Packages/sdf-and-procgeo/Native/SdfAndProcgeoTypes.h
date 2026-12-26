#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 6.28318530717958647692f;
inline constexpr float kDegToRad = kPi / 180.0f;

// Deterministic SplitMix64 generator for reproducible procedural geometry.
class DeterministicRng
{
public:
    explicit constexpr DeterministicRng(std::uint64_t seed = 1337u)
        : m_State(seed)
    {
    }

    std::uint64_t NextUint64()
    {
        std::uint64_t z = (m_State += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31u);
    }

    std::uint32_t NextUint32()
    {
        return static_cast<std::uint32_t>(NextUint64() >> 32u);
    }

    float NextFloat01()
    {
        return static_cast<float>(NextUint64() >> 40u) * (1.0f / 16777216.0f);
    }

    float NextSigned()
    {
        return NextFloat01() * 2.0f - 1.0f;
    }

    float NextRange(float minVal, float maxVal)
    {
        return minVal + (maxVal - minVal) * NextFloat01();
    }

    int NextInt(int minInclusive, int maxInclusive)
    {
        if (maxInclusive <= minInclusive)
            return minInclusive;
        const std::uint64_t span = static_cast<std::uint64_t>(maxInclusive - minInclusive) + 1u;
        return minInclusive + static_cast<int>(NextUint64() % span);
    }

private:
    std::uint64_t m_State = 1337u;
};

inline float SanitizeFloat(float value, float fallback = 0.0f)
{
    return std::isfinite(value) ? value : fallback;
}

inline float ClampFloat(float value, float minVal, float maxVal)
{
    if (!std::isfinite(value))
        return minVal;
    return std::clamp(value, minVal, maxVal);
}

inline float SmoothStep(float edge0, float edge1, float x)
{
    if (edge1 <= edge0)
        return x >= edge0 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float SmoothMinPoly(float a, float b, float k)
{
    if (k <= 1.0e-6f)
        return std::min(a, b);
    const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    return b * (1.0f - h) + a * h - k * h * (1.0f - h);
}

inline float SmoothMinPolyBlend(float a, float b, float k, float& outBlend)
{
    if (k <= 1.0e-6f)
    {
        outBlend = (a <= b) ? 1.0f : 0.0f;
        return std::min(a, b);
    }
    const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    outBlend = h;
    return b * (1.0f - h) + a * h - k * h * (1.0f - h);
}

inline float SmoothMaxPoly(float a, float b, float k)
{
    return -SmoothMinPoly(-a, -b, k);
}

inline Mathematics::Vector3 NegateVec3(const Mathematics::Vector3& v)
{
    return Mathematics::Vector3(-v.x, -v.y, -v.z);
}

inline Mathematics::Vector3 AbsVec3(const Mathematics::Vector3& v)
{
    return Mathematics::Vector3(std::abs(v.x), std::abs(v.y), std::abs(v.z));
}

inline Mathematics::Vector3 MaxVec3(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    return Mathematics::Vector3(std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z));
}

inline Mathematics::Vector3 MinVec3(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    return Mathematics::Vector3(std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z));
}

inline Mathematics::Vector3 LerpVec3(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float t)
{
    return a + (b - a) * t;
}

inline Mathematics::Vector3 SafeNormalize(const Mathematics::Vector3& v,
                                          const Mathematics::Vector3& fallback = Mathematics::Vector3(0.0f, 1.0f, 0.0f))
{
    return v.NormalizeOr(fallback);
}

struct Bounds3D
{
    Mathematics::Vector3 Min = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    Mathematics::Vector3 Max = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    bool Valid = false;

    Mathematics::Vector3 Center() const
    {
        return (Min + Max) * 0.5f;
    }

    Mathematics::Vector3 Size() const
    {
        return Valid ? (Max - Min) : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    }
};

struct EdgeTopologyStats
{
    std::uint32_t BoundaryEdges = 0;
    std::uint32_t NonManifoldEdges = 0;
    std::uint32_t InconsistentEdges = 0;
    std::uint32_t DegenerateTriangles = 0;

    bool IsWatertight() const
    {
        return BoundaryEdges == 0u && NonManifoldEdges == 0u && InconsistentEdges == 0u;
    }
};

struct TriangleMeshData
{
    std::vector<Mathematics::Vector3> Vertices;
    std::vector<Mathematics::Vector3> Normals;
    std::vector<Mathematics::Vector2> UVs;
    std::vector<std::uint32_t> Indices;
    std::vector<std::uint32_t> MaterialIds;

    void Clear()
    {
        Vertices.clear();
        Normals.clear();
        UVs.clear();
        Indices.clear();
        MaterialIds.clear();
    }

    std::size_t TriangleCount() const
    {
        return Indices.size() / 3u;
    }

    bool IsEmpty() const
    {
        return Vertices.empty() || Indices.size() < 3u;
    }

    Bounds3D ComputeBounds() const
    {
        Bounds3D bounds;
        if (Vertices.empty())
            return bounds;
        bounds.Min = Vertices[0];
        bounds.Max = Vertices[0];
        bounds.Valid = true;
        for (std::size_t i = 1; i < Vertices.size(); ++i)
        {
            bounds.Min = MinVec3(bounds.Min, Vertices[i]);
            bounds.Max = MaxVec3(bounds.Max, Vertices[i]);
        }
        return bounds;
    }

    float ComputeSignedVolume() const
    {
        double volume6 = 0.0;
        const std::size_t triCount = TriangleCount();
        for (std::size_t t = 0; t < triCount; ++t)
        {
            const std::uint32_t i0 = Indices[t * 3u];
            const std::uint32_t i1 = Indices[t * 3u + 1u];
            const std::uint32_t i2 = Indices[t * 3u + 2u];
            if (i0 >= Vertices.size() || i1 >= Vertices.size() || i2 >= Vertices.size())
                continue;
            const Mathematics::Vector3& a = Vertices[i0];
            const Mathematics::Vector3& b = Vertices[i1];
            const Mathematics::Vector3& c = Vertices[i2];
            const Mathematics::Vector3 cross = Mathematics::Vector3::Cross(b, c);
            volume6 += static_cast<double>(Mathematics::Vector3::Dot(a, cross));
        }
        return static_cast<float>(volume6 / 6.0);
    }

    EdgeTopologyStats AnalyzeTopology() const
    {
        EdgeTopologyStats stats;
        struct DirectedEdge
        {
            std::uint32_t Lo = 0;
            std::uint32_t Hi = 0;
            bool Forward = false;

            bool operator<(const DirectedEdge& other) const
            {
                if (Lo != other.Lo)
                    return Lo < other.Lo;
                return Hi < other.Hi;
            }
        };

        const std::size_t triCount = TriangleCount();
        std::vector<DirectedEdge> edges;
        edges.reserve(triCount * 3u);

        for (std::size_t t = 0; t < triCount; ++t)
        {
            const std::uint32_t tri[3] = {Indices[t * 3u], Indices[t * 3u + 1u], Indices[t * 3u + 2u]};
            if (tri[0] >= Vertices.size() || tri[1] >= Vertices.size() || tri[2] >= Vertices.size())
                continue;
            const Mathematics::Vector3 e0 = Vertices[tri[1]] - Vertices[tri[0]];
            const Mathematics::Vector3 e1 = Vertices[tri[2]] - Vertices[tri[0]];
            if (Mathematics::Vector3::Cross(e0, e1).LengthSquared() <= 1.0e-12f)
                ++stats.DegenerateTriangles;
            for (int k = 0; k < 3; ++k)
            {
                const std::uint32_t a = tri[k];
                const std::uint32_t b = tri[(k + 1) % 3];
                if (a == b)
                    continue;
                if (a < b)
                    edges.push_back({a, b, true});
                else
                    edges.push_back({b, a, false});
            }
        }

        std::sort(edges.begin(), edges.end());

        std::size_t i = 0;
        while (i < edges.size())
        {
            std::size_t j = i + 1;
            std::uint32_t forwardCount = edges[i].Forward ? 1u : 0u;
            std::uint32_t backwardCount = edges[i].Forward ? 0u : 1u;
            while (j < edges.size() && edges[j].Lo == edges[i].Lo && edges[j].Hi == edges[i].Hi)
            {
                if (edges[j].Forward)
                    ++forwardCount;
                else
                    ++backwardCount;
                ++j;
            }
            const std::size_t count = j - i;
            if (count == 1u)
                ++stats.BoundaryEdges;
            else if (count > 2u)
                ++stats.NonManifoldEdges;
            else if (forwardCount != 1u || backwardCount != 1u)
                ++stats.InconsistentEdges;
            i = j;
        }

        return stats;
    }

    bool HasValidNormals() const
    {
        if (Normals.size() != Vertices.size() || Vertices.empty())
            return false;
        for (const Mathematics::Vector3& n : Normals)
        {
            const float lenSq = n.LengthSquared();
            if (!std::isfinite(lenSq) || lenSq < 0.8f || lenSq > 1.2f)
                return false;
        }
        return true;
    }

    void RecomputeVertexNormals()
    {
        Normals.assign(Vertices.size(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        const std::size_t triCount = TriangleCount();
        for (std::size_t t = 0; t < triCount; ++t)
        {
            const std::uint32_t i0 = Indices[t * 3u];
            const std::uint32_t i1 = Indices[t * 3u + 1u];
            const std::uint32_t i2 = Indices[t * 3u + 2u];
            if (i0 >= Vertices.size() || i1 >= Vertices.size() || i2 >= Vertices.size())
                continue;
            const Mathematics::Vector3 e1 = Vertices[i1] - Vertices[i0];
            const Mathematics::Vector3 e2 = Vertices[i2] - Vertices[i0];
            const Mathematics::Vector3 faceNormal = Mathematics::Vector3::Cross(e1, e2);
            Normals[i0] = Normals[i0] + faceNormal;
            Normals[i1] = Normals[i1] + faceNormal;
            Normals[i2] = Normals[i2] + faceNormal;
        }
        for (Mathematics::Vector3& n : Normals)
            n = SafeNormalize(n, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    }

    void ShiftY(float deltaY)
    {
        for (Mathematics::Vector3& v : Vertices)
            v.y += deltaY;
    }
};

} // namespace GameEngine::SdfAndProcgeo
