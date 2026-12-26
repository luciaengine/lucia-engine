#include "ProcThreeTreeBranchWelder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GameEngine::ProcThreeTree
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kPosQuantizeScale = 10000.0f;

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o)
    {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }
};

struct Vec2
{
    float x = 0.0f;
    float y = 0.0f;

    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
};

float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

float LengthSq(const Vec3& v)
{
    return Dot(v, v);
}

float Length(const Vec3& v)
{
    return std::sqrt(LengthSq(v));
}

Vec3 Normalize(const Vec3& v, const Vec3& fallback = {0.0f, 1.0f, 0.0f})
{
    const float len = Length(v);
    if (len <= 1e-6f || !std::isfinite(len))
        return fallback;
    const float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

bool IsFinite(const Vec3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

Vec3 LoadPos(const Mesh& mesh, uint32_t idx)
{
    const auto& p = mesh.Vertices[idx].Position;
    return {p[0], p[1], p[2]};
}

Vec3 LoadNormal(const Mesh& mesh, uint32_t idx)
{
    const auto& n = mesh.Vertices[idx].Normal;
    return {n[0], n[1], n[2]};
}

Vec2 LoadUv0(const Mesh& mesh, uint32_t idx)
{
    const auto& uv = mesh.Vertices[idx].TexCoords;
    return {uv[0], uv[1]};
}

struct PosKey
{
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;

    bool operator==(const PosKey& o) const = default;
};

struct PosKeyHash
{
    size_t operator()(const PosKey& k) const noexcept
    {
        uint64_t h = static_cast<uint64_t>(k.x) * 0x9e3779b97f4a7c15ull;
        h ^= static_cast<uint64_t>(k.y) * 0xbf58476d1ce4e5b9ull + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        h ^= static_cast<uint64_t>(k.z) * 0x94d049bb133111ebull + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return static_cast<size_t>(h);
    }
};

PosKey MakePosKey(const Vec3& p)
{
    return {
        static_cast<int64_t>(std::llround(static_cast<double>(p.x) * kPosQuantizeScale)),
        static_cast<int64_t>(std::llround(static_cast<double>(p.y) * kPosQuantizeScale)),
        static_cast<int64_t>(std::llround(static_cast<double>(p.z) * kPosQuantizeScale)),
    };
}

struct TubeInfo
{
    uint32_t vStart = 0;
    uint32_t indexOffset = 0;
    uint32_t rings = 0;
    uint32_t segs = 0;
    uint32_t cols = 0;
    bool flippedWinding = true;
    float totalLength = 0.0f;
    std::vector<Vec3> centers;
    std::vector<float> radii;
    std::vector<Vec3> tangents;

    uint32_t Vert(uint32_t i, uint32_t j) const { return vStart + i * cols + j; }
    uint32_t QuadTriOffset(uint32_t i, uint32_t j) const { return indexOffset + (i * segs + j) * 6u; }
};

bool MatchesQuadIndices(const std::vector<uint32_t>& indices,
                        uint32_t off,
                        uint32_t a,
                        uint32_t b,
                        uint32_t c,
                        uint32_t d,
                        bool flipped)
{
    if (off + 6u > indices.size())
        return false;
    if (flipped)
    {
        return indices[off + 0u] == a && indices[off + 1u] == c && indices[off + 2u] == b &&
               indices[off + 3u] == a && indices[off + 4u] == d && indices[off + 5u] == c;
    }
    return indices[off + 0u] == a && indices[off + 1u] == b && indices[off + 2u] == c &&
           indices[off + 3u] == a && indices[off + 4u] == c && indices[off + 5u] == d;
}

std::vector<TubeInfo> DetectTubes(const Mesh& mesh)
{
    std::vector<TubeInfo> tubes;
    const size_t idxCount = mesh.Indices.size();
    const size_t vertCount = mesh.Vertices.size();
    if (idxCount < 6u * 4u * 3u || vertCount < 5u * 4u)
        return tubes;

    size_t cursor = 0;
    while (cursor + 6u <= idxCount)
    {
        const uint32_t i0 = mesh.Indices[cursor + 0u];
        const uint32_t i1 = mesh.Indices[cursor + 1u];
        const uint32_t i2 = mesh.Indices[cursor + 2u];
        const uint32_t i3 = mesh.Indices[cursor + 3u];
        const uint32_t i4 = mesh.Indices[cursor + 4u];
        const uint32_t i5 = mesh.Indices[cursor + 5u];

        bool flipped = false;
        uint32_t a = i0;
        uint32_t cols = 0;
        if (i3 == i0 && i2 == i0 + 1u && i1 == i5 && i4 > i0 + 1u && i1 == i4 + 1u)
        {
            flipped = true;
            cols = i4 - i0;
        }
        else if (i3 == i0 && i1 == i0 + 1u && i2 == i4 && i5 > i0 + 1u && i2 == i5 + 1u)
        {
            flipped = false;
            cols = i5 - i0;
        }
        else
        {
            cursor += 6u;
            continue;
        }

        if (cols < 5u)
        {
            cursor += 6u;
            continue;
        }
        const uint32_t segs = cols - 1u;
        const uint32_t vStart = a;
        if (static_cast<size_t>(vStart) + static_cast<size_t>(cols) * 4u > vertCount)
        {
            cursor += 6u;
            continue;
        }

        uint32_t rings = 0;
        while (cursor + static_cast<size_t>(rings + 1u) * segs * 6u <= idxCount)
        {
            const uint32_t r = rings;
            if (static_cast<size_t>(vStart) + static_cast<size_t>(r + 2u) * cols > vertCount)
                break;

            bool ringMatches = true;
            for (uint32_t j = 0; j < segs; ++j)
            {
                const uint32_t va = vStart + r * cols + j;
                const uint32_t vb = va + 1u;
                const uint32_t vd = va + cols;
                const uint32_t vc = vd + 1u;
                const uint32_t off = static_cast<uint32_t>(cursor + (static_cast<size_t>(r) * segs + j) * 6u);
                if (!MatchesQuadIndices(mesh.Indices, off, va, vb, vc, vd, flipped))
                {
                    ringMatches = false;
                    break;
                }
            }
            if (!ringMatches)
                break;
            ++rings;
        }

        if (rings < 3u)
        {
            cursor += 6u;
            continue;
        }

        // Verify UV-seam column coincides with column 0 on every ring.
        const uint32_t rowCount = rings + 1u;
        float maxSeamGap = 0.0f;
        for (uint32_t r = 0; r < rowCount; ++r)
        {
            const Vec3 p0 = LoadPos(mesh, vStart + r * cols);
            const Vec3 pS = LoadPos(mesh, vStart + r * cols + segs);
            maxSeamGap = std::max(maxSeamGap, Length(pS - p0));
        }

        if (maxSeamGap > 1e-2f)
        {
            cursor += static_cast<size_t>(rings) * segs * 6u;
            continue;
        }

        TubeInfo t{};
        t.vStart = vStart;
        t.indexOffset = static_cast<uint32_t>(cursor);
        t.rings = rings;
        t.segs = segs;
        t.cols = cols;
        t.flippedWinding = flipped;
        t.centers.resize(rowCount);
        t.radii.resize(rowCount);
        t.tangents.resize(rowCount);

        for (uint32_t r = 0; r < rowCount; ++r)
        {
            Vec3 c{};
            for (uint32_t j = 0; j < segs; ++j)
                c += LoadPos(mesh, t.Vert(r, j));
            c = c * (1.0f / static_cast<float>(segs));
            t.centers[r] = c;

            float radSum = 0.0f;
            for (uint32_t j = 0; j < segs; ++j)
                radSum += Length(LoadPos(mesh, t.Vert(r, j)) - c);
            t.radii[r] = radSum / static_cast<float>(segs);
        }

        float totalLen = 0.0f;
        for (uint32_t r = 0; r < rowCount; ++r)
        {
            if (r > 0u)
                totalLen += Length(t.centers[r] - t.centers[r - 1u]);
            const uint32_t prevR = (r > 0u) ? (r - 1u) : 0u;
            const uint32_t nextR = (r + 1u < rowCount) ? (r + 1u) : (rowCount - 1u);
            t.tangents[r] = Normalize(t.centers[nextR] - t.centers[prevR], {0.0f, 1.0f, 0.0f});
        }
        t.totalLength = totalLen;

        tubes.push_back(std::move(t));
        cursor += static_cast<size_t>(rings) * segs * 6u;
    }

    return tubes;
}

struct TrunkProjection
{
    float ringS = 0.0f;
    Vec3 point{};
    float radius = 0.0f;
    Vec3 tangent{0.0f, 1.0f, 0.0f};
    float dist = 0.0f;
};

TrunkProjection ProjectOntoTube(const TubeInfo& trunk, const Vec3& p)
{
    TrunkProjection best{};
    best.dist = std::numeric_limits<float>::max();
    const uint32_t segCount = trunk.rings;
    for (uint32_t r = 0; r < segCount; ++r)
    {
        const Vec3 a = trunk.centers[r];
        const Vec3 b = trunk.centers[r + 1u];
        const Vec3 ab = b - a;
        const float abLenSq = LengthSq(ab);
        const float u = (abLenSq > 1e-8f) ? std::clamp(Dot(p - a, ab) / abLenSq, 0.0f, 1.0f) : 0.0f;
        const Vec3 q = a + ab * u;
        const float d = Length(p - q);
        if (d < best.dist)
        {
            best.dist = d;
            best.ringS = static_cast<float>(r) + u;
            best.point = q;
            best.radius = trunk.radii[r] * (1.0f - u) + trunk.radii[r + 1u] * u;
            best.tangent = Normalize(trunk.tangents[r] * (1.0f - u) + trunk.tangents[r + 1u] * u,
                                     trunk.tangents[r]);
        }
    }
    return best;
}

struct Frame3
{
    Vec3 n{1.0f, 0.0f, 0.0f};
    Vec3 b{0.0f, 0.0f, 1.0f};
    Vec3 t{0.0f, 1.0f, 0.0f};
};

Frame3 BuildFrame(const Vec3& tangent, const Vec3& refDir)
{
    Frame3 f{};
    f.t = Normalize(tangent, {0.0f, 1.0f, 0.0f});
    Vec3 n = refDir - f.t * Dot(refDir, f.t);
    if (LengthSq(n) <= 1e-6f)
    {
        const Vec3 alt = (std::fabs(f.t.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        n = alt - f.t * Dot(alt, f.t);
    }
    f.n = Normalize(n, {1.0f, 0.0f, 0.0f});
    f.b = Normalize(Cross(f.t, f.n), {0.0f, 0.0f, 1.0f});
    return f;
}

float Wrap01(float x)
{
    float r = x - std::floor(x);
    if (r >= 1.0f)
        r -= 1.0f;
    if (r < 0.0f)
        r += 1.0f;
    return r;
}

float Angle01(const Vec3& p, const Vec3& center, const Frame3& frame)
{
    const Vec3 d = p - center;
    const float ang = std::atan2(Dot(d, frame.b), Dot(d, frame.n));
    return Wrap01(ang / kTwoPi);
}

Vec3 CubicHermite(const Vec3& p0, const Vec3& m0, const Vec3& p1, const Vec3& m1, float t)
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float h11 = t3 - t2;
    return p0 * h00 + m0 * h10 + p1 * h01 + m1 * h11;
}

struct RimEdge
{
    uint32_t startVert = 0;
    uint32_t endVert = 0;
};

struct CandidateBranch
{
    uint32_t tubeIndex = 0;
    uint32_t clearRing = 1;
    TrunkProjection attach{};
    float clearRadius = 0.0f;
    Vec3 exitDir{};
};

void EnsureAuxChannels(Mesh& wood, bool preserveVertexColors)
{
    const size_t vCount = wood.Vertices.size();
    if (wood.Color0.size() != vCount * 4u)
    {
        const float fillRgb = preserveVertexColors ? 1.0f : 0.0f;
        wood.Color0.assign(vCount * 4u, fillRgb);
        for (size_t i = 0; i < vCount; ++i)
            wood.Color0[i * 4u + 3u] = 1.0f;
    }
    if (wood.TexCoords1.size() != vCount * 2u)
    {
        wood.TexCoords1.resize(vCount * 2u);
        for (size_t i = 0; i < vCount; ++i)
        {
            wood.TexCoords1[i * 2u + 0u] = wood.Vertices[i].TexCoords[0];
            wood.TexCoords1[i * 2u + 1u] = wood.Vertices[i].TexCoords[1];
        }
    }
}

std::array<float, 4> LoadColor0(const Mesh& wood, uint32_t idx, bool preserveVertexColors)
{
    if (wood.Color0.size() >= (static_cast<size_t>(idx) + 1u) * 4u)
    {
        const size_t base = static_cast<size_t>(idx) * 4u;
        return {wood.Color0[base + 0u], wood.Color0[base + 1u], wood.Color0[base + 2u], wood.Color0[base + 3u]};
    }
    return preserveVertexColors ? std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f}
                                : std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f};
}

std::array<float, 4> LerpColor4(const std::array<float, 4>& a, const std::array<float, 4>& b, float t)
{
    return {
        a[0] + (b[0] - a[0]) * t,
        a[1] + (b[1] - a[1]) * t,
        a[2] + (b[2] - a[2]) * t,
        a[3] + (b[3] - a[3]) * t,
    };
}

uint32_t AppendVertex(Mesh& wood,
                      const Vec3& pos,
                      const Vec3& normal,
                      const Vec2& uv0,
                      const Vec2& uv1,
                      const std::array<float, 4>& color0)
{
    const uint32_t idx = static_cast<uint32_t>(wood.Vertices.size());
    Vertex v{};
    v.Position[0] = pos.x;
    v.Position[1] = pos.y;
    v.Position[2] = pos.z;
    const Vec3 n = Normalize(normal, {0.0f, 1.0f, 0.0f});
    v.Normal[0] = n.x;
    v.Normal[1] = n.y;
    v.Normal[2] = n.z;
    v.TexCoords[0] = uv0.x;
    v.TexCoords[1] = uv0.y;
    v.Tangent[0] = 1.0f;
    v.Tangent[1] = 0.0f;
    v.Tangent[2] = 0.0f;
    v.Tangent[3] = 1.0f;
    wood.Vertices.push_back(v);

    wood.TexCoords1.push_back(uv1.x);
    wood.TexCoords1.push_back(uv1.y);

    wood.Color0.push_back(color0[0]);
    wood.Color0.push_back(color0[1]);
    wood.Color0.push_back(color0[2]);
    wood.Color0.push_back(color0[3]);
    return idx;
}

void EmitOutwardTriangle(const Mesh& wood,
                         std::vector<uint32_t>& outIndices,
                         uint32_t i0,
                         uint32_t i1,
                         uint32_t i2,
                         const Vec3& outDir)
{
    const Vec3 p0 = LoadPos(wood, i0);
    const Vec3 p1 = LoadPos(wood, i1);
    const Vec3 p2 = LoadPos(wood, i2);
    const Vec3 g = Cross(p1 - p0, p2 - p0);
    if (Dot(g, outDir) < 0.0f)
        std::swap(i1, i2);
    outIndices.push_back(i0);
    outIndices.push_back(i1);
    outIndices.push_back(i2);
}

void UpdateMeshBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
    {
        std::fill_n(mesh.MinBounds, 3, 0.0f);
        std::fill_n(mesh.MaxBounds, 3, 0.0f);
        return;
    }
    std::fill_n(mesh.MinBounds, 3, std::numeric_limits<float>::max());
    std::fill_n(mesh.MaxBounds, 3, std::numeric_limits<float>::lowest());
    for (const Vertex& v : mesh.Vertices)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], v.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], v.Position[axis]);
        }
    }
}

