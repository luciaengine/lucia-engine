// ProBuilder-style mesh primitives & edit operators adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#include "LevelDesign/MeshOps.h"

#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::LevelDesign
{
namespace
{

constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;

void AddFace(PolyMesh& mesh, std::initializer_list<uint32> verts, uint32 mat = 0u,
             uint32 smooth = 0u, UvMode uvMode = UvMode::Local)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(mesh.Corners.size());
    f.CornerCount = static_cast<uint32>(verts.size());
    f.MaterialSlot = mat;
    f.SmoothingGroup = smooth;
    f.Uv.Mode = uvMode;
    mesh.Corners.insert(mesh.Corners.end(), verts.begin(), verts.end());
    mesh.Faces.push_back(f);
}

void AddFaceSpan(PolyMesh& mesh, std::span<const uint32> verts, uint32 mat = 0u,
                 uint32 smooth = 0u, FaceUv uv = {})
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(mesh.Corners.size());
    f.CornerCount = static_cast<uint32>(verts.size());
    f.MaterialSlot = mat;
    f.SmoothingGroup = smooth;
    f.Uv = uv;
    mesh.Corners.insert(mesh.Corners.end(), verts.begin(), verts.end());
    mesh.Faces.push_back(f);
}

void AddPrismBox(PolyMesh& mesh, const Mathematics::Vector3& minP,
                 const Mathematics::Vector3& maxP, uint32 mat = 0u)
{
    const uint32 b = static_cast<uint32>(mesh.Positions.size());
    mesh.Positions.push_back({minP.x, minP.y, minP.z}); // 0
    mesh.Positions.push_back({maxP.x, minP.y, minP.z}); // 1
    mesh.Positions.push_back({maxP.x, maxP.y, minP.z}); // 2
    mesh.Positions.push_back({minP.x, maxP.y, minP.z}); // 3
    mesh.Positions.push_back({minP.x, minP.y, maxP.z}); // 4
    mesh.Positions.push_back({maxP.x, minP.y, maxP.z}); // 5
    mesh.Positions.push_back({maxP.x, maxP.y, maxP.z}); // 6
    mesh.Positions.push_back({minP.x, maxP.y, maxP.z}); // 7

    // Outward CCW winding
    AddFace(mesh, {b + 0u, b + 3u, b + 2u, b + 1u}, mat); // -Z
    AddFace(mesh, {b + 4u, b + 5u, b + 6u, b + 7u}, mat); // +Z
    AddFace(mesh, {b + 0u, b + 1u, b + 5u, b + 4u}, mat); // -Y
    AddFace(mesh, {b + 3u, b + 7u, b + 6u, b + 2u}, mat); // +Y
    AddFace(mesh, {b + 0u, b + 4u, b + 7u, b + 3u}, mat); // -X
    AddFace(mesh, {b + 1u, b + 2u, b + 6u, b + 5u}, mat); // +X
}

FlatSet<uint32> MakeFaceSet(const PolyMesh& mesh, std::span<const uint32> faceIndices)
{
    FlatSet<uint32> set;
    for (uint32 f : faceIndices)
    {
        if (f < mesh.Faces.size())
            set.Insert(f);
    }
    return set;
}

} // namespace

PolyMesh MakeBox(const Mathematics::Vector3& size)
{
    PolyMesh m;
    const Mathematics::Vector3 h = size * 0.5f;
    AddPrismBox(m, {-h.x, -h.y, -h.z}, {h.x, h.y, h.z});
    return m;
}

PolyMesh MakePlane(float32 width, float32 depth, uint32 segsX, uint32 segsZ)
{
    PolyMesh m;
    const uint32 nx = std::max(1u, segsX);
    const uint32 nz = std::max(1u, segsZ);
    for (uint32 z = 0u; z <= nz; ++z)
    {
        const float32 tz = (static_cast<float32>(z) / static_cast<float32>(nz) - 0.5f) * depth;
        for (uint32 x = 0u; x <= nx; ++x)
        {
            const float32 tx = (static_cast<float32>(x) / static_cast<float32>(nx) - 0.5f) * width;
            m.Positions.push_back({tx, 0.0f, tz});
        }
    }
    const uint32 stride = nx + 1u;
    for (uint32 z = 0u; z < nz; ++z)
    {
        for (uint32 x = 0u; x < nx; ++x)
        {
            const uint32 v0 = z * stride + x;
            const uint32 v1 = v0 + 1u;
            const uint32 v2 = v0 + stride + 1u;
            const uint32 v3 = v0 + stride;
            AddFace(m, {v0, v3, v2, v1});
        }
    }
    return m;
}

