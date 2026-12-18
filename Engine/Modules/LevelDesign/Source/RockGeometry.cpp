#include "LevelDesign/RockGeometry.h"

#include "Mathematics/Geometry.h"
#include "Noise/FractalNoise.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace GameEngine::LevelDesign
{
namespace
{

uint64 PackEdgeKey(uint32 a, uint32 b)
{
    const uint32 lo = std::min(a, b);
    const uint32 hi = std::max(a, b);
    return (static_cast<uint64>(lo) << 32u) | static_cast<uint64>(hi);
}

void BuildSubdividedIcosahedron(uint32 subdivisions,
                                std::vector<Mathematics::Vector3>& outVerts,
                                std::vector<std::array<uint32, 3>>& outTris)
{
    const float32 phi = 0.5f * (1.0f + std::sqrt(5.0f));
    outVerts = {
        Mathematics::Vector3(-1.0f,  phi,  0.0f).Normalize(),
        Mathematics::Vector3( 1.0f,  phi,  0.0f).Normalize(),
        Mathematics::Vector3(-1.0f, -phi,  0.0f).Normalize(),
        Mathematics::Vector3( 1.0f, -phi,  0.0f).Normalize(),
        Mathematics::Vector3( 0.0f, -1.0f,  phi).Normalize(),
        Mathematics::Vector3( 0.0f,  1.0f,  phi).Normalize(),
        Mathematics::Vector3( 0.0f, -1.0f, -phi).Normalize(),
        Mathematics::Vector3( 0.0f,  1.0f, -phi).Normalize(),
        Mathematics::Vector3( phi,  0.0f, -1.0f).Normalize(),
        Mathematics::Vector3( phi,  0.0f,  1.0f).Normalize(),
        Mathematics::Vector3(-phi,  0.0f, -1.0f).Normalize(),
        Mathematics::Vector3(-phi,  0.0f,  1.0f).Normalize(),
    };

    outTris = {
        {0, 11, 5},  {0, 5, 1},   {0, 1, 7},   {0, 7, 10},  {0, 10, 11},
        {1, 5, 9},   {5, 11, 4},  {11, 10, 2}, {10, 7, 6},  {7, 1, 8},
        {3, 9, 4},   {3, 4, 2},   {3, 2, 6},   {3, 6, 8},   {3, 8, 9},
        {4, 9, 5},   {2, 4, 11},  {6, 2, 10},  {8, 6, 7},   {9, 8, 1},
    };

    const uint32 levels = std::clamp(subdivisions, 0u, 4u);
    for (uint32 lv = 0; lv < levels; ++lv)
    {
        FlatMap<uint64, uint32> midpointCache;
        std::vector<std::array<uint32, 3>> nextTris;
        nextTris.reserve(outTris.size() * 4u);

        auto getMidpoint = [&](uint32 a, uint32 b) -> uint32
        {
            const uint64 key = PackEdgeKey(a, b);
            if (const uint32* existing = midpointCache.Find(key))
            {
                return *existing;
            }
            const Mathematics::Vector3 mid = ((outVerts[a] + outVerts[b]) * 0.5f).Normalize();
            const uint32 idx = static_cast<uint32>(outVerts.size());
            outVerts.push_back(mid);
            midpointCache.GetOrInsert(key) = idx;
            return idx;
        };

        for (const auto& tri : outTris)
        {
            const uint32 ab = getMidpoint(tri[0], tri[1]);
            const uint32 bc = getMidpoint(tri[1], tri[2]);
            const uint32 ca = getMidpoint(tri[2], tri[0]);
            nextTris.push_back({tri[0], ab, ca});
            nextTris.push_back({tri[1], bc, ab});
            nextTris.push_back({tri[2], ca, bc});
            nextTris.push_back({ab, bc, ca});
        }
        outTris = std::move(nextTris);
    }
}

void AddTriOriented(PolyMesh& m,
                    uint32 i0,
                    uint32 i1,
                    uint32 i2,
                    const Mathematics::Vector3& outwardDir,
                    uint32 mat,
                    uint32 smooth)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(m.Corners.size());
    f.CornerCount = 3u;
    f.MaterialSlot = mat;
    f.SmoothingGroup = smooth;
    f.Uv.Mode = UvMode::World;
    m.Corners.push_back(i0);
    m.Corners.push_back(i1);
    m.Corners.push_back(i2);
    m.Faces.push_back(f);

    const Mathematics::Vector3 fn = m.ComputeFaceNormal(static_cast<uint32>(m.Faces.size() - 1));
    if (Mathematics::Vector3::Dot(fn, outwardDir) < 0.0f)
    {
        std::swap(m.Corners[f.FirstCorner + 1u], m.Corners[f.FirstCorner + 2u]);
    }
}

} // namespace

