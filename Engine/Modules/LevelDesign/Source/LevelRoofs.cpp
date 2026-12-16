// Parametric roof generator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/LevelRoofs.h"

#include "Mathematics/Triangulation.h"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::LevelDesign
{
namespace
{

void AddPoly(PolyMesh& m, std::initializer_list<uint32> idx, uint32 mat)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(m.Corners.size());
    f.CornerCount = static_cast<uint32>(idx.size());
    f.MaterialSlot = mat;
    f.Uv.Mode = UvMode::World;
    m.Corners.insert(m.Corners.end(), idx.begin(), idx.end());
    m.Faces.push_back(f);
}

void AddTriOriented(PolyMesh& m,
                    uint32 i0,
                    uint32 i1,
                    uint32 i2,
                    const Mathematics::Vector3& desiredNormalDir,
                    uint32 mat)
{
    // Match Newell normal direction in PolyMesh::ComputeFaceNormal.
    const Mathematics::Vector3& a = m.Positions[i0];
    const Mathematics::Vector3& b = m.Positions[i1];
    const Mathematics::Vector3& c = m.Positions[i2];
    const Mathematics::Vector3 rawNormal = Mathematics::Vector3::Cross(b - a, c - a);
    // Newell in PolyMesh uses (a.z - b.z)*(a.x + b.x) for Y which is opposite of Cross(b-a, c-a); check both via PolyMesh.
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(m.Corners.size());
    f.CornerCount = 3u;
    f.MaterialSlot = mat;
    f.Uv.Mode = UvMode::World;
    m.Corners.push_back(i0);
    m.Corners.push_back(i1);
    m.Corners.push_back(i2);
    m.Faces.push_back(f);

    const Mathematics::Vector3 fn = m.ComputeFaceNormal(static_cast<uint32>(m.Faces.size() - 1));
    if (Mathematics::Vector3::Dot(fn, desiredNormalDir) < 0.0f)
    {
        std::swap(m.Corners[f.FirstCorner + 1u], m.Corners[f.FirstCorner + 2u]);
    }
    (void)rawNormal;
}

float64 SignedAreaXZ(std::span<const Mathematics::Vector2> ring)
{
    float64 area = 0.0;
    for (size_t i = 0; i < ring.size(); ++i)
    {
        const Mathematics::Vector2& a = ring[i];
        const Mathematics::Vector2& b = ring[(i + 1) % ring.size()];
        area += static_cast<float64>(a.x) * static_cast<float64>(b.y) -
                static_cast<float64>(b.x) * static_cast<float64>(a.y);
    }
    return 0.5 * area;
}

constexpr double kClipperScale = 1000.0;

Clipper2Lib::Path64 ToClipperPath(std::span<const Mathematics::Vector2> poly)
{
    Clipper2Lib::Path64 path;
    path.reserve(poly.size());
    for (const auto& p : poly)
    {
        path.emplace_back(std::llround(static_cast<double>(p.x) * kClipperScale),
                          std::llround(static_cast<double>(p.y) * kClipperScale));
    }
    if (Clipper2Lib::Area(path) < 0.0)
    {
        std::reverse(path.begin(), path.end());
    }
    return path;
}

std::vector<Mathematics::Vector2> FromClipperPath(const Clipper2Lib::Path64& path)
{
    std::vector<Mathematics::Vector2> out;
    out.reserve(path.size());
    for (const auto& pt : path)
    {
        out.emplace_back(static_cast<float32>(static_cast<double>(pt.x) / kClipperScale),
                         static_cast<float32>(static_cast<double>(pt.y) / kClipperScale));
    }
    if (SignedAreaXZ(out) < 0.0)
    {
        std::reverse(out.begin(), out.end());
    }
    return out;
}

std::vector<uint32> AppendRingVertices(PolyMesh& m, std::span<const Mathematics::Vector2> ring, float32 y)
{
    std::vector<uint32> indices;
    indices.reserve(ring.size());
    for (const auto& p : ring)
    {
        indices.push_back(static_cast<uint32>(m.Positions.size()));
        m.Positions.emplace_back(p.x, y, p.y);
    }
    return indices;
}

void StitchRings(PolyMesh& m,
                 std::span<const Mathematics::Vector2> outerPts,
                 std::span<const uint32> outerIdx,
                 std::span<const Mathematics::Vector2> innerPts,
                 std::span<const uint32> innerIdx,
                 uint32 mat)
{
    const size_t nOut = outerPts.size();
    const size_t nIn = innerPts.size();
    if (nOut < 3 || nIn < 3)
    {
        return;
    }

    // Align start pair by closest Euclidean proximity in XZ.
    size_t bestIn = 0;
    float32 bestDistSq = std::numeric_limits<float32>::max();
    for (size_t j = 0; j < nIn; ++j)
    {
        const float32 dx = innerPts[j].x - outerPts[0].x;
        const float32 dz = innerPts[j].y - outerPts[0].y;
        const float32 dSq = dx * dx + dz * dz;
        if (dSq < bestDistSq)
        {
            bestDistSq = dSq;
            bestIn = j;
        }
    }

    size_t o = 0;
    size_t i = 0;
    while (o < nOut || i < nIn)
    {
        const uint32 oCur = outerIdx[o % nOut];
        const uint32 iCur = innerIdx[(bestIn + i) % nIn];
        const float64 fracOut = static_cast<float64>(o + 1) / static_cast<float64>(nOut);
        const float64 fracIn = static_cast<float64>(i + 1) / static_cast<float64>(nIn);

        if (o < nOut && (i >= nIn || fracOut <= fracIn))
        {
            const uint32 oNext = outerIdx[(o + 1) % nOut];
            AddTriOriented(m, oCur, oNext, iCur, {0.0f, 1.0f, 0.0f}, mat);
            ++o;
        }
        else
        {
            const uint32 iNext = innerIdx[(bestIn + i + 1) % nIn];
            AddTriOriented(m, oCur, iNext, iCur, {0.0f, 1.0f, 0.0f}, mat);
            ++i;
        }
    }
}

void CapRidgeOrApex(PolyMesh& m,
                    std::span<const Mathematics::Vector2> ringPts,
                    std::span<const uint32> ringIdx,
                    float32 yRing,
                    float32 yApex,
                    uint32 mat)
{
    if (ringPts.size() < 3)
    {
        return;
    }

    Mathematics::Vector2 center{0.0f, 0.0f};
    for (const auto& p : ringPts)
    {
        center = center + p;
    }
    center = center * (1.0f / static_cast<float32>(ringPts.size()));

    const float32 apexY = std::max(yApex, yRing + 0.02f);
    const uint32 apexIdx = static_cast<uint32>(m.Positions.size());
    m.Positions.emplace_back(center.x, apexY, center.y);

    for (size_t i = 0; i < ringIdx.size(); ++i)
    {
        const uint32 a = ringIdx[i];
        const uint32 b = ringIdx[(i + 1) % ringIdx.size()];
        AddTriOriented(m, a, b, apexIdx, {0.0f, 1.0f, 0.0f}, mat);
    }
}

} // namespace