PolyMesh MakeCylinder(float32 radius, float32 height, uint32 segments)
{
    PolyMesh m;
    const uint32 n = std::max(3u, segments);
    const float32 hy = height * 0.5f;
    for (uint32 i = 0u; i < n; ++i)
    {
        const float32 a = kTwoPi * static_cast<float32>(i) / static_cast<float32>(n);
        m.Positions.push_back({radius * std::cos(a), -hy, radius * std::sin(a)});
    }
    for (uint32 i = 0u; i < n; ++i)
    {
        const float32 a = kTwoPi * static_cast<float32>(i) / static_cast<float32>(n);
        m.Positions.push_back({radius * std::cos(a), hy, radius * std::sin(a)});
    }
    std::vector<uint32> bottom(n);
    std::vector<uint32> top(n);
    for (uint32 i = 0u; i < n; ++i)
    {
        const uint32 next = (i + 1u) % n;
        AddFace(m, {i, n + i, n + next, next}, 0u, 1u);
        bottom[i] = i;
        top[i] = n + (n - 1u - i);
    }
    AddFaceSpan(m, bottom, 0u, 0u);
    AddFaceSpan(m, top, 0u, 0u);
    return m;
}

PolyMesh MakeCone(float32 radius, float32 height, uint32 segments)
{
    PolyMesh m;
    const uint32 n = std::max(3u, segments);
    const float32 hy = height * 0.5f;
    for (uint32 i = 0u; i < n; ++i)
    {
        const float32 a = kTwoPi * static_cast<float32>(i) / static_cast<float32>(n);
        m.Positions.push_back({radius * std::cos(a), -hy, radius * std::sin(a)});
    }
    const uint32 apex = static_cast<uint32>(m.Positions.size());
    m.Positions.push_back({0.0f, hy, 0.0f});
    std::vector<uint32> bottom(n);
    for (uint32 i = 0u; i < n; ++i)
    {
        const uint32 next = (i + 1u) % n;
        AddFace(m, {i, apex, next}, 0u, 1u);
        bottom[i] = i;
    }
    AddFaceSpan(m, bottom, 0u, 0u);
    return m;
}

PolyMesh MakeSphere(float32 radius, uint32 rings, uint32 sectors)
{
    PolyMesh m;
    const uint32 rCount = std::max(3u, rings);
    const uint32 sCount = std::max(4u, sectors);
    m.Positions.push_back({0.0f, radius, 0.0f}); // north pole 0
    for (uint32 r = 1u; r < rCount; ++r)
    {
        const float32 phi = std::numbers::pi_v<float32> * static_cast<float32>(r) /
                            static_cast<float32>(rCount);
        const float32 y = radius * std::cos(phi);
        const float32 sinPhi = radius * std::sin(phi);
        for (uint32 s = 0u; s < sCount; ++s)
        {
            const float32 theta = kTwoPi * static_cast<float32>(s) / static_cast<float32>(sCount);
            m.Positions.push_back({sinPhi * std::cos(theta), y, sinPhi * std::sin(theta)});
        }
    }
    const uint32 southPole = static_cast<uint32>(m.Positions.size());
    m.Positions.push_back({0.0f, -radius, 0.0f});

    for (uint32 s = 0u; s < sCount; ++s)
    {
        const uint32 next = (s + 1u) % sCount;
        AddFace(m, {0u, 1u + next, 1u + s}, 0u, 1u);
    }
    for (uint32 r = 0u; r + 2u < rCount; ++r)
    {
        const uint32 row0 = 1u + r * sCount;
        const uint32 row1 = row0 + sCount;
        for (uint32 s = 0u; s < sCount; ++s)
        {
            const uint32 next = (s + 1u) % sCount;
            AddFace(m, {row0 + s, row0 + next, row1 + next, row1 + s}, 0u, 1u);
        }
    }
    const uint32 lastRow = 1u + (rCount - 2u) * sCount;
    for (uint32 s = 0u; s < sCount; ++s)
    {
        const uint32 next = (s + 1u) % sCount;
        AddFace(m, {lastRow + s, lastRow + next, southPole}, 0u, 1u);
    }
    return m;
}

