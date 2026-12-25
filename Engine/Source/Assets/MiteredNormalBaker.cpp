#include "Assets/MiteredNormalBaker.h"

#include "Assets/ModelAsset.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <tuple>
#include <vector>

namespace GameEngine
{
namespace
{
using Mathematics::Vector3;

constexpr double kMinCrossLengthSq = 1.0e-20;
constexpr double kMinAreaSq = 1.0e-12;
constexpr double kMinDotNormal = 1.0e-5;
constexpr float kMinMetersPerUv = 1.0e-4f;
constexpr float kMaxMetersPerUv = 1.0e4f;

struct PositionKey
{
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;

    bool operator==(const PositionKey& other) const = default;
};

struct PositionKeyHash
{
    size_t operator()(const PositionKey& k) const noexcept
    {
        uint64_t h = static_cast<uint64_t>(k.x) * 0x9e3779b97f4a7c15ull;
        h ^= static_cast<uint64_t>(k.y) * 0xbf58476d1ce4e5b9ull + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        h ^= static_cast<uint64_t>(k.z) * 0x94d049bb133111ebull + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return static_cast<size_t>(h);
    }
};

struct DoubleVec3
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

DoubleVec3 ReadPos(const Vertex& v)
{
    return {static_cast<double>(v.Position[0]),
            static_cast<double>(v.Position[1]),
            static_cast<double>(v.Position[2])};
}

DoubleVec3 ReadNorm(const Vertex& v)
{
    return {static_cast<double>(v.Normal[0]),
            static_cast<double>(v.Normal[1]),
            static_cast<double>(v.Normal[2])};
}

bool IsFinite(const DoubleVec3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

DoubleVec3 Sub(const DoubleVec3& a, const DoubleVec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

DoubleVec3 Cross(const DoubleVec3& a, const DoubleVec3& b)
{
    return {a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}

double Dot(const DoubleVec3& a, const DoubleVec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

double LengthSq(const DoubleVec3& v)
{
    return Dot(v, v);
}

double CornerAngle(const DoubleVec3& eA, const DoubleVec3& eB)
{
    const double la = std::sqrt(LengthSq(eA));
    const double lb = std::sqrt(LengthSq(eB));
    if (la <= 1.0e-12 || lb <= 1.0e-12)
        return 0.0;
    const double s = std::sqrt(LengthSq(Cross(eA, eB)));
    const double c = Dot(eA, eB);
    return std::atan2(s, c);
}

struct CornerBucket
{
    DoubleVec3 SumNormal{};
    double SumArea3D = 0.0;
    double SumAreaUV = 0.0;
    std::vector<DoubleVec3> FaceNormals;
    DoubleVec3 UnitSmooth{};
    float MiterScale = 1.0f;
    float MetersPerUv = 1.0f;
};

void AddDistinctFaceNormal(std::vector<DoubleVec3>& list, const DoubleVec3& n)
{
    for (const DoubleVec3& existing : list)
    {
        if (Dot(existing, n) > 0.9999)
            return;
    }
    list.push_back(n);
}

bool ValidOptions(const MiteredSmoothNormalOptions& options)
{
    return std::isfinite(options.MaxMiterScale) && options.MaxMiterScale >= 1.0f &&
           std::isfinite(options.PositionWeldEpsilon) && options.PositionWeldEpsilon > 0.0f;
}

PositionKey MakeKey(const DoubleVec3& p, double invEps)
{
    return PositionKey{
        static_cast<int64_t>(std::llround(p.x * invEps)),
        static_cast<int64_t>(std::llround(p.y * invEps)),
        static_cast<int64_t>(std::llround(p.z * invEps)),
    };
}

} // namespace

bool ComputeMiteredSmoothNormals(std::span<const Vertex> vertices,
                                 std::span<const uint32_t> indices,
                                 std::vector<float>& outPackedVec4,
                                 const MiteredSmoothNormalOptions& options)
{
    if (!ValidOptions(options) || vertices.empty() || indices.size() < 3)
        return false;

    const size_t triCount = indices.size() / 3;
    const size_t usedIndexCount = triCount * 3;
    for (size_t i = 0; i < usedIndexCount; ++i)
    {
        if (indices[i] >= vertices.size())
            return false;
    }

    const double invEps = 1.0 / static_cast<double>(options.PositionWeldEpsilon);
    std::vector<uint32_t> vertexToBucket(vertices.size(), 0u);
    std::vector<CornerBucket> buckets;
    buckets.reserve(vertices.size());
    FastHashMap<PositionKey, uint32_t, PositionKeyHash> keyToBucket;
    keyToBucket.reserve(vertices.size());

    for (size_t vi = 0; vi < vertices.size(); ++vi)
    {
        const DoubleVec3 p = ReadPos(vertices[vi]);
        const PositionKey key = IsFinite(p) ? MakeKey(p, invEps) : PositionKey{static_cast<int64_t>(vi), 0, 0};
        const auto [it, inserted] = keyToBucket.emplace(key, static_cast<uint32_t>(buckets.size()));
        if (inserted)
            buckets.emplace_back();
        vertexToBucket[vi] = it->second;
    }

    for (size_t t = 0; t < triCount; ++t)
    {
        const uint32_t i0 = indices[t * 3 + 0];
        const uint32_t i1 = indices[t * 3 + 1];
        const uint32_t i2 = indices[t * 3 + 2];

        const DoubleVec3 p0 = ReadPos(vertices[i0]);
        const DoubleVec3 p1 = ReadPos(vertices[i1]);
        const DoubleVec3 p2 = ReadPos(vertices[i2]);
        if (!IsFinite(p0) || !IsFinite(p1) || !IsFinite(p2))
            continue;

        const DoubleVec3 e01 = Sub(p1, p0);
        const DoubleVec3 e02 = Sub(p2, p0);
        const DoubleVec3 e12 = Sub(p2, p1);
        const DoubleVec3 e10 = {-e01.x, -e01.y, -e01.z};
        const DoubleVec3 e20 = {-e02.x, -e02.y, -e02.z};
        const DoubleVec3 e21 = {-e12.x, -e12.y, -e12.z};

        const DoubleVec3 rawCross = Cross(e01, e02);
        const double crossLenSq = LengthSq(rawCross);
        if (crossLenSq <= kMinCrossLengthSq)
            continue;

        const double crossLen = std::sqrt(crossLenSq);
        const double area3D = 0.5 * crossLen;
        const DoubleVec3 fn = {rawCross.x / crossLen, rawCross.y / crossLen, rawCross.z / crossLen};

        const double u0 = static_cast<double>(vertices[i0].TexCoords[0]);
        const double v0 = static_cast<double>(vertices[i0].TexCoords[1]);
        const double du1 = static_cast<double>(vertices[i1].TexCoords[0]) - u0;
        const double dv1 = static_cast<double>(vertices[i1].TexCoords[1]) - v0;
        const double du2 = static_cast<double>(vertices[i2].TexCoords[0]) - u0;
        const double dv2 = static_cast<double>(vertices[i2].TexCoords[1]) - v0;
        const double uvDet = std::abs(du1 * dv2 - dv1 * du2);
        const double areaUV = std::isfinite(uvDet) ? 0.5 * uvDet : 0.0;

        const std::array<uint32_t, 3> triBuckets = {
            vertexToBucket[i0],
            vertexToBucket[i1],
            vertexToBucket[i2],
        };
        const std::array<double, 3> angles = {
            CornerAngle(e01, e02),
            CornerAngle(e12, e10),
            CornerAngle(e20, e21),
        };

        for (size_t c = 0; c < 3; ++c)
        {
            CornerBucket& b = buckets[triBuckets[c]];
            const double w = angles[c];
            b.SumNormal.x += fn.x * w;
            b.SumNormal.y += fn.y * w;
            b.SumNormal.z += fn.z * w;
            b.SumArea3D += area3D;
            b.SumAreaUV += areaUV;
            AddDistinctFaceNormal(b.FaceNormals, fn);
        }
    }

    const double minAllowedDot = std::max(kMinDotNormal, 1.0 / static_cast<double>(options.MaxMiterScale));
    for (CornerBucket& b : buckets)
    {
        const double lenSq = LengthSq(b.SumNormal);
        if (lenSq > kMinCrossLengthSq)
        {
            const double invLen = 1.0 / std::sqrt(lenSq);
            b.UnitSmooth = {b.SumNormal.x * invLen, b.SumNormal.y * invLen, b.SumNormal.z * invLen};

            double minDot = 1.0;
            for (const DoubleVec3& fn : b.FaceNormals)
                minDot = std::min(minDot, Dot(b.UnitSmooth, fn));

            const double denom = std::max(minDot, minAllowedDot);
            const double scale = std::clamp(1.0 / denom, 1.0, static_cast<double>(options.MaxMiterScale));
            b.MiterScale = static_cast<float>(scale);
        }

        if (b.SumArea3D > kMinAreaSq && b.SumAreaUV > kMinAreaSq)
        {
            const double ratio = std::sqrt(b.SumArea3D / b.SumAreaUV);
            b.MetersPerUv = static_cast<float>(
                std::clamp(ratio, static_cast<double>(kMinMetersPerUv), static_cast<double>(kMaxMetersPerUv)));
        }
        else
        {
            b.MetersPerUv = 1.0f;
        }
    }

    std::vector<float> result;
    result.resize(vertices.size() * 4u);
    for (size_t vi = 0; vi < vertices.size(); ++vi)
    {
        const CornerBucket& b = buckets[vertexToBucket[vi]];
        DoubleVec3 dir = b.UnitSmooth;
        float scale = b.MiterScale;
        if (LengthSq(dir) <= kMinCrossLengthSq)
        {
            const DoubleVec3 vn = ReadNorm(vertices[vi]);
            const double vnLenSq = LengthSq(vn);
            if (IsFinite(vn) && vnLenSq > kMinCrossLengthSq)
            {
                const double invLen = 1.0 / std::sqrt(vnLenSq);
                dir = {vn.x * invLen, vn.y * invLen, vn.z * invLen};
            }
            else
            {
                dir = {0.0, 1.0, 0.0};
            }
            scale = 1.0f;
        }
        result[vi * 4u + 0u] = static_cast<float>(dir.x) * scale;
        result[vi * 4u + 1u] = static_cast<float>(dir.y) * scale;
        result[vi * 4u + 2u] = static_cast<float>(dir.z) * scale;
        result[vi * 4u + 3u] = b.MetersPerUv;
    }

    outPackedVec4 = std::move(result);
    return true;
}

bool BakeMiteredSmoothNormals(Mesh& mesh, const MiteredSmoothNormalOptions& options)
{
    if (!ValidOptions(options) || mesh.Vertices.empty() || mesh.Indices.size() < 3)
        return false;

    std::vector<float> basePacked;
    if (!ComputeMiteredSmoothNormals(
            std::span<const Vertex>(mesh.Vertices.data(), mesh.Vertices.size()),
            std::span<const uint32_t>(mesh.Indices.data(), mesh.Indices.size()),
            basePacked, options))
    {
        return false;
    }

    Vector<Vector<float>> extraPacked;
    if (!mesh.ExtraLODVertices.empty())
    {
        extraPacked.resize(mesh.ExtraLODVertices.size());
        for (size_t i = 0; i < mesh.ExtraLODVertices.size(); ++i)
        {
            const auto& lodVerts = mesh.ExtraLODVertices[i];
            if (lodVerts.empty() || i >= mesh.ExtraLODs.size() || mesh.ExtraLODs[i].size() < 3)
                continue;
            std::vector<float> lodBuf;
            if (!ComputeMiteredSmoothNormals(
                    std::span<const Vertex>(lodVerts.data(), lodVerts.size()),
                    std::span<const uint32_t>(mesh.ExtraLODs[i].data(), mesh.ExtraLODs[i].size()),
                    lodBuf, options))
            {
                return false;
            }
            extraPacked[i].assign(lodBuf.begin(), lodBuf.end());
        }
    }

    mesh.SmoothNormals.assign(basePacked.begin(), basePacked.end());
    mesh.ExtraLODSmoothNormals = std::move(extraPacked);
    return true;
}

} // namespace GameEngine