struct TrunkUvChart
{
    const Mesh* wood = nullptr;
    const TubeInfo* trunk = nullptr;
    float u0 = 0.0f;
    float uSpan = 1.0f;
    float azSign = 1.0f;
    float centerPhi = 0.0f;
    float centerU = 0.5f;

    Frame3 RingFrame(uint32_t r) const
    {
        const uint32_t rc = std::min(r, trunk->rings);
        const Vec3 ref = LoadPos(*wood, trunk->Vert(rc, 0u)) - trunk->centers[rc];
        Frame3 f = BuildFrame(trunk->tangents[rc], ref);
        if (azSign < 0.0f)
            f.b = f.b * -1.0f;
        return f;
    }

    float UnwrapPhiNear(float phi, float refPhi) const
    {
        float d = phi - refPhi;
        while (d > 0.5f)
            d -= 1.0f;
        while (d < -0.5f)
            d += 1.0f;
        return refPhi + d;
    }

    float WrapDeltaU(float du) const
    {
        const float absSpan = std::fabs(uSpan);
        if (absSpan <= 1e-5f)
            return 0.0f;
        float d = du;
        while (d > 0.5f * absSpan)
            d -= absSpan;
        while (d < -0.5f * absSpan)
            d += absSpan;
        return d;
    }