PolyMesh MakeTorus(float32 majorRadius, float32 minorRadius, uint32 majorSegs, uint32 minorSegs)
{
    PolyMesh m;
    const uint32 maj = std::max(4u, majorSegs);
    const uint32 minS = std::max(3u, minorSegs);
    for (uint32 i = 0u; i < maj; ++i)
    {
        const float32 u = kTwoPi * static_cast<float32>(i) / static_cast<float32>(maj);
        const float32 cu = std::cos(u);
        const float32 su = std::sin(u);
        for (uint32 j = 0u; j < minS; ++j)
        {
            const float32 v = kTwoPi * static_cast<float32>(j) / static_cast<float32>(minS);
            const float32 r = majorRadius + minorRadius * std::cos(v);
            m.Positions.push_back({r * cu, minorRadius * std::sin(v), r * su});
        }
    }
    for (uint32 i = 0u; i < maj; ++i)
    {
        const uint32 ni = (i + 1u) % maj;
        for (uint32 j = 0u; j < minS; ++j)
        {
            const uint32 nj = (j + 1u) % minS;
            const uint32 a = i * minS + j;
            const uint32 b = ni * minS + j;
            const uint32 c = ni * minS + nj;
            const uint32 d = i * minS + nj;
            AddFace(m, {a, d, c, b}, 0u, 1u);
        }
    }
    return m;
}

PolyMesh MakePipe(float32 outerRadius, float32 innerRadius, float32 height, uint32 segments)
{
    PolyMesh m;
    const uint32 n = std::max(3u, segments);
    const float32 hy = height * 0.5f;
    // Rings: 0..n-1 outer bottom, n..2n-1 outer top, 2n..3n-1 inner bottom, 3n..4n-1 inner top
    for (uint32 ring = 0u; ring < 4u; ++ring)
    {
        const float32 rad = (ring < 2u) ? outerRadius : innerRadius;
        const float32 y = (ring % 2u == 0u) ? -hy : hy;
        for (uint32 i = 0u; i < n; ++i)
        {
            const float32 a = kTwoPi * static_cast<float32>(i) / static_cast<float32>(n);
            m.Positions.push_back({rad * std::cos(a), y, rad * std::sin(a)});
        }
    }
    for (uint32 i = 0u; i < n; ++i)
    {
        const uint32 next = (i + 1u) % n;
        AddFace(m, {i, n + i, n + next, next}, 0u, 1u);                    // outer
        AddFace(m, {2u * n + next, 3u * n + next, 3u * n + i, 2u * n + i}, 0u, 2u); // inner
        AddFace(m, {n + i, 3u * n + i, 3u * n + next, n + next});          // top
        AddFace(m, {2u * n + i, i, next, 2u * n + next});                  // bottom
    }
    return m;
}

PolyMesh MakeArch(float32 width, float32 height, float32 depth, float32 thickness, uint32 segments)
{
    PolyMesh m;
    const uint32 n = std::max(2u, segments);
    const float32 innerR = std::max(0.05f, width * 0.5f - thickness);
    const float32 outerR = width * 0.5f;
    const float32 springY = std::max(0.0f, height - outerR);
    const float32 hz = depth * 0.5f;

    // Build curved arch segments across [0, pi].
    for (uint32 i = 0u; i < n; ++i)
    {
        const float32 a0 = std::numbers::pi_v<float32> * static_cast<float32>(i) / static_cast<float32>(n);
        const float32 a1 = std::numbers::pi_v<float32> * static_cast<float32>(i + 1u) / static_cast<float32>(n);
        const uint32 b = static_cast<uint32>(m.Positions.size());
        m.Positions.push_back({innerR * std::cos(a0), springY + innerR * std::sin(a0), -hz});
        m.Positions.push_back({outerR * std::cos(a0), springY + outerR * std::sin(a0), -hz});
        m.Positions.push_back({outerR * std::cos(a1), springY + outerR * std::sin(a1), -hz});
        m.Positions.push_back({innerR * std::cos(a1), springY + innerR * std::sin(a1), -hz});
        m.Positions.push_back({innerR * std::cos(a0), springY + innerR * std::sin(a0), hz});
        m.Positions.push_back({outerR * std::cos(a0), springY + outerR * std::sin(a0), hz});
        m.Positions.push_back({outerR * std::cos(a1), springY + outerR * std::sin(a1), hz});
        m.Positions.push_back({innerR * std::cos(a1), springY + innerR * std::sin(a1), hz});

        AddFace(m, {b + 0u, b + 1u, b + 2u, b + 3u});
        AddFace(m, {b + 4u, b + 7u, b + 6u, b + 5u});
        AddFace(m, {b + 1u, b + 5u, b + 6u, b + 2u});
        AddFace(m, {b + 0u, b + 3u, b + 7u, b + 4u});
    }
    if (springY > 0.001f)
    {
        AddPrismBox(m, {-outerR, 0.0f, -hz}, {-innerR, springY, hz});
        AddPrismBox(m, {innerR, 0.0f, -hz}, {outerR, springY, hz});
    }
    return m;
}