PolyMesh BuildRoofMesh(const LevelRoofDesc& roof)
{
    PolyMesh m;
    const float32 hw = std::max(0.1f, roof.Width * 0.5f + roof.Overhang);
    const float32 hd = std::max(0.1f, roof.Depth * 0.5f + roof.Overhang);
    const float32 h = std::max(0.05f, roof.Height);
    const float32 t = std::max(0.05f, roof.Thickness);
    const uint32 mat = roof.MaterialSlot;

    if (roof.Style == RoofStyle::Flat)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, t, -hd}, {-hw, t, -hd},
            {-hw, 0.0f, hd},  {hw, 0.0f, hd},  {hw, t, hd},  {-hw, t, hd},
        };
        AddPoly(m, {0, 3, 2, 1}, mat);
        AddPoly(m, {4, 5, 6, 7}, mat);
        AddPoly(m, {0, 1, 5, 4}, mat);
        AddPoly(m, {3, 7, 6, 2}, mat);
        AddPoly(m, {0, 4, 7, 3}, mat);
        AddPoly(m, {1, 2, 6, 5}, mat);
        return m;
    }

    if (roof.Style == RoofStyle::Shed)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, h, hd},     {-hw, h, hd},
            {-hw, -t, -hd},   {hw, -t, -hd},   {hw, h - t, hd}, {-hw, h - t, hd},
        };
        AddPoly(m, {0, 3, 2, 1}, mat); // sloped top
        AddPoly(m, {4, 5, 6, 7}, mat); // bottom
        AddPoly(m, {4, 0, 1, 5}, mat); // low fascia
        AddPoly(m, {2, 3, 7, 6}, mat); // high fascia
        AddPoly(m, {4, 7, 3, 0}, mat); // left
        AddPoly(m, {1, 2, 6, 5}, mat); // right
        return m;
    }

    if (roof.Style == RoofStyle::Pyramid)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, 0.0f, hd}, {-hw, 0.0f, hd},
            {0.0f, h, 0.0f},
        };
        AddPoly(m, {0, 1, 2, 3}, mat); // base
        AddPoly(m, {0, 4, 1}, mat);
        AddPoly(m, {1, 4, 2}, mat);
        AddPoly(m, {2, 4, 3}, mat);
        AddPoly(m, {3, 4, 0}, mat);
        return m;
    }

    if (roof.Style == RoofStyle::Gable)
    {
        m.Positions = {
            {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, 0.0f, hd}, {-hw, 0.0f, hd}, // 0..3 base
            {0.0f, h, -hd},   {0.0f, h, hd},                                     // 4..5 ridge
        };
        AddPoly(m, {0, 1, 2, 3}, mat);
        AddPoly(m, {0, 4, 5, 3}, mat); // left slope
        AddPoly(m, {1, 2, 5, 4}, mat); // right slope
        AddPoly(m, {0, 1, 4}, mat);    // front gable
        AddPoly(m, {3, 5, 2}, mat);    // back gable
        return m;
    }

    // Hip roof: ridge inset along Z by min(hw, hd) * 0.7
    const float32 ridgeHalfD = std::max(0.1f, hd - std::min(hw, hd) * 0.7f);
    m.Positions = {
        {-hw, 0.0f, -hd}, {hw, 0.0f, -hd}, {hw, 0.0f, hd}, {-hw, 0.0f, hd},
        {0.0f, h, -ridgeHalfD}, {0.0f, h, ridgeHalfD},
    };
    AddPoly(m, {0, 1, 2, 3}, mat);
    AddPoly(m, {0, 4, 5, 3}, mat);
    AddPoly(m, {1, 2, 5, 4}, mat);
    AddPoly(m, {0, 1, 4}, mat);
    AddPoly(m, {3, 5, 2}, mat);
    return m;
}