    Vec2 EvalRaw(const Vec3& pos) const
    {
        const TrunkProjection proj = ProjectOntoTube(*trunk, pos);
        const uint32_t r0 = std::min(static_cast<uint32_t>(std::floor(proj.ringS)), trunk->rings - 1u);
        const uint32_t r1 = std::min(r0 + 1u, trunk->rings);
        const float frac = std::clamp(proj.ringS - static_cast<float>(r0), 0.0f, 1.0f);

        const float v0 = LoadUv0(*wood, trunk->Vert(r0, 0u)).y;
        const float v1 = LoadUv0(*wood, trunk->Vert(r1, 0u)).y;
        const float v = v0 * (1.0f - frac) + v1 * frac;

        const Frame3 f0 = RingFrame(r0);
        const Frame3 f1 = RingFrame(r1);
        const Vec3 interpN = Normalize(f0.n * (1.0f - frac) + f1.n * frac, f0.n);
        const Vec3 interpT = Normalize(f0.t * (1.0f - frac) + f1.t * frac, f0.t);
        Frame3 localFrame = BuildFrame(interpT, interpN);
        if (Dot(localFrame.b, f0.b) < 0.0f)
            localFrame.b = localFrame.b * -1.0f;

        const float phi = UnwrapPhiNear(Angle01(pos, proj.point, localFrame), centerPhi);
        const float u = u0 + uSpan * phi;
        return {u, v};
    }

    Vec2 EvalAnchored(const Vec3& pos, uint32_t rimVertIdx) const
    {
        const Vec2 uvRim = LoadUv0(*wood, rimVertIdx);
        const Vec2 rawTarget = EvalRaw(pos);
        const Vec2 rawRim = EvalRaw(LoadPos(*wood, rimVertIdx));
        return {
            uvRim.x + WrapDeltaU(rawTarget.x - rawRim.x),
            uvRim.y + (rawTarget.y - rawRim.y),
        };
    }
};

TrunkUvChart BuildTrunkUvChart(const Mesh& wood,
                               const TubeInfo& trunk,
                               uint32_t iCenter,
                               const Vec3& refWorldPos)
{
    TrunkUvChart chart{};
    chart.wood = &wood;
    chart.trunk = &trunk;

    const float uStart = LoadUv0(wood, trunk.Vert(iCenter, 0u)).x;
    const float uSpanRaw = LoadUv0(wood, trunk.Vert(iCenter, trunk.segs)).x - uStart;
    if (std::fabs(uSpanRaw) > 0.1f && std::fabs(uSpanRaw) < 64.0f)
    {
        chart.u0 = uStart;
        chart.uSpan = uSpanRaw;
    }

    const Vec3 refDir = LoadPos(wood, trunk.Vert(iCenter, 0u)) - trunk.centers[iCenter];
    const Frame3 baseFrame = BuildFrame(trunk.tangents[iCenter], refDir);
    float signedSpan = 0.0f;
    for (uint32_t j = 0; j < trunk.segs; ++j)
    {
        const float a0 = (j == 0u) ? 0.0f : Angle01(LoadPos(wood, trunk.Vert(iCenter, j)), trunk.centers[iCenter], baseFrame);
        const float a1 = (j + 1u == trunk.segs) ? 0.0f
                                                : Angle01(LoadPos(wood, trunk.Vert(iCenter, j + 1u)),
                                                          trunk.centers[iCenter], baseFrame);
        float d = a1 - a0;
        if (d > 0.5f)
            d -= 1.0f;
        if (d < -0.5f)
            d += 1.0f;
        signedSpan += d;
    }
    chart.azSign = (signedSpan < 0.0f) ? -1.0f : 1.0f;

    const Frame3 cFrame = chart.RingFrame(iCenter);
    chart.centerPhi = Angle01(refWorldPos, trunk.centers[iCenter], cFrame);
    chart.centerU = chart.u0 + chart.uSpan * chart.centerPhi;
    return chart;
}

} // namespace