PolyMesh MakeStairs(float32 width, float32 height, float32 depth, uint32 steps)
{
    PolyMesh m;
    const uint32 count = std::max(1u, steps);
    const float32 stepH = height / static_cast<float32>(count);
    const float32 stepD = depth / static_cast<float32>(count);
    const float32 hx = width * 0.5f;
    for (uint32 i = 0u; i < count; ++i)
    {
        const float32 y0 = static_cast<float32>(i) * stepH;
        const float32 y1 = y0 + stepH;
        const float32 z0 = static_cast<float32>(i) * stepD;
        AddPrismBox(m, {-hx, 0.0f, z0}, {hx, y1, z0 + stepD});
    }
    return m;
}

PolyMesh MakeCurvedStairs(float32 innerRadius, float32 outerRadius, float32 height,
                          float32 angleDeg, uint32 steps)
{
    PolyMesh m;
    const uint32 count = std::max(1u, steps);
    const float32 totalRad = angleDeg * std::numbers::pi_v<float32> / 180.0f;
    const float32 stepH = height / static_cast<float32>(count);
    const float32 dA = totalRad / static_cast<float32>(count);
    for (uint32 i = 0u; i < count; ++i)
    {
        const float32 a0 = static_cast<float32>(i) * dA;
        const float32 a1 = a0 + dA;
        const float32 y1 = static_cast<float32>(i + 1u) * stepH;
        const uint32 b = static_cast<uint32>(m.Positions.size());
        m.Positions.push_back({innerRadius * std::cos(a0), 0.0f, innerRadius * std::sin(a0)});
        m.Positions.push_back({outerRadius * std::cos(a0), 0.0f, outerRadius * std::sin(a0)});
        m.Positions.push_back({outerRadius * std::cos(a1), 0.0f, outerRadius * std::sin(a1)});
        m.Positions.push_back({innerRadius * std::cos(a1), 0.0f, innerRadius * std::sin(a1)});
        m.Positions.push_back({innerRadius * std::cos(a0), y1, innerRadius * std::sin(a0)});
        m.Positions.push_back({outerRadius * std::cos(a0), y1, outerRadius * std::sin(a0)});
        m.Positions.push_back({outerRadius * std::cos(a1), y1, outerRadius * std::sin(a1)});
        m.Positions.push_back({innerRadius * std::cos(a1), y1, innerRadius * std::sin(a1)});

        AddFace(m, {b + 0u, b + 1u, b + 2u, b + 3u});
        AddFace(m, {b + 4u, b + 7u, b + 6u, b + 5u});
        AddFace(m, {b + 0u, b + 4u, b + 5u, b + 1u});
        AddFace(m, {b + 1u, b + 5u, b + 6u, b + 2u});
        AddFace(m, {b + 2u, b + 6u, b + 7u, b + 3u});
        AddFace(m, {b + 3u, b + 7u, b + 4u, b + 0u});
    }
    return m;
}

PolyMesh ExtrudeFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices, float32 distance)
{
    PolyMesh out = mesh;
    out.CornerUvs.clear();
    out.CornerUv1.clear();
    const FlatSet<uint32> selected = MakeFaceSet(mesh, faceIndices);
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        if (!selected.Contains(fi))
            continue;
        const PolyFace& f = mesh.Faces[fi];
        if (f.CornerCount < 3u || f.FirstCorner + f.CornerCount > mesh.Corners.size())
            continue;
        const Mathematics::Vector3 n = mesh.ComputeFaceNormal(fi);
        std::vector<uint32> topVerts(f.CornerCount);
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 origV = mesh.Corners[f.FirstCorner + c];
            const uint32 newV = static_cast<uint32>(out.Positions.size());
            out.Positions.push_back(mesh.Positions[origV] + n * distance);
            topVerts[c] = newV;
            out.Corners[f.FirstCorner + c] = newV;
        }
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 next = (c + 1u) % f.CornerCount;
            const uint32 b0 = mesh.Corners[f.FirstCorner + c];
            const uint32 b1 = mesh.Corners[f.FirstCorner + next];
            AddFace(out, {b0, b1, topVerts[next], topVerts[c]}, f.MaterialSlot, 0u, f.Uv.Mode);
        }
    }
    return out;
}