PolyMesh BuildPolygonHipRoof(std::span<const Mathematics::Vector2> footprintXZ,
                             const PolygonRoofDesc& desc)
{
    PolyMesh m;
    if (footprintXZ.size() < 3)
    {
        return m;
    }

    Clipper2Lib::Paths64 basePaths = {ToClipperPath(footprintXZ)};
    if (desc.Overhang > 1.0e-3f)
    {
        const Clipper2Lib::Paths64 expanded = Clipper2Lib::InflatePaths(
            basePaths, static_cast<double>(desc.Overhang) * kClipperScale,
            Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon, 4.0);
        if (!expanded.empty() && expanded[0].size() >= 3)
        {
            basePaths = {expanded[0]};
        }
    }

    const std::vector<Mathematics::Vector2> eavePts = FromClipperPath(basePaths[0]);
    if (eavePts.size() < 3)
    {
        return m;
    }

    const float32 height = std::max(0.1f, desc.Height);
    const uint32 ringSteps = std::clamp(desc.RingSteps, 1u, 16u);

    // Find largest non-empty inward offset via binary search.
    float32 minX = eavePts[0].x, maxX = eavePts[0].x;
    float32 minZ = eavePts[0].y, maxZ = eavePts[0].y;
    for (const auto& p : eavePts)
    {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minZ = std::min(minZ, p.y);
        maxZ = std::max(maxZ, p.y);
    }
    double lo = 0.0;
    double hi = 0.6 * static_cast<double>(std::max(maxX - minX, maxZ - minZ));
    for (int iter = 0; iter < 18; ++iter)
    {
        const double mid = 0.5 * (lo + hi);
        const Clipper2Lib::Paths64 test = Clipper2Lib::InflatePaths(
            basePaths, -mid * kClipperScale,
            Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon, 4.0);
        if (!test.empty() && test[0].size() >= 3 && std::abs(Clipper2Lib::Area(test[0])) > 1.0)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }

    const double maxInset = std::max(lo, 1.0e-3);
    std::vector<std::vector<Mathematics::Vector2>> rings;
    std::vector<float32> ringHeights;
    rings.push_back(eavePts);
    ringHeights.push_back(0.0f);

    for (uint32 step = 1; step <= ringSteps; ++step)
    {
        const double frac = (static_cast<double>(step) / static_cast<double>(ringSteps + 1u));
        const double inset = maxInset * frac * 0.96;
        const Clipper2Lib::Paths64 shrunk = Clipper2Lib::InflatePaths(
            basePaths, -inset * kClipperScale,
            Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon, 4.0);
        if (shrunk.empty() || shrunk[0].size() < 3)
        {
            break;
        }
        std::vector<Mathematics::Vector2> pts = FromClipperPath(shrunk[0]);
        if (pts.size() < 3)
        {
            break;
        }
        rings.push_back(std::move(pts));
        ringHeights.push_back(static_cast<float32>(frac) * height * 0.92f);
    }

    std::vector<std::vector<uint32>> ringIndices;
    ringIndices.reserve(rings.size());
    for (size_t r = 0; r < rings.size(); ++r)
    {
        ringIndices.push_back(AppendRingVertices(m, rings[r], ringHeights[r]));
    }

    // Bottom soffit cap via EarClip facing -Y
    {
        std::vector<uint32> polyVerts(ringIndices[0].size());
        for (size_t k = 0; k < polyVerts.size(); ++k)
        {
            polyVerts[k] = static_cast<uint32>(k);
        }
        std::vector<uint32> earTris;
        Mathematics::EarClip(rings[0], polyVerts, earTris);
        for (size_t t = 0; t + 2 < earTris.size(); t += 3)
        {
            AddTriOriented(m,
                           ringIndices[0][earTris[t]],
                           ringIndices[0][earTris[t + 1]],
                           ringIndices[0][earTris[t + 2]],
                           {0.0f, -1.0f, 0.0f},
                           desc.SoffitMaterialSlot);
        }
    }

    // Stitch consecutive slope rings and cap the top ridge/apex.
    for (size_t r = 0; r + 1 < rings.size(); ++r)
    {
        StitchRings(m, rings[r], ringIndices[r], rings[r + 1], ringIndices[r + 1], desc.MaterialSlot);
    }

    CapRidgeOrApex(m,
                   rings.back(),
                   ringIndices.back(),
                   ringHeights.back(),
                   height,
                   desc.MaterialSlot);

    return m;
}

} // namespace GameEngine::LevelDesign