BranchCollarWeldStats WeldBranchCollars(Mesh& wood, const BranchCollarWeldOptions& options)
{
    BranchCollarWeldStats stats{};
    if (!options.Enabled || wood.Vertices.empty() || wood.Indices.size() < 6u * 4u * 3u)
        return stats;

    const std::vector<TubeInfo> tubes = DetectTubes(wood);
    stats.DetectedTubes = static_cast<uint32_t>(tubes.size());
    if (tubes.size() < 2u)
        return stats;

    // Identify primary trunk: prefer the tube at vertex 0, otherwise the largest-radius tube with >= 6 rings.
    size_t trunkIdx = tubes.size();
    float bestTrunkScore = -1.0f;
    for (size_t i = 0; i < tubes.size(); ++i)
    {
        if (tubes[i].rings < 6u)
            continue;
        if (tubes[i].vStart == 0u)
        {
            trunkIdx = i;
            break;
        }
        const float score = tubes[i].radii[0] * std::sqrt(std::max(tubes[i].totalLength, 0.01f));
        if (score > bestTrunkScore)
        {
            bestTrunkScore = score;
            trunkIdx = i;
        }
    }
    if (trunkIdx >= tubes.size())
        return stats;

    const TubeInfo& trunk = tubes[trunkIdx];
    const uint32_t trunkQuadCount = trunk.rings * trunk.segs;
    if (trunkQuadCount == 0u)
        return stats;

    const float radiusScale = std::clamp(options.RadiusScale, 0.3f, 2.5f);
    const float clearSurfaceMargin = options.ClearSurfaceMargin * std::max(0.6f, radiusScale);
    const float clearCenterMargin = options.ClearCenterMargin * std::max(0.6f, radiusScale);

    // Collect candidate primary branches whose base originates inside or on the trunk.
    std::vector<CandidateBranch> candidates;
    for (size_t ti = 0; ti < tubes.size(); ++ti)
    {
        if (ti == trunkIdx)
            continue;
        const TubeInfo& branch = tubes[ti];
        if (branch.rings < 3u || branch.segs < 4u)
            continue;

        const TrunkProjection attach = ProjectOntoTube(trunk, branch.centers[0]);
        const float rTrunk = std::max(attach.radius, 1e-4f);
        if (attach.dist > 1.18f * rTrunk)
            continue;
        if (attach.ringS < 3.0f || attach.ringS > static_cast<float>(trunk.rings) - 3.0f)
            continue;
        if (branch.radii[0] < options.MinRadiusRatio * rTrunk)
            continue;
        if (branch.totalLength < options.MinLengthRatio * rTrunk)
            continue;

        uint32_t clearRing = branch.rings;
        const uint32_t startK = std::max(1u, options.MinClearRing);
        const uint32_t maxK = branch.rings >= 2u ? (branch.rings - 2u) : 0u;
        for (uint32_t k = startK; k <= maxK; ++k)
        {
            const float rb = std::max(branch.radii[k], 1e-4f);
            const TrunkProjection cProj = ProjectOntoTube(trunk, branch.centers[k]);
            if (cProj.dist < cProj.radius + clearCenterMargin * rb)
                continue;

            bool allClear = true;
            for (uint32_t j = 0; j < branch.segs; ++j)
            {
                const Vec3 vp = LoadPos(wood, branch.Vert(k, j));
                const TrunkProjection vProj = ProjectOntoTube(trunk, vp);
                if (vProj.dist < vProj.radius + clearSurfaceMargin * rb)
                {
                    allClear = false;
                    break;
                }
            }
            if (allClear)
            {
                clearRing = k;
                break;
            }
        }
        if (clearRing > maxK)
            continue;

        const Vec3 exitVec = branch.centers[clearRing] - attach.point;
        if (Length(exitVec) <= 1e-4f)
            continue;
        const Vec3 exitDir = Normalize(exitVec);
        if (std::fabs(Dot(exitDir, attach.tangent)) > options.MaxParallelDot)
            continue;

        CandidateBranch cand{};
        cand.tubeIndex = static_cast<uint32_t>(ti);
        cand.clearRing = clearRing;
        cand.attach = attach;
        cand.clearRadius = branch.radii[clearRing];
        cand.exitDir = exitDir;
        candidates.push_back(cand);
    }

    stats.CandidateBranches = static_cast<uint32_t>(candidates.size());
    if (candidates.empty())
        return stats;

    // Larger branches get cutout priority.
    std::sort(candidates.begin(), candidates.end(), [&](const CandidateBranch& a, const CandidateBranch& b) {
        if (std::fabs(a.clearRadius - b.clearRadius) > 1e-5f)
            return a.clearRadius > b.clearRadius;
        return tubes[a.tubeIndex].vStart < tubes[b.tubeIndex].vStart;
    });

    const size_t initialVertCount = wood.Vertices.size();
    std::vector<uint8_t> claimedTrunkQuads(trunkQuadCount, 0u);
    std::vector<uint8_t> removeQuadTriStarts(wood.Indices.size() / 3u, 0u);
    std::vector<uint32_t> collarIndices;
    std::unordered_set<PosKey, PosKeyHash> collarPosKeys;

    const float t1 = std::clamp(options.Ring1T, 0.15f, 0.55f);
    const float t2 = std::clamp(options.Ring2T, t1 + 0.12f, 0.88f);

    bool auxEnsured = false;

    for (const CandidateBranch& cand : candidates)
    {
        const TubeInfo& branch = tubes[cand.tubeIndex];
        const uint32_t k = cand.clearRing;
        const uint32_t iCenter = std::clamp(
            static_cast<uint32_t>(std::lround(static_cast<double>(cand.attach.ringS) - 0.5)),
            1u, trunk.rings - 2u);

        // Find the trunk quad column facing the branch exit vector.
        uint32_t jCenter = 0;
        float bestFace = -std::numeric_limits<float>::max();
        for (uint32_t j = 0; j < trunk.segs; ++j)
        {
            const Vec3 p0 = LoadPos(wood, trunk.Vert(iCenter, j));
            const Vec3 p1 = LoadPos(wood, trunk.Vert(iCenter, j + 1u));
            const Vec3 p2 = LoadPos(wood, trunk.Vert(iCenter + 1u, j + 1u));
            const Vec3 p3 = LoadPos(wood, trunk.Vert(iCenter + 1u, j));
            const Vec3 center = (p0 + p1 + p2 + p3) * 0.25f;
            const Vec3 dir = Normalize(center - trunk.centers[iCenter]);
            const float face = Dot(dir, cand.exitDir);
            if (face > bestFace)
            {
                bestFace = face;
                jCenter = j;
            }
        }

        // Estimate cutout size from branch radius and RadiusScale vs trunk cell dimensions.
        const float ringH = std::max(Length(trunk.centers[iCenter + 1u] - trunk.centers[iCenter]), 1e-3f);
        const float cellW = std::max(kTwoPi * std::max(cand.attach.radius, 1e-3f) / static_cast<float>(trunk.segs), 1e-3f);
        const float cutRadius = cand.clearRadius * 1.15f * radiusScale;
        int halfI = std::clamp(static_cast<int>(std::ceil(cutRadius / ringH)), 1, 4);
        int halfJ = std::clamp(static_cast<int>(std::ceil(cutRadius / cellW)), 1, 4);
        const int maxHalfJ = std::max(1, static_cast<int>(trunk.segs) / 2 - 1);
        halfJ = std::min(halfJ, maxHalfJ);

        bool foundCutout = false;
        uint32_t iMin = 0, iMax = 0, jStart = 0, width = 0, height = 0;
        for (int attempt = 0; attempt < 3 && !foundCutout; ++attempt)
        {
            const int candIMin = std::max(1, static_cast<int>(iCenter) - halfI);
            const int candIMax = std::min(static_cast<int>(trunk.rings) - 2, static_cast<int>(iCenter) + halfI);
            const int candW = std::min(static_cast<int>(trunk.segs) - 2, 2 * halfJ + 1);
            if (candIMax < candIMin || candW < 1)
                break;
            const int candJStart = (static_cast<int>(jCenter) - (candW / 2) + static_cast<int>(trunk.segs) * 4) %
                                   static_cast<int>(trunk.segs);

            // Verify cutout + 1-quad padding are unclaimed.
            bool overlap = false;
            const int padIMin = std::max(0, candIMin - 1);
            const int padIMax = std::min(static_cast<int>(trunk.rings) - 1, candIMax + 1);
            for (int r = padIMin; r <= padIMax && !overlap; ++r)
            {
                for (int off = -1; off <= candW && !overlap; ++off)
                {
                    const uint32_t col = static_cast<uint32_t>(
                        (candJStart + off + static_cast<int>(trunk.segs) * 4) % static_cast<int>(trunk.segs));
                    if (claimedTrunkQuads[static_cast<size_t>(r) * trunk.segs + col])
                        overlap = true;
                }
            }
            if (!overlap)
            {
                foundCutout = true;
                iMin = static_cast<uint32_t>(candIMin);
                iMax = static_cast<uint32_t>(candIMax);
                jStart = static_cast<uint32_t>(candJStart);
                width = static_cast<uint32_t>(candW);
                height = static_cast<uint32_t>(candIMax - candIMin + 1);
                break;
            }
            if (halfI == 1 && halfJ == 1)
                break;
            halfI = std::max(1, halfI - 1);
            halfJ = std::max(1, halfJ - 1);
        }

        if (!foundCutout)
        {
            ++stats.SkippedBranches;
            continue;
        }

        // Extract exact ordered boundary edges around the trunk cutout rectangle.
        std::vector<RimEdge> rim;
        rim.reserve(2u * (width + height));
        // Bottom edge (i = iMin, +j)
        for (uint32_t off = 0; off < width; ++off)
        {
            const uint32_t j = (jStart + off) % trunk.segs;
            rim.push_back({trunk.Vert(iMin, j), trunk.Vert(iMin, j + 1u)});
        }
        // Right edge (j = jStart + width - 1, +i)
        {
            const uint32_t j = (jStart + width - 1u) % trunk.segs;
            for (uint32_t r = iMin; r <= iMax; ++r)
                rim.push_back({trunk.Vert(r, j + 1u), trunk.Vert(r + 1u, j + 1u)});
        }
        // Top edge (i = iMax + 1, -j)
        for (int off = static_cast<int>(width) - 1; off >= 0; --off)
        {
            const uint32_t j = (jStart + static_cast<uint32_t>(off)) % trunk.segs;
            rim.push_back({trunk.Vert(iMax + 1u, j + 1u), trunk.Vert(iMax + 1u, j)});
        }
        // Left edge (j = jStart, -i)
        for (int r = static_cast<int>(iMax); r >= static_cast<int>(iMin); --r)
        {
            rim.push_back({trunk.Vert(static_cast<uint32_t>(r) + 1u, jStart),
                           trunk.Vert(static_cast<uint32_t>(r), jStart)});
        }

        const uint32_t M = static_cast<uint32_t>(rim.size());
        const uint32_t K = branch.segs;
        if (M < 4u || K < 4u)
        {
            ++stats.SkippedBranches;
            continue;
        }

        // Branch ring frame anchored at branch vertex 0 so branch angles run from 0 -> 1.
        const Vec3 branchCenter = branch.centers[k];
        const Vec3 branchTangent = Normalize(branch.tangents[k], cand.exitDir);
        const Vec3 bRefDir = Normalize(LoadPos(wood, branch.Vert(k, 0)) - branchCenter, {1.0f, 0.0f, 0.0f});
        const Frame3 bFrame = BuildFrame(branchTangent, bRefDir);

        // Build strictly monotonic normalized angles for branch ring k (j = 0 .. K).
        std::vector<uint32_t> branchVert(K + 1u);
        std::vector<float> branchPhi(K + 1u, 0.0f);
        for (uint32_t j = 0; j <= K; ++j)
            branchVert[j] = branch.Vert(k, j);

        // Determine branch azimuth direction (ascending vs descending in bFrame).
        float branchSignedSpan = 0.0f;
        for (uint32_t j = 0; j < K; ++j)
        {
            const float a0 = (j == 0u) ? 0.0f : Angle01(LoadPos(wood, branchVert[j]), branchCenter, bFrame);
            const float a1 = (j + 1u == K) ? 0.0f : Angle01(LoadPos(wood, branchVert[j + 1u]), branchCenter, bFrame);
            float d = a1 - a0;
            if (d > 0.5f)
                d -= 1.0f;
            if (d < -0.5f)
                d += 1.0f;
            branchSignedSpan += d;
        }
        // Flip frame.b if branch ring walks clockwise, so branchPhi always ascends 0 -> 1.
        Frame3 workFrame = bFrame;
        if (branchSignedSpan < 0.0f)
            workFrame.b = bFrame.b * -1.0f;

        bool branchMonotonic = true;
        branchPhi[0] = 0.0f;
        for (uint32_t j = 1; j < K; ++j)
        {
            const float a = Angle01(LoadPos(wood, branchVert[j]), branchCenter, workFrame);
            if (a <= branchPhi[j - 1u] + 1e-4f)
            {
                branchMonotonic = false;
                break;
            }
            branchPhi[j] = a;
        }
        branchPhi[K] = 1.0f;
        if (!branchMonotonic)
        {
            ++stats.SkippedBranches;
            continue;
        }

        // Orient rim loop to match ascending azimuth in workFrame.
        float rimSignedSpan = 0.0f;
        for (uint32_t e = 0; e < M; ++e)
        {
            const float a0 = Angle01(LoadPos(wood, rim[e].startVert), branchCenter, workFrame);
            const float a1 = Angle01(LoadPos(wood, rim[e].endVert), branchCenter, workFrame);
            float d = a1 - a0;
            if (d > 0.5f)
                d -= 1.0f;
            if (d < -0.5f)
                d += 1.0f;
            rimSignedSpan += d;
        }
        if (rimSignedSpan < 0.0f)
        {
            std::reverse(rim.begin(), rim.end());
            for (RimEdge& edge : rim)
                std::swap(edge.startVert, edge.endVert);
        }

        // Rotate rim so edge 0 has the smallest angle in [0, 1).
        uint32_t minIdx = 0;
        float minPhi = 2.0f;
        for (uint32_t e = 0; e < M; ++e)
        {
            const float a = Angle01(LoadPos(wood, rim[e].startVert), branchCenter, workFrame);
            if (a < minPhi)
            {
                minPhi = a;
                minIdx = e;
            }
        }
        if (minIdx != 0u)
            std::rotate(rim.begin(), rim.begin() + static_cast<ptrdiff_t>(minIdx), rim.end());

        std::vector<float> rimPhi(M + 1u, 0.0f);
        bool rimMonotonic = true;
        for (uint32_t e = 0; e < M; ++e)
        {
            const float a = Angle01(LoadPos(wood, rim[e].startVert), branchCenter, workFrame);
            if (e > 0u && a <= rimPhi[e - 1u] + 1e-4f)
            {
                rimMonotonic = false;
                break;
            }
            rimPhi[e] = a;
        }
        rimPhi[M] = rimPhi[0] + 1.0f;
        if (!rimMonotonic)
        {
            ++stats.SkippedBranches;
            continue;
        }

        // Estimate branch UV v-rate across a short window beyond ring k to avoid single-ring noise.
        const float vK = LoadUv0(wood, branchVert[0]).y;
        const uint32_t bSampleR = std::min(k + 2u, branch.rings);
        float bSegLen = 0.0f;
        for (uint32_t r = k; r < bSampleR; ++r)
            bSegLen += Length(branch.centers[r + 1u] - branch.centers[r]);
        bSegLen = std::max(bSegLen, 1e-3f);
        const float vBranchStep = LoadUv0(wood, branch.Vert(bSampleR, 0)).y - vK;
        const float vRate = std::clamp(std::fabs(vBranchStep) / bSegLen, 0.05f, 16.0f);
        const float vSignBranch = (vBranchStep >= 0.0f) ? 1.0f : -1.0f;

        // Compute branch U range at ring k (supports non-[0,1] tiled U if present).
        const float branchU0 = LoadUv0(wood, branchVert[0]).x;
        const float branchUSpan = LoadUv0(wood, branchVert[K]).x - branchU0;
        const bool branchUValid = std::fabs(branchUSpan) > 0.25f && std::fabs(branchUSpan) < 64.0f;
        const float u0Base = branchUValid ? branchU0 : 0.0f;
        const float uSpanUse = branchUValid ? branchUSpan : 1.0f;

        // Interpolate target point on branch ring k for any phi in [0, 1].
        auto sampleBranchTarget = [&](float phi, Vec3& outPos, float& outV, std::array<float, 4>& outCol) {
            const float p = Wrap01(phi);
            uint32_t seg = 0;
            while (seg + 1u < K && branchPhi[seg + 1u] <= p)
                ++seg;
            const float denom = std::max(branchPhi[seg + 1u] - branchPhi[seg], 1e-5f);
            const float w = std::clamp((p - branchPhi[seg]) / denom, 0.0f, 1.0f);
            const Vec3 pa = LoadPos(wood, branchVert[seg]);
            const Vec3 pb = LoadPos(wood, branchVert[seg + 1u]);
            outPos = pa * (1.0f - w) + pb * w;
            const float va = LoadUv0(wood, branchVert[seg]).y;
            const float vb = LoadUv0(wood, branchVert[seg + 1u]).y;
            outV = va * (1.0f - w) + vb * w;
            const auto ca = LoadColor0(wood, branchVert[seg], options.PreserveVertexColors);
            const auto cb = LoadColor0(wood, branchVert[seg + 1u], options.PreserveVertexColors);
            outCol = LerpColor4(ca, cb, w);
        };

        // Compute Hermite ring 1 & ring 2 positions and check finiteness.
        std::vector<Vec3> p0(M);
        std::vector<Vec3> n0(M);
        std::vector<Vec3> p1(M);
        std::vector<Vec3> p2(M);
        std::vector<float> branchVTarget(M);
        std::vector<float> arc2(M);
        std::vector<float> arcEnd(M);
        std::vector<std::array<float, 4>> rimCol(M);
        std::vector<std::array<float, 4>> branchColTarget(M);

        bool allFinite = true;
        for (uint32_t e = 0; e < M; ++e)
        {
            p0[e] = LoadPos(wood, rim[e].startVert);
            n0[e] = Normalize(LoadNormal(wood, rim[e].startVert), Normalize(p0[e] - cand.attach.point));
            rimCol[e] = LoadColor0(wood, rim[e].startVert, options.PreserveVertexColors);
            Vec3 pTarget{};
            float vTgt = vK;
            std::array<float, 4> cTgt{};
            sampleBranchTarget(rimPhi[e], pTarget, vTgt, cTgt);
            branchVTarget[e] = vTgt;
            branchColTarget[e] = cTgt;

            const Vec3 diff = pTarget - p0[e];
            const float chord = Length(diff);
            if (chord <= 1e-4f || !std::isfinite(chord))
            {
                allFinite = false;
                break;
            }
            Vec3 tanStart = diff - n0[e] * Dot(diff, n0[e]);
            if (LengthSq(tanStart) <= 1e-6f)
                tanStart = diff;
            const float tanLen = chord * std::clamp(0.45f * (0.85f + 0.15f * radiusScale), 0.30f, 0.60f);
            const Vec3 m0 = Normalize(tanStart) * tanLen;
            const Vec3 m1 = branchTangent * tanLen;
            p1[e] = CubicHermite(p0[e], m0, pTarget, m1, t1);
            p2[e] = CubicHermite(p0[e], m0, pTarget, m1, t2);
            if (!IsFinite(p1[e]) || !IsFinite(p2[e]))
            {
                allFinite = false;
                break;
            }
            arc2[e] = Length(p2[e] - p1[e]);
            arcEnd[e] = Length(pTarget - p2[e]);
        }
        if (!allFinite)
        {
            ++stats.SkippedBranches;
            continue;
        }

        // Verify ring 2 stays strictly monotonic in workFrame so Strip 3 never crosses.
        std::vector<float> r2Phi(M + 1u, 0.0f);
        uint32_t r2MinIdx = 0;
        float r2MinPhi = 2.0f;
        for (uint32_t e = 0; e < M; ++e)
        {
            const float a = Angle01(p2[e], branchCenter, workFrame);
            if (a < r2MinPhi)
            {
                r2MinPhi = a;
                r2MinIdx = e;
            }
        }
        if (r2MinIdx != 0u)
        {
            std::rotate(rim.begin(), rim.begin() + static_cast<ptrdiff_t>(r2MinIdx), rim.end());
            std::rotate(p0.begin(), p0.begin() + static_cast<ptrdiff_t>(r2MinIdx), p0.end());
            std::rotate(n0.begin(), n0.begin() + static_cast<ptrdiff_t>(r2MinIdx), n0.end());
            std::rotate(p1.begin(), p1.begin() + static_cast<ptrdiff_t>(r2MinIdx), p1.end());
            std::rotate(p2.begin(), p2.begin() + static_cast<ptrdiff_t>(r2MinIdx), p2.end());
            std::rotate(branchVTarget.begin(), branchVTarget.begin() + static_cast<ptrdiff_t>(r2MinIdx),
                        branchVTarget.end());
            std::rotate(arc2.begin(), arc2.begin() + static_cast<ptrdiff_t>(r2MinIdx), arc2.end());
            std::rotate(arcEnd.begin(), arcEnd.begin() + static_cast<ptrdiff_t>(r2MinIdx), arcEnd.end());
            std::rotate(rimCol.begin(), rimCol.begin() + static_cast<ptrdiff_t>(r2MinIdx), rimCol.end());
            std::rotate(branchColTarget.begin(), branchColTarget.begin() + static_cast<ptrdiff_t>(r2MinIdx),
                        branchColTarget.end());
        }
        bool r2Monotonic = true;
        for (uint32_t e = 0; e < M; ++e)
        {
            const float a = Angle01(p2[e], branchCenter, workFrame);
            if (e > 0u && a <= r2Phi[e - 1u] + 1e-4f)
            {
                r2Monotonic = false;
                break;
            }
            r2Phi[e] = a;
        }
        r2Phi[M] = r2Phi[0] + 1.0f;
        if (!r2Monotonic)
        {
            ++stats.SkippedBranches;
            continue;
        }

        // Use piecewise meridian arc length so UV V spacing matches actual 3D strip geometry.
        auto makeBranchUv = [&](float phi, uint32_t ringIdx, uint32_t e) -> Vec2 {
            const float u = u0Base + uSpanUse * phi;
            const float distToBranch = (ringIdx == 1u) ? (arcEnd[e] + arc2[e]) : arcEnd[e];
            const float v = branchVTarget[e] - vSignBranch * vRate * distToBranch;
            return {u, v};
        };

        // Ensure UV1 and Color0 exist on the mesh before appending collar vertices.
        if (!auxEnsured)
        {
            EnsureAuxChannels(wood, options.PreserveVertexColors);
            auxEnsured = true;
        }

        auto makeCollarColor = [&](uint32_t e, float t, float packedJointWeight) -> std::array<float, 4> {
            if (options.PreserveVertexColors)
            {
                std::array<float, 4> col = LerpColor4(rimCol[e], branchColTarget[e], t);
                // Pack inverse joint weight in alpha so opaque vertex-colored wood still blends UV1.
                col[3] = 1.0f - std::clamp(packedJointWeight, 0.0f, 1.0f);
                return col;
            }
            return {packedJointWeight, 0.0f, 0.0f, 1.0f};
        };

        // Reserve trunk quads now that this branch is guaranteed to weld.
        for (uint32_t r = iMin; r <= iMax; ++r)
        {
            for (uint32_t off = 0; off < width; ++off)
            {
                const uint32_t col = (jStart + off) % trunk.segs;
                claimedTrunkQuads[static_cast<size_t>(r) * trunk.segs + col] = 1u;
                const uint32_t triIdx = trunk.QuadTriOffset(r, col) / 3u;
                removeQuadTriStarts[triIdx] = 1u;
                removeQuadTriStarts[triIdx + 1u] = 1u;
                ++stats.RemovedQuads;
            }
        }
        // Remove proximal branch quads 0 .. k-1.
        for (uint32_t r = 0; r < k; ++r)
        {
            for (uint32_t j = 0; j < branch.segs; ++j)
            {
                const uint32_t triIdx = branch.QuadTriOffset(r, j) / 3u;
                removeQuadTriStarts[triIdx] = 1u;
                removeQuadTriStarts[triIdx + 1u] = 1u;
                ++stats.RemovedQuads;
            }
        }

        const Vec3 collarAxisVec = branchCenter - cand.attach.point;
        const float collarAxisLenSq = LengthSq(collarAxisVec);
        auto collarOutDir = [&](const Vec3& center) -> Vec3 {
            const float u = (collarAxisLenSq > 1e-8f)
                ? std::clamp(Dot(center - cand.attach.point, collarAxisVec) / collarAxisLenSq, 0.0f, 1.0f)
                : 0.5f;
            return center - (cand.attach.point + collarAxisVec * u);
        };
        const Vec3 collarMid = (cand.attach.point + branchCenter) * 0.5f;
        const size_t vertsBefore = wood.Vertices.size();
        const size_t trisBefore = collarIndices.size() / 3u;

        // Track quantized 3D positions belonging to this collar for smooth normal unification.
        for (uint32_t e = 0; e < M; ++e)
        {
            collarPosKeys.insert(MakePosKey(p0[e]));
            collarPosKeys.insert(MakePosKey(p1[e]));
            collarPosKeys.insert(MakePosKey(p2[e]));
        }
        for (uint32_t j = 0; j < K; ++j)
            collarPosKeys.insert(MakePosKey(LoadPos(wood, branchVert[j])));

        // Build one continuous cylindrical trunk UV chart anchored around the cutout center so
        // adjacent collar vertices never disagree on tangent planes or jump across the trunk seam.
        const TrunkUvChart trunkChart = BuildTrunkUvChart(wood, trunk, iCenter, branchCenter);

        // Emit per-segment trunk-chart vertices for Strip 1 (Ring1_trunk).
        std::vector<uint32_t> r1TrunkStart(M);
        std::vector<uint32_t> r1TrunkEnd(M);
        std::vector<Vec2> r1TrunkUvRaw(M);
        std::vector<Vec2> r2TrunkUvRaw(M);

        for (uint32_t e = 0; e < M; ++e)
        {
            const Vec3 outGuess = Normalize(p1[e] - collarMid, n0[e]);
            const Vec2 uv1Start = trunkChart.EvalAnchored(p1[e], rim[e].startVert);
            r1TrunkUvRaw[e] = trunkChart.EvalRaw(p1[e]);
            r2TrunkUvRaw[e] = trunkChart.EvalRaw(p2[e]);

            r1TrunkStart[e] = AppendVertex(wood, p1[e], outGuess, uv1Start, uv1Start,
                                           makeCollarColor(e, t1, 0.0f));
        }
        for (uint32_t e = 0; e < M; ++e)
        {
            const uint32_t eNext = (e + 1u) % M;
            if (rim[e].endVert == rim[eNext].startVert)
            {
                r1TrunkEnd[e] = r1TrunkStart[eNext];
            }
            else
            {
                // Trunk UV-seam break: emit coincident twin on rim[e].endVert's UV chart.
                const Vec3 outGuess = Normalize(p1[eNext] - collarMid, n0[eNext]);
                const Vec2 uv1End = trunkChart.EvalAnchored(p1[eNext], rim[e].endVert);
                r1TrunkEnd[e] = AppendVertex(wood, p1[eNext], outGuess, uv1End, uv1End,
                                             makeCollarColor(eNext, t1, 0.0f));
            }
        }

        // Strip 1: Rim -> Ring1_trunk (2M triangles, 100% trunk bark via UV0).
        for (uint32_t e = 0; e < M; ++e)
        {
            const uint32_t u = rim[e].startVert;
            const uint32_t v = rim[e].endVert;
            const uint32_t r1u = r1TrunkStart[e];
            const uint32_t r1v = r1TrunkEnd[e];
            const Vec3 center = (LoadPos(wood, u) + LoadPos(wood, v) + LoadPos(wood, r1u) + LoadPos(wood, r1v)) * 0.25f;
            const Vec3 outDir = collarOutDir(center);
            EmitOutwardTriangle(wood, collarIndices, u, v, r1v, outDir);
            EmitOutwardTriangle(wood, collarIndices, u, r1v, r1u, outDir);
        }

        // Emit branch-chart vertices for Strip 2 & Strip 3 (Ring1_branch, Ring2, and BranchEnd twins).
        // All three rings share the single continuous trunkChart.EvalRaw() field in UV1 so UV1
        // never collapses to (0, 0) on branchVert and never jumps across trunk quad faces.
        std::vector<uint32_t> r1BranchStart(M);
        std::vector<uint32_t> r1BranchEnd(M);
        std::vector<uint32_t> r2Start(M + 1u);
        std::vector<uint32_t> r2End(M);
        std::vector<uint32_t> bEndVert(K + 1u);

        for (uint32_t e = 0; e < M; ++e)
        {
            const Vec3 out1 = Normalize(p1[e] - collarMid, n0[e]);
            const Vec3 out2 = Normalize(p2[e] - branchCenter, n0[e]);
            const Vec2 uv1B = makeBranchUv(r2Phi[e], 1u, e);
            const Vec2 uv2B = makeBranchUv(r2Phi[e], 2u, e);
            r1BranchStart[e] = AppendVertex(wood, p1[e], out1, uv1B, r1TrunkUvRaw[e], makeCollarColor(e, t1, 1.0f));
            r2Start[e] = AppendVertex(wood, p2[e], out2, uv2B, r2TrunkUvRaw[e], makeCollarColor(e, t2, 0.45f));
        }
        // Seam closing vertex for Strip 3 at unwrapped phi = r2Phi[0] + 1.0.
        {
            const Vec3 out2 = Normalize(p2[0] - branchCenter, n0[0]);
            const Vec2 uv2Close = makeBranchUv(r2Phi[M], 2u, 0u);
            r2Start[M] = AppendVertex(wood, p2[0], out2, uv2Close, r2TrunkUvRaw[0], makeCollarColor(0u, t2, 0.45f));
        }
        for (uint32_t e = 0; e < M; ++e)
        {
            const uint32_t eNext = (e + 1u) % M;
            const bool trunkSeamBreak = (rim[e].endVert != rim[eNext].startVert);
            const bool wrapClose = (e + 1u == M);
            if (!trunkSeamBreak && !wrapClose)
            {
                r1BranchEnd[e] = r1BranchStart[eNext];
                r2End[e] = r2Start[eNext];
            }
            else if (!trunkSeamBreak && wrapClose)
            {
                const Vec3 out1 = Normalize(p1[0] - collarMid, n0[0]);
                const Vec2 uv1Close = makeBranchUv(r2Phi[M], 1u, 0u);
                r1BranchEnd[e] = AppendVertex(wood, p1[0], out1, uv1Close, r1TrunkUvRaw[0], makeCollarColor(0u, t1, 1.0f));
                r2End[e] = r2Start[M];
            }
            else
            {
                const Vec3 out1 = Normalize(p1[eNext] - collarMid, n0[eNext]);
                const Vec3 out2 = Normalize(p2[eNext] - branchCenter, n0[eNext]);
                const float phiEnd = wrapClose ? r2Phi[M] : r2Phi[eNext];
                const Vec2 uv1B = makeBranchUv(phiEnd, 1u, eNext);
                const Vec2 uv2B = makeBranchUv(phiEnd, 2u, eNext);
                r1BranchEnd[e] = AppendVertex(wood, p1[eNext], out1, uv1B, r1TrunkUvRaw[eNext], makeCollarColor(eNext, t1, 1.0f));
                r2End[e] = AppendVertex(wood, p2[eNext], out2, uv2B, r2TrunkUvRaw[eNext], makeCollarColor(eNext, t2, 0.45f));
            }
        }
        // Coincident branch-ring twins carrying continuous trunk UV1 and jointWeight = 0.0 so
        // Strip 3 blends seamlessly into the branch without interpolating UV1 toward (0, 0).
        for (uint32_t j = 0; j <= K; ++j)
        {
            const uint32_t origIdx = branchVert[j];
            const Vec3 bp = LoadPos(wood, origIdx);
            const Vec3 bn = Normalize(LoadNormal(wood, origIdx), bp - branchCenter);
            const Vec2 bUv0 = LoadUv0(wood, origIdx);
            const Vec2 bUv1 = trunkChart.EvalRaw(bp);
            std::array<float, 4> bCol = options.PreserveVertexColors
                ? LoadColor0(wood, origIdx, true)
                : std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f};
            if (options.PreserveVertexColors)
                bCol[3] = 1.0f;
            bEndVert[j] = AppendVertex(wood, bp, bn, bUv0, bUv1, bCol);
        }

        // Strip 2: Ring1_branch -> Ring2 (2M triangles, blends trunk bark to branch bark).
        for (uint32_t e = 0; e < M; ++e)
        {
            const uint32_t a = r1BranchStart[e];
            const uint32_t b = r1BranchEnd[e];
            const uint32_t c = r2End[e];
            const uint32_t d = r2Start[e];
            const Vec3 center = (LoadPos(wood, a) + LoadPos(wood, b) + LoadPos(wood, c) + LoadPos(wood, d)) * 0.25f;
            const Vec3 outDir = collarOutDir(center);
            EmitOutwardTriangle(wood, collarIndices, a, b, c, outDir);
            EmitOutwardTriangle(wood, collarIndices, a, c, d, outDir);
        }

        // Strip 3: advancing-front zip from Ring2 (M segments) to BranchEnd twins (K segments).
        uint32_t i = 0;
        uint32_t j = 0;
        while (i < M || j < K)
        {
            const float nextR = (i < M) ? r2Phi[i + 1u] : std::numeric_limits<float>::infinity();
            const float nextB = (j < K) ? branchPhi[j + 1u] : std::numeric_limits<float>::infinity();
            if (nextR <= nextB)
            {
                const uint32_t v0 = r2Start[i];
                const uint32_t v1 = r2End[i];
                const uint32_t v2 = bEndVert[j];
                const Vec3 center = (LoadPos(wood, v0) + LoadPos(wood, v1) + LoadPos(wood, v2)) * (1.0f / 3.0f);
                EmitOutwardTriangle(wood, collarIndices, v0, v1, v2, collarOutDir(center));
                ++i;
            }
            else
            {
                const uint32_t v0 = r2Start[i];
                const uint32_t v1 = bEndVert[j + 1u];
                const uint32_t v2 = bEndVert[j];
                const Vec3 center = (LoadPos(wood, v0) + LoadPos(wood, v1) + LoadPos(wood, v2)) * (1.0f / 3.0f);
                EmitOutwardTriangle(wood, collarIndices, v0, v1, v2, collarOutDir(center));
                ++j;
            }
        }

        stats.AddedVertices += static_cast<uint32_t>(wood.Vertices.size() - vertsBefore);
        stats.AddedCollarTriangles += static_cast<uint32_t>(collarIndices.size() / 3u - trisBefore);
        ++stats.WeldedBranches;
    }

    if (stats.WeldedBranches == 0u)
        return stats;

    // Rebuild index buffer keeping non-removed original triangles followed by all collar triangles.
    std::vector<uint32_t> newIndices;
    newIndices.reserve(wood.Indices.size() + collarIndices.size());
    const size_t origTriCount = wood.Indices.size() / 3u;
    for (size_t t = 0; t < origTriCount; ++t)
    {
        if (removeQuadTriStarts[t])
            continue;
        newIndices.push_back(wood.Indices[t * 3u + 0u]);
        newIndices.push_back(wood.Indices[t * 3u + 1u]);
        newIndices.push_back(wood.Indices[t * 3u + 2u]);
    }
    newIndices.insert(newIndices.end(), collarIndices.begin(), collarIndices.end());
    wood.Indices = std::move(newIndices);

    // Unify smooth area-weighted normals across all vertices sharing a quantized 3D position
    // touched by any welded collar (rim, transition rings, seam twins, branch ring k).
    std::unordered_map<PosKey, Vec3, PosKeyHash> accumNormals;
    accumNormals.reserve(collarPosKeys.size() * 2u);
    const size_t finalTriCount = wood.Indices.size() / 3u;
    for (size_t t = 0; t < finalTriCount; ++t)
    {
        const uint32_t i0 = wood.Indices[t * 3u + 0u];
        const uint32_t i1 = wood.Indices[t * 3u + 1u];
        const uint32_t i2 = wood.Indices[t * 3u + 2u];
        const Vec3 p0 = LoadPos(wood, i0);
        const Vec3 p1 = LoadPos(wood, i1);
        const Vec3 p2 = LoadPos(wood, i2);
        const PosKey k0 = MakePosKey(p0);
        const PosKey k1 = MakePosKey(p1);
        const PosKey k2 = MakePosKey(p2);
        const bool m0 = collarPosKeys.contains(k0);
        const bool m1 = collarPosKeys.contains(k1);
        const bool m2 = collarPosKeys.contains(k2);
        if (!m0 && !m1 && !m2)
            continue;
        const Vec3 areaNormal = Cross(p1 - p0, p2 - p0);
        if (!IsFinite(areaNormal) || LengthSq(areaNormal) <= 1e-12f)
            continue;
        if (m0)
            accumNormals[k0] += areaNormal;
        if (m1)
            accumNormals[k1] += areaNormal;
        if (m2)
            accumNormals[k2] += areaNormal;
    }

    for (size_t vi = 0; vi < wood.Vertices.size(); ++vi)
    {
        const PosKey key = MakePosKey(LoadPos(wood, static_cast<uint32_t>(vi)));
        const auto it = accumNormals.find(key);
        if (it == accumNormals.end())
            continue;
        const Vec3 n = Normalize(it->second, LoadNormal(wood, static_cast<uint32_t>(vi)));
        wood.Vertices[vi].Normal[0] = n.x;
        wood.Vertices[vi].Normal[1] = n.y;
        wood.Vertices[vi].Normal[2] = n.z;
    }

    // Recompute tangents for all newly welded vertices (and force-regenerate whole mesh cleanly
    // so collar seam twins get matching tangent bases).
    if (wood.Vertices.size() >= initialVertCount && wood.Indices.size() >= 3u)
        GenerateMeshTangents(wood, true);
    UpdateMeshBounds(wood);
    return stats;
}

} // namespace GameEngine::ProcThreeTree