PolyMesh InsetFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices, float32 amount)
{
    PolyMesh out = mesh;
    out.CornerUvs.clear();
    out.CornerUv1.clear();
    const float32 t = std::clamp(amount, 0.01f, 0.95f);
    const FlatSet<uint32> selected = MakeFaceSet(mesh, faceIndices);
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        if (!selected.Contains(fi))
            continue;
        const PolyFace& f = mesh.Faces[fi];
        if (f.CornerCount < 3u || f.FirstCorner + f.CornerCount > mesh.Corners.size())
            continue;
        Mathematics::Vector3 center{};
        for (uint32 c = 0u; c < f.CornerCount; ++c)
            center = center + mesh.Positions[mesh.Corners[f.FirstCorner + c]];
        center = center / static_cast<float32>(f.CornerCount);

        std::vector<uint32> innerVerts(f.CornerCount);
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 origV = mesh.Corners[f.FirstCorner + c];
            const uint32 newV = static_cast<uint32>(out.Positions.size());
            out.Positions.push_back(mesh.Positions[origV] +
                                    (center - mesh.Positions[origV]) * t);
            innerVerts[c] = newV;
            out.Corners[f.FirstCorner + c] = newV;
        }
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 next = (c + 1u) % f.CornerCount;
            const uint32 b0 = mesh.Corners[f.FirstCorner + c];
            const uint32 b1 = mesh.Corners[f.FirstCorner + next];
            AddFace(out, {b0, b1, innerVerts[next], innerVerts[c]}, f.MaterialSlot,
                    f.SmoothingGroup, f.Uv.Mode);
        }
    }
    return out;
}

PolyMesh BevelEdges(const PolyMesh& mesh, float32 width, uint32 segments, float32 curve)
{
    if (mesh.Empty() || width <= 0.0f)
        return mesh;
    const float32 clampedCurve = std::clamp(curve, -1.0f, 1.0f);
    const uint32 segs = std::clamp(segments, 1u, 64u);
    // Chamfer each face inward by pulling corners toward face centroid, creating bevel strips.
    PolyMesh out;
    out.Materials = mesh.Materials;
    out.LayerMaterials = mesh.LayerMaterials;
    out.LayerBlend = mesh.LayerBlend;

    std::vector<std::vector<uint32>> faceInner(mesh.Faces.size());
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        if (f.CornerCount < 3u)
            continue;
        Mathematics::Vector3 center{};
        for (uint32 c = 0u; c < f.CornerCount; ++c)
            center = center + mesh.Positions[mesh.Corners[f.FirstCorner + c]];
        center = center / static_cast<float32>(f.CornerCount);

        faceInner[fi].resize(f.CornerCount);
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const Mathematics::Vector3 p = mesh.Positions[mesh.Corners[f.FirstCorner + c]];
            const Mathematics::Vector3 dir = (center - p).NormalizeOrZero();
            const float32 inset = std::min(width, (center - p).Length() * 0.45f);
            faceInner[fi][c] = static_cast<uint32>(out.Positions.size());
            out.Positions.push_back(p + dir * inset);
        }
        AddFaceSpan(out, faceInner[fi], f.MaterialSlot, f.SmoothingGroup, f.Uv);
    }

    // Connect shared edges across adjacent faces with multi-segment curved bevel bridges.
    struct EdgeRef
    {
        uint32 Face = 0;
        uint32 Corner = 0;
    };
    FlatMap<uint64, EdgeRef> halfEdges;
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 v0 = mesh.Corners[f.FirstCorner + c];
            const uint32 v1 = mesh.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)];
            const uint64 oppKey = (static_cast<uint64>(v1) << 32u) | static_cast<uint64>(v0);
            if (const EdgeRef* other = halfEdges.Find(oppKey))
            {
                const uint32 a0 = faceInner[fi][c];
                const uint32 a1 = faceInner[fi][(c + 1u) % f.CornerCount];
                const uint32 b0 = faceInner[other->Face][(other->Corner + 1u) % mesh.Faces[other->Face].CornerCount];
                const uint32 b1 = faceInner[other->Face][other->Corner];
                const Mathematics::Vector3 edgeMid0 = mesh.Positions[v0];
                const Mathematics::Vector3 edgeMid1 = mesh.Positions[v1];

                std::vector<std::pair<uint32, uint32>> ring;
                ring.emplace_back(a0, a1);
                for (uint32 s = 1u; s < segs; ++s)
                {
                    const float32 t = static_cast<float32>(s) / static_cast<float32>(segs);
                    const float32 bulge =
                        clampedCurve * std::sin(t * std::numbers::pi_v<float32>) * width * 0.35f;
                    const Mathematics::Vector3 p0 =
                        out.Positions[a0] * (1.0f - t) + out.Positions[b0] * t;
                    const Mathematics::Vector3 p1 =
                        out.Positions[a1] * (1.0f - t) + out.Positions[b1] * t;
                    const Mathematics::Vector3 d0 = (edgeMid0 - p0).NormalizeOrZero();
                    const Mathematics::Vector3 d1 = (edgeMid1 - p1).NormalizeOrZero();
                    const uint32 r0 = static_cast<uint32>(out.Positions.size());
                    out.Positions.push_back(p0 + d0 * bulge);
                    const uint32 r1 = static_cast<uint32>(out.Positions.size());
                    out.Positions.push_back(p1 + d1 * bulge);
                    ring.emplace_back(r0, r1);
                }
                ring.emplace_back(b0, b1);

                for (size_t s = 0u; s + 1u < ring.size(); ++s)
                {
                    AddFace(out, {ring[s].second, ring[s].first, ring[s + 1u].first, ring[s + 1u].second},
                            f.MaterialSlot, 1u);
                }
            }
            else
            {
                const uint64 key = (static_cast<uint64>(v0) << 32u) | static_cast<uint64>(v1);
                halfEdges.InsertOrAssign(key, EdgeRef{fi, c});
            }
        }
    }
    return out;
}