PolyMesh BuildProceduralRock(const RockDesc& desc)
{
    PolyMesh m;
    std::vector<Mathematics::Vector3> unitVerts;
    std::vector<std::array<uint32, 3>> tris;
    BuildSubdividedIcosahedron(desc.Subdivisions, unitVerts, tris);

    const float32 baseRadius = std::max(desc.Radius, 0.05f);
    const float32 freq = std::max(desc.NoiseFrequency, 0.05f);

    m.Positions.reserve(unitVerts.size());
    for (const Mathematics::Vector3& dir : unitVerts)
    {
        const Mathematics::WorldPosition np(
            static_cast<float64>(dir.x) * 4.0,
            static_cast<float64>(dir.y) * 4.0,
            static_cast<float64>(dir.z) * 4.0);
        const Noise::NoiseSample3D sample =
            Noise::FractalNoise3D(np, static_cast<float64>(freq) * 0.25, 4u, 0.5f, desc.Seed);

        const float32 strata = desc.StrataStrength * std::sin(dir.y * 10.0f + sample.Value * 3.0f);
        const float32 disp = std::max(0.25f, 1.0f + desc.NoiseAmplitude * sample.Value + strata);

        Mathematics::Vector3 pos(
            dir.x * baseRadius * desc.Scale.x * disp,
            dir.y * baseRadius * desc.Scale.y * disp,
            dir.z * baseRadius * desc.Scale.z * disp);

        const float32 minY = -baseRadius * desc.Scale.y * (1.0f - std::clamp(desc.BottomFlatten, 0.0f, 0.9f));
        if (pos.y < minY)
        {
            pos.y = minY + (pos.y - minY) * 0.15f;
        }
        m.Positions.push_back(pos);
    }

    for (const auto& t : tris)
    {
        const Mathematics::Vector3 centroid =
            (m.Positions[t[0]] + m.Positions[t[1]] + m.Positions[t[2]]) * (1.0f / 3.0f);
        AddTriOriented(m, t[0], t[1], t[2], centroid, desc.MaterialSlot, desc.SmoothingGroup);
    }
    for (const GeometryAttributeChannel& channel : desc.VertexAttributes)
        WriteGeometryAttribute(m, channel.Attribute, channel.Channel, channel.Options);
    return m;
}

PolyMesh BuildCliffShell(const CliffDesc& desc)
{
    PolyMesh m;
    if (desc.SpinePoints.size() < 2)
    {
        return m;
    }

    const uint32 rows = std::clamp(desc.HeightSegments, 2u, 64u) + 1u;
    const uint32 colsPerSeg = std::max(1u, desc.WidthSegments / static_cast<uint32>(desc.SpinePoints.size() - 1));
    const float32 cliffHeight = std::max(desc.Height, 0.2f);
    const float32 cliffDepth = std::max(desc.Width * 0.35f, 0.2f);

    std::vector<Mathematics::Vector3> spineSamples;
    std::vector<Mathematics::Vector3> spineNormals;
    for (size_t seg = 0; seg + 1 < desc.SpinePoints.size(); ++seg)
    {
        const Mathematics::Vector3& a = desc.SpinePoints[seg];
        const Mathematics::Vector3& b = desc.SpinePoints[seg + 1];
        const Mathematics::Vector3 segDir = (b - a).NormalizeOr({1.0f, 0.0f, 0.0f});
        // Outward face normal in XZ perpendicular to segment direction.
        const Mathematics::Vector3 faceOut(segDir.z, 0.0f, -segDir.x);

        const uint32 steps = (seg + 2 == desc.SpinePoints.size()) ? colsPerSeg + 1u : colsPerSeg;
        for (uint32 c = 0; c < steps; ++c)
        {
            const float32 t = static_cast<float32>(c) / static_cast<float32>(colsPerSeg);
            spineSamples.push_back(Mathematics::Lerp(a, b, std::min(t, 1.0f)));
            spineNormals.push_back(faceOut.NormalizeOr({0.0f, 0.0f, 1.0f}));
        }
    }

    const uint32 cols = static_cast<uint32>(spineSamples.size());
    m.Positions.resize(static_cast<size_t>(rows) * cols);

    for (uint32 r = 0; r < rows; ++r)
    {
        const float32 v = static_cast<float32>(r) / static_cast<float32>(rows - 1u);
        const float32 y = v * cliffHeight;
        // Overhang/ledge silhouette tapering back at top and stepping into strata.
        const float32 profile = std::sin(v * 3.14159265f) * 0.4f + (1.0f - v) * 0.5f;

        for (uint32 c = 0; c < cols; ++c)
        {
            const Mathematics::Vector3& basePos = spineSamples[c];
            const Mathematics::Vector3& outN = spineNormals[c];
            const Mathematics::WorldPosition np(
                static_cast<float64>(basePos.x + outN.x * 2.0f),
                static_cast<float64>(y),
                static_cast<float64>(basePos.z + outN.z * 2.0f));
            const Noise::NoiseSample3D nSample = Noise::FractalNoise3D(
                np, static_cast<float64>(std::max(desc.NoiseFrequency, 0.05f)), 4u, 0.5f, desc.Seed);

            const float32 strataStep = desc.StrataDepth * (nSample.Value + 0.35f * std::sin(v * 14.0f));
            const float32 offset = cliffDepth * profile + strataStep;
            m.Positions[static_cast<size_t>(r) * cols + c] =
                Mathematics::Vector3(basePos.x + outN.x * offset, basePos.y + y, basePos.z + outN.z * offset);
        }
    }

    for (uint32 r = 0; r + 1 < rows; ++r)
    {
        for (uint32 c = 0; c + 1 < cols; ++c)
        {
            const uint32 i00 = r * cols + c;
            const uint32 i10 = r * cols + (c + 1u);
            const uint32 i01 = (r + 1u) * cols + c;
            const uint32 i11 = (r + 1u) * cols + (c + 1u);
            const Mathematics::Vector3& outward = spineNormals[c];
            AddTriOriented(m, i00, i10, i11, outward, desc.MaterialSlot, desc.SmoothingGroup);
            AddTriOriented(m, i00, i11, i01, outward, desc.MaterialSlot, desc.SmoothingGroup);
        }
    }

    return m;
}

} // namespace GameEngine::LevelDesign