PolyMesh SubdivideFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices)
{
    PolyMesh out;
    out.Positions = mesh.Positions;
    out.Materials = mesh.Materials;
    out.LayerMaterials = mesh.LayerMaterials;
    out.LayerBlend = mesh.LayerBlend;

    const FlatSet<uint32> selected = MakeFaceSet(mesh, faceIndices);
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        if (!selected.Contains(fi) || f.CornerCount < 3u)
        {
            AddFaceSpan(out,
                        std::span<const uint32>(mesh.Corners.data() + f.FirstCorner, f.CornerCount),
                        f.MaterialSlot, f.SmoothingGroup, f.Uv);
            continue;
        }
        Mathematics::Vector3 center{};
        std::vector<uint32> mids(f.CornerCount);
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 v0 = mesh.Corners[f.FirstCorner + c];
            const uint32 v1 = mesh.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)];
            center = center + mesh.Positions[v0];
            mids[c] = static_cast<uint32>(out.Positions.size());
            out.Positions.push_back((mesh.Positions[v0] + mesh.Positions[v1]) * 0.5f);
        }
        const uint32 centerIdx = static_cast<uint32>(out.Positions.size());
        out.Positions.push_back(center / static_cast<float32>(f.CornerCount));

        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 prevMid = mids[(c + f.CornerCount - 1u) % f.CornerCount];
            const uint32 v = mesh.Corners[f.FirstCorner + c];
            AddFace(out, {prevMid, v, mids[c], centerIdx}, f.MaterialSlot, f.SmoothingGroup,
                    f.Uv.Mode);
        }
    }
    return out;
}

PolyMesh WeldVertices(const PolyMesh& mesh, float32 epsilon)
{
    PolyMesh out = mesh;
    if (mesh.Positions.empty())
        return out;

    const float32 eps = std::max(1.0e-6f, epsilon);
    const float32 epsSq = eps * eps;
    std::vector<uint32> remap(mesh.Positions.size());
    std::vector<Mathematics::Vector3> welded;
    welded.reserve(mesh.Positions.size());

    for (size_t i = 0u; i < mesh.Positions.size(); ++i)
    {
        const Mathematics::Vector3& p = mesh.Positions[i];
        uint32 found = static_cast<uint32>(welded.size());
        for (uint32 j = 0u; j < static_cast<uint32>(welded.size()); ++j)
        {
            const Mathematics::Vector3 d = welded[j] - p;
            if (d.LengthSquared() <= epsSq)
            {
                found = j;
                break;
            }
        }
        if (found == welded.size())
            welded.push_back(p);
        remap[i] = found;
    }

    out.Positions = std::move(welded);
    for (uint32& c : out.Corners)
    {
        if (c < remap.size())
            c = remap[c];
    }
    if (!mesh.VertexColors.empty() && mesh.VertexColors.size() == mesh.Positions.size())
    {
        out.VertexColors.assign(out.Positions.size(), 0xFFFFFFFFu);
        for (size_t i = 0u; i < mesh.Positions.size(); ++i)
            out.VertexColors[remap[i]] = mesh.VertexColors[i];
    }
    return out;
}

PolyMesh DeleteFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices)
{
    const FlatSet<uint32> toDelete = MakeFaceSet(mesh, faceIndices);
    PolyMesh out;
    out.Positions = mesh.Positions;
    out.Materials = mesh.Materials;
    out.VertexColors = mesh.VertexColors;
    out.LayerMaterials = mesh.LayerMaterials;
    out.LayerBlend = mesh.LayerBlend;

    const bool hasUv0 = mesh.CornerUvs.size() == mesh.Corners.size();
    const bool hasUv1 = mesh.CornerUv1.size() == mesh.Corners.size();
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        if (toDelete.Contains(fi))
            continue;
        const PolyFace& f = mesh.Faces[fi];
        PolyFace nf = f;
        nf.FirstCorner = static_cast<uint32>(out.Corners.size());
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 src = f.FirstCorner + c;
            out.Corners.push_back(mesh.Corners[src]);
            if (hasUv0)
                out.CornerUvs.push_back(mesh.CornerUvs[src]);
            if (hasUv1)
                out.CornerUv1.push_back(mesh.CornerUv1[src]);
        }
        out.Faces.push_back(nf);
    }
    return out;
}

PolyMesh FlipNormals(const PolyMesh& mesh, std::span<const uint32> faceIndices)
{
    PolyMesh out = mesh;
    const FlatSet<uint32> target = MakeFaceSet(mesh, faceIndices);
    const bool flipAll = faceIndices.empty();
    const bool hasUv0 = out.CornerUvs.size() == out.Corners.size();
    const bool hasUv1 = out.CornerUv1.size() == out.Corners.size();

    for (uint32 fi = 0u; fi < static_cast<uint32>(out.Faces.size()); ++fi)
    {
        if (!flipAll && !target.Contains(fi))
            continue;
        const PolyFace& f = out.Faces[fi];
        std::reverse(out.Corners.begin() + static_cast<ptrdiff_t>(f.FirstCorner),
                     out.Corners.begin() + static_cast<ptrdiff_t>(f.FirstCorner + f.CornerCount));
        if (hasUv0)
        {
            std::reverse(out.CornerUvs.begin() + static_cast<ptrdiff_t>(f.FirstCorner),
                         out.CornerUvs.begin() + static_cast<ptrdiff_t>(f.FirstCorner + f.CornerCount));
        }
        if (hasUv1)
        {
            std::reverse(out.CornerUv1.begin() + static_cast<ptrdiff_t>(f.FirstCorner),
                         out.CornerUv1.begin() + static_cast<ptrdiff_t>(f.FirstCorner + f.CornerCount));
        }
    }
    return out;
}

PolyMesh SetFaceMaterial(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                         uint32 materialSlot)
{
    PolyMesh out = mesh;
    const FlatSet<uint32> target = MakeFaceSet(mesh, faceIndices);
    for (uint32 fi = 0u; fi < static_cast<uint32>(out.Faces.size()); ++fi)
    {
        if (faceIndices.empty() || target.Contains(fi))
            out.Faces[fi].MaterialSlot = materialSlot;
    }
    return out;
}

PolyMesh SetFaceSmoothing(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                          uint32 smoothingGroup)
{
    PolyMesh out = mesh;
    const FlatSet<uint32> target = MakeFaceSet(mesh, faceIndices);
    for (uint32 fi = 0u; fi < static_cast<uint32>(out.Faces.size()); ++fi)
    {
        if (faceIndices.empty() || target.Contains(fi))
            out.Faces[fi].SmoothingGroup = smoothingGroup;
    }
    return out;
}

PolyMesh AutoSmooth(const PolyMesh& mesh, float32 maxAngleDeg)
{
    PolyMesh out = mesh;
    const float32 cosThresh = std::cos(maxAngleDeg * std::numbers::pi_v<float32> / 180.0f);
    std::vector<Mathematics::Vector3> normals(mesh.Faces.size());
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
        normals[fi] = mesh.ComputeFaceNormal(fi);

    // Connected-component grouping across edges whose dihedral angle <= maxAngleDeg.
    std::vector<std::vector<uint32>> adj(mesh.Faces.size());
    FlatMap<uint64, uint32> edgeToFace;
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        const PolyFace& f = mesh.Faces[fi];
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 a = mesh.Corners[f.FirstCorner + c];
            const uint32 b = mesh.Corners[f.FirstCorner + ((c + 1u) % f.CornerCount)];
            const uint64 opp = (static_cast<uint64>(b) << 32u) | static_cast<uint64>(a);
            if (const uint32* other = edgeToFace.Find(opp))
            {
                if (Mathematics::Vector3::Dot(normals[fi], normals[*other]) >= cosThresh)
                {
                    adj[fi].push_back(*other);
                    adj[*other].push_back(fi);
                }
            }
            else
            {
                const uint64 key = (static_cast<uint64>(a) << 32u) | static_cast<uint64>(b);
                edgeToFace.InsertOrAssign(key, fi);
            }
        }
    }

    uint32 group = 1u;
    std::vector<bool> visited(mesh.Faces.size(), false);
    for (uint32 fi = 0u; fi < static_cast<uint32>(mesh.Faces.size()); ++fi)
    {
        if (visited[fi])
            continue;
        if (adj[fi].empty())
        {
            out.Faces[fi].SmoothingGroup = 0u;
            visited[fi] = true;
            continue;
        }
        std::vector<uint32> stack{fi};
        visited[fi] = true;
        while (!stack.empty())
        {
            const uint32 cur = stack.back();
            stack.pop_back();
            out.Faces[cur].SmoothingGroup = group;
            for (uint32 nb : adj[cur])
            {
                if (!visited[nb])
                {
                    visited[nb] = true;
                    stack.push_back(nb);
                }
            }
        }
        ++group;
    }
    return out;
}

PolyMesh UvFit(const PolyMesh& mesh, std::span<const uint32> faceIndices)
{
    PolyMesh out = mesh;
    if (out.CornerUvs.size() != out.Corners.size())
        out.CornerUvs.assign(out.Corners.size(), Mathematics::Vector2(0.0f, 0.0f));
    const FlatSet<uint32> target = MakeFaceSet(mesh, faceIndices);

    for (uint32 fi = 0u; fi < static_cast<uint32>(out.Faces.size()); ++fi)
    {
        if (!faceIndices.empty() && !target.Contains(fi))
            continue;
        PolyFace& f = out.Faces[fi];
        if (f.CornerCount < 3u)
            continue;
        const Mathematics::Vector3 fn = out.ComputeFaceNormal(fi);
        const Mathematics::Vector3 ref =
            std::fabs(fn.y) < 0.9f ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
                                   : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        const Mathematics::Vector3 uAxis = Mathematics::Vector3::Cross(ref, fn).NormalizeOrZero();
        const Mathematics::Vector3 vAxis = Mathematics::Vector3::Cross(fn, uAxis).NormalizeOrZero();

        float32 minU = 1.0e9f, maxU = -1.0e9f, minV = 1.0e9f, maxV = -1.0e9f;
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const Mathematics::Vector3& p = out.Positions[out.Corners[f.FirstCorner + c]];
            const float32 u = Mathematics::Vector3::Dot(p, uAxis);
            const float32 v = Mathematics::Vector3::Dot(p, vAxis);
            minU = std::min(minU, u);
            maxU = std::max(maxU, u);
            minV = std::min(minV, v);
            maxV = std::max(maxV, v);
        }
        const float32 invU = (maxU - minU) > 1.0e-6f ? 1.0f / (maxU - minU) : 1.0f;
        const float32 invV = (maxV - minV) > 1.0e-6f ? 1.0f / (maxV - minV) : 1.0f;
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 ci = f.FirstCorner + c;
            const Mathematics::Vector3& p = out.Positions[out.Corners[ci]];
            out.CornerUvs[ci] = Mathematics::Vector2(
                (Mathematics::Vector3::Dot(p, uAxis) - minU) * invU,
                (Mathematics::Vector3::Dot(p, vAxis) - minV) * invV);
        }
        f.Uv.Mode = UvMode::Manual;
    }
    return out;
}

PolyMesh UvAlign(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                 const Mathematics::Vector2& offset)
{
    PolyMesh out = mesh;
    const FlatSet<uint32> target = MakeFaceSet(mesh, faceIndices);
    const bool hasManual = out.CornerUvs.size() == out.Corners.size();
    for (uint32 fi = 0u; fi < static_cast<uint32>(out.Faces.size()); ++fi)
    {
        if (!faceIndices.empty() && !target.Contains(fi))
            continue;
        PolyFace& f = out.Faces[fi];
        f.Uv.Offset = f.Uv.Offset + offset;
        if (f.Uv.Mode == UvMode::Manual && hasManual)
        {
            for (uint32 c = 0u; c < f.CornerCount; ++c)
                out.CornerUvs[f.FirstCorner + c] = out.CornerUvs[f.FirstCorner + c] + offset;
        }
    }
    return out;
}

} // namespace GameEngine::LevelDesign
