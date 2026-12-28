#include "SdfAndProcgeoMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "BranchingSdf.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "OrganismGrowth.h"
#include "RoadJunction.h"
#include "RockFormation.h"
#include "SdfAndProcgeoTypes.h"
#include "SdfScene.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

uint64_t HashFloat(uint64_t hash, float value) noexcept
{
    const float normalized = (value == 0.0f) ? 0.0f : value;
    return Hashing::Fnv1a64Value(hash, normalized);
}

void FinalizeMesh(Mesh& mesh)
{
    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(mesh);
    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(mesh);
    mesh.MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh.MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh.MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh.MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh.MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh.MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;
}

void AppendTriangleMeshData(Mesh& dst, const TriangleMeshData& src)
{
    if (src.Vertices.empty() || src.Indices.size() < 3u)
        return;

    const uint32_t baseVertex = static_cast<uint32_t>(dst.Vertices.size());
    const bool hasUVs = (src.UVs.size() == src.Vertices.size());
    const bool hasNormals = (src.Normals.size() == src.Vertices.size());

    dst.Vertices.reserve(dst.Vertices.size() + src.Vertices.size());
    for (std::size_t i = 0; i < src.Vertices.size(); ++i)
    {
        Vertex v{};
        v.Position[0] = src.Vertices[i].x;
        v.Position[1] = src.Vertices[i].y;
        v.Position[2] = src.Vertices[i].z;
        if (hasNormals)
        {
            v.Normal[0] = src.Normals[i].x;
            v.Normal[1] = src.Normals[i].y;
            v.Normal[2] = src.Normals[i].z;
        }
        else
        {
            v.Normal[1] = 1.0f;
        }
        if (hasUVs)
        {
            v.TexCoords[0] = src.UVs[i].x;
            v.TexCoords[1] = src.UVs[i].y;
        }
        v.Tangent[0] = 1.0f;
        v.Tangent[1] = 0.0f;
        v.Tangent[2] = 0.0f;
        v.Tangent[3] = 1.0f;
        dst.Vertices.push_back(v);
    }

    const std::size_t triCount = src.Indices.size() / 3u;
    dst.Indices.reserve(dst.Indices.size() + triCount * 3u);
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const uint32_t i0 = src.Indices[t * 3u + 0u];
        const uint32_t i1 = src.Indices[t * 3u + 1u];
        const uint32_t i2 = src.Indices[t * 3u + 2u];
        if (i0 < src.Vertices.size() && i1 < src.Vertices.size() && i2 < src.Vertices.size())
        {
            dst.Indices.push_back(baseVertex + i0);
            dst.Indices.push_back(baseVertex + i1);
            dst.Indices.push_back(baseVertex + i2);
        }
    }
}

void ComputeRightHandedBasis(const Mathematics::Vector3& dir,
                             Mathematics::Vector3& outRight,
                             Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref = (std::abs(dir.y) < 0.92f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = SafeNormalize(Mathematics::Vector3::Cross(ref, dir), Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = SafeNormalize(Mathematics::Vector3::Cross(dir, outRight), Mathematics::Vector3(0.0f, 0.0f, 1.0f));
}

void AppendBranchTube(TriangleMeshData& mesh,
                      const Mathematics::Vector3& start,
                      const Mathematics::Vector3& end,
                      float radiusStart,
                      float radiusEnd,
                      std::uint32_t sides,
                      bool capStart,
                      bool capEnd)
{
    const Mathematics::Vector3 delta = end - start;
    const float len = delta.Length();
    if (len < 1.0e-5f || sides < 3u)
        return;

    const Mathematics::Vector3 dir = delta * (1.0f / len);
    Mathematics::Vector3 right;
    Mathematics::Vector3 up;
    ComputeRightHandedBasis(dir, right, up);

    const float r0 = std::max(radiusStart, 0.005f);
    const float r1 = std::max(radiusEnd, 0.005f);
    const std::uint32_t stride = sides + 1u;
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());

    for (std::uint32_t ring = 0; ring < 2u; ++ring)
    {
        const Mathematics::Vector3 center = (ring == 0u) ? start : end;
        const float r = (ring == 0u) ? r0 : r1;
        const float vCoord = (ring == 0u) ? 0.0f : len;
        for (std::uint32_t s = 0; s <= sides; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(sides);
            const float theta = u * kTwoPi;
            const Mathematics::Vector3 radial = right * std::cos(theta) + up * std::sin(theta);
            mesh.Vertices.push_back(center + radial * r);
            mesh.Normals.push_back(SafeNormalize(radial, Mathematics::Vector3(0.0f, 1.0f, 0.0f)));
            mesh.UVs.emplace_back(u, vCoord);
        }
    }

    for (std::uint32_t s = 0; s < sides; ++s)
    {
        const std::uint32_t a0 = base + s;
        const std::uint32_t a1 = base + s + 1u;
        const std::uint32_t b0 = base + stride + s;
        const std::uint32_t b1 = base + stride + s + 1u;
        mesh.Indices.insert(mesh.Indices.end(), {a0, a1, b1, a0, b1, b0});
    }

    if (capStart)
    {
        const std::uint32_t centerIdx = static_cast<std::uint32_t>(mesh.Vertices.size());
        mesh.Vertices.push_back(start);
        mesh.Normals.push_back(NegateVec3(dir));
        mesh.UVs.emplace_back(0.5f, 0.5f);
        for (std::uint32_t s = 0; s < sides; ++s)
            mesh.Indices.insert(mesh.Indices.end(), {centerIdx, base + s + 1u, base + s});
    }

    if (capEnd)
    {
        const std::uint32_t centerIdx = static_cast<std::uint32_t>(mesh.Vertices.size());
        mesh.Vertices.push_back(end);
        mesh.Normals.push_back(dir);
        mesh.UVs.emplace_back(0.5f, 0.5f);
        const std::uint32_t endBase = base + stride;
        for (std::uint32_t s = 0; s < sides; ++s)
            mesh.Indices.insert(mesh.Indices.end(), {centerIdx, endBase + s, endBase + s + 1u});
    }
}

void AppendSphereCap(TriangleMeshData& mesh,
                     const Mathematics::Vector3& center,
                     float radius,
                     std::uint32_t slices,
                     std::uint32_t stacks)
{
    if (radius <= 1.0e-5f || slices < 4u || stacks < 3u)
        return;

    const std::uint32_t stride = slices + 1u;
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());

    for (std::uint32_t i = 0; i <= stacks; ++i)
    {
        const float v = static_cast<float>(i) / static_cast<float>(stacks);
        const float phi = v * kPi;
        const float sinP = std::sin(phi);
        const float cosP = std::cos(phi);
        for (std::uint32_t j = 0; j <= slices; ++j)
        {
            const float u = static_cast<float>(j) / static_cast<float>(slices);
            const float theta = u * kTwoPi;
            const Mathematics::Vector3 unit(sinP * std::cos(theta), cosP, sinP * std::sin(theta));
            mesh.Vertices.push_back(center + unit * radius);
            mesh.Normals.push_back(unit);
            mesh.UVs.emplace_back(u, v);
        }
    }

    for (std::uint32_t i = 0; i < stacks; ++i)
    {
        for (std::uint32_t j = 0; j < slices; ++j)
        {
            const std::uint32_t v00 = base + i * stride + j;
            const std::uint32_t v01 = v00 + 1u;
            const std::uint32_t v10 = v00 + stride;
            const std::uint32_t v11 = v10 + 1u;
            if (i > 0u)
                mesh.Indices.insert(mesh.Indices.end(), {v00, v01, v11});
            if (i + 1u < stacks)
                mesh.Indices.insert(mesh.Indices.end(), {v00, v11, v10});
        }
    }
}

std::shared_ptr<Mesh> BuildBranchingSdfMesh(const BranchingSdfSettings& settings)
{
    const BranchSkeleton skeleton = BuildBranchSkeleton(settings);
    TriangleMeshData data;
    data.Vertices.reserve(skeleton.Segments.size() * 20u);
    data.Indices.reserve(skeleton.Segments.size() * 48u);

    for (const BranchSegment& seg : skeleton.Segments)
    {
        const std::uint32_t sides = (seg.Depth <= 1u) ? 8u : 6u;
        const bool isRoot = (seg.ParentIndex == 0xFFFFFFFFu);
        AppendBranchTube(data, seg.Start, seg.End, seg.RadiusStart, seg.RadiusEnd,
                         sides, isRoot, !seg.HasBud);
        if (seg.HasBud)
        {
            const Mathematics::Vector3 dir = SafeNormalize(
                seg.End - seg.Start, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
            const float budRadius = std::max(seg.RadiusEnd * skeleton.Settings.BudScale * 0.65f, 0.008f);
            AppendSphereCap(data, seg.End + dir * (budRadius * 0.2f), budRadius, sides, 5u);
        }
    }

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "SdfAndProcgeo_BranchingSdf";
    AppendTriangleMeshData(*mesh, data);
    FinalizeMesh(*mesh);
    return mesh;
}

std::shared_ptr<Mesh> BuildSdfSceneMesh(const SdfTraceSettings& settings)
{
    const float safeScale = std::max(SanitizeFloat(settings.Scale, 1.0f), 0.25f);
    const float safeK = std::max(SanitizeFloat(settings.SmoothBlendK, 0.25f), 0.0f);
    const SdfProgram program = BuildShowcaseSdfScene(safeK, safeScale);

    constexpr std::uint32_t kRes = 24u;
    const auto gridIndex = [](std::uint32_t x, std::uint32_t y, std::uint32_t z) -> std::size_t {
        return static_cast<std::size_t>(x) +
               static_cast<std::size_t>(y) * kRes +
               static_cast<std::size_t>(z) * kRes * kRes;
    };

    const float blendPad = 0.25f * safeK + 0.35f;
    const Mathematics::Vector3 bMin(
        (-1.45f - blendPad) * safeScale,
        (-1.25f - blendPad) * safeScale,
        (-1.45f - blendPad) * safeScale);
    const Mathematics::Vector3 bMax(
        (2.75f + blendPad) * safeScale,
        (1.50f + blendPad) * safeScale,
        (1.45f + blendPad) * safeScale);
    const Mathematics::Vector3 step(
        (bMax.x - bMin.x) / static_cast<float>(kRes - 1u),
        (bMax.y - bMin.y) / static_cast<float>(kRes - 1u),
        (bMax.z - bMin.z) / static_cast<float>(kRes - 1u));
    const float minShellPos = std::min(step.x, std::min(step.y, step.z)) * 0.5f;

    std::vector<float> fieldValues(static_cast<std::size_t>(kRes) * kRes * kRes, 1.0f);
    for (std::uint32_t z = 0; z < kRes; ++z)
    {
        for (std::uint32_t y = 0; y < kRes; ++y)
        {
            for (std::uint32_t x = 0; x < kRes; ++x)
            {
                const bool isShell = (x == 0u || x == kRes - 1u ||
                                      y == 0u || y == kRes - 1u ||
                                      z == 0u || z == kRes - 1u);
                const Mathematics::Vector3 pos(
                    bMin.x + static_cast<float>(x) * step.x,
                    bMin.y + static_cast<float>(y) * step.y,
                    bMin.z + static_cast<float>(z) * step.z);
                float val = EvaluateSdfProgram(program, pos).Distance;
                if (!std::isfinite(val) || std::abs(val) < 1.0e-6f)
                    val = 1.0e-6f;
                if (isShell)
                    val = std::max(val, minShellPos);
                fieldValues[gridIndex(x, y, z)] = val;
            }
        }
    }

    // Conforming Freudenthal 6-tetrahedra decomposition for a watertight, outward-oriented mesh.
    static constexpr std::array<std::array<std::uint8_t, 4>, 6> kCubeTets = {{
        {{0, 1, 3, 7}},
        {{0, 3, 2, 7}},
        {{0, 2, 6, 7}},
        {{0, 6, 4, 7}},
        {{0, 4, 5, 7}},
        {{0, 5, 1, 7}}
    }};

    TriangleMeshData data;
    const float invX = 1.0f / std::max(bMax.x - bMin.x, 1.0e-4f);
    const float invY = 1.0f / std::max(bMax.y - bMin.y, 1.0e-4f);
    const float invZ = 1.0f / std::max(bMax.z - bMin.z, 1.0e-4f);
    const float normalEps = std::max(SanitizeFloat(settings.NormalEpsilon, 1.0e-3f), 1.0e-4f);

    std::unordered_map<std::uint64_t, std::uint32_t> edgeVertexCache;
    edgeVertexCache.reserve(static_cast<std::size_t>(kRes) * kRes * 3u);

    auto getEdgeVertex = [&](std::uint32_t g0, std::uint32_t g1,
                             Mathematics::Vector3 p0, Mathematics::Vector3 p1,
                             float v0, float v1) -> std::uint32_t {
        if (g0 > g1)
        {
            std::swap(g0, g1);
            std::swap(p0, p1);
            std::swap(v0, v1);
        }
        const std::uint64_t key =
            (static_cast<std::uint64_t>(g0) << 32u) | static_cast<std::uint64_t>(g1);
        if (const auto it = edgeVertexCache.find(key); it != edgeVertexCache.end())
            return it->second;

        const float denom = v1 - v0;
        const float t = (std::abs(denom) > 1.0e-8f) ? std::clamp(-v0 / denom, 0.0f, 1.0f) : 0.5f;
        const Mathematics::Vector3 pos = LerpVec3(p0, p1, t);
        const Mathematics::Vector3 grad = EstimateSdfNormal(program, pos, normalEps);

        // Dominant-axis planar UV projection to avoid stretching on vertical faces.
        const float ax = std::abs(grad.x);
        const float ay = std::abs(grad.y);
        const float az = std::abs(grad.z);
        Mathematics::Vector2 uv(
            (pos.x - bMin.x) * invX,
            (pos.z - bMin.z) * invZ);
        if (ax >= ay && ax >= az)
            uv = Mathematics::Vector2((pos.z - bMin.z) * invZ, (pos.y - bMin.y) * invY);
        else if (az >= ay)
            uv = Mathematics::Vector2((pos.x - bMin.x) * invX, (pos.y - bMin.y) * invY);

        const std::uint32_t vertId = static_cast<std::uint32_t>(data.Vertices.size());
        data.Vertices.push_back(pos);
        data.Normals.push_back(grad);
        data.UVs.push_back(uv);
        edgeVertexCache.emplace(key, vertId);
        return vertId;
    };

    auto tetOrientation = [](const Mathematics::Vector3& a, const Mathematics::Vector3& b,
                             const Mathematics::Vector3& c, const Mathematics::Vector3& d) -> float {
        return Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(b - a, c - a), d - a);
    };

    auto emitTri = [&](std::uint32_t i0, std::uint32_t i1, std::uint32_t i2) {
        data.Indices.insert(data.Indices.end(), {i0, i1, i2});
    };

    for (std::uint32_t z = 0; z + 1u < kRes; ++z)
    {
        for (std::uint32_t y = 0; y + 1u < kRes; ++y)
        {
            for (std::uint32_t x = 0; x + 1u < kRes; ++x)
            {
                std::uint32_t cGrid[8];
                float cVal[8];
                Mathematics::Vector3 cPos[8];
                bool hasIn = false;
                bool hasOut = false;

                for (int c = 0; c < 8; ++c)
                {
                    const std::uint32_t dx = (c & 1) ? 1u : 0u;
                    const std::uint32_t dy = (c & 2) ? 1u : 0u;
                    const std::uint32_t dz = (c & 4) ? 1u : 0u;
                    const std::size_t idx = gridIndex(x + dx, y + dy, z + dz);
                    cGrid[c] = static_cast<std::uint32_t>(idx);
                    cVal[c] = fieldValues[idx];
                    cPos[c] = Mathematics::Vector3(
                        bMin.x + static_cast<float>(x + dx) * step.x,
                        bMin.y + static_cast<float>(y + dy) * step.y,
                        bMin.z + static_cast<float>(z + dz) * step.z);
                    if (cVal[c] < 0.0f)
                        hasIn = true;
                    else
                        hasOut = true;
                }
                if (!hasIn || !hasOut)
                    continue;

                for (const auto& tet : kCubeTets)
                {
                    std::uint8_t inside[4];
                    std::uint8_t outside[4];
                    int inCount = 0;
                    int outCount = 0;
                    for (std::uint8_t corner : tet)
                    {
                        if (cVal[corner] < 0.0f)
                            inside[inCount++] = corner;
                        else
                            outside[outCount++] = corner;
                    }
                    if (inCount == 0 || inCount == 4)
                        continue;

                    auto edgeVert = [&](std::uint8_t u, std::uint8_t v) -> std::uint32_t {
                        return getEdgeVertex(cGrid[u], cGrid[v], cPos[u], cPos[v], cVal[u], cVal[v]);
                    };

                    if (inCount == 1)
                    {
                        std::uint8_t a = inside[0];
                        std::uint8_t b = outside[0];
                        std::uint8_t c = outside[1];
                        std::uint8_t d = outside[2];
                        if (tetOrientation(cPos[a], cPos[b], cPos[c], cPos[d]) < 0.0f)
                            std::swap(c, d);
                        emitTri(edgeVert(a, b), edgeVert(a, c), edgeVert(a, d));
                    }
                    else if (inCount == 3)
                    {
                        std::uint8_t a = outside[0];
                        std::uint8_t b = inside[0];
                        std::uint8_t c = inside[1];
                        std::uint8_t d = inside[2];
                        if (tetOrientation(cPos[a], cPos[b], cPos[c], cPos[d]) < 0.0f)
                            std::swap(c, d);
                        emitTri(edgeVert(a, b), edgeVert(a, d), edgeVert(a, c));
                    }
                    else
                    {
                        std::uint8_t a = inside[0];
                        std::uint8_t b = inside[1];
                        std::uint8_t c = outside[0];
                        std::uint8_t d = outside[1];
                        if (tetOrientation(cPos[a], cPos[b], cPos[c], cPos[d]) < 0.0f)
                            std::swap(c, d);
                        const std::uint32_t ac = edgeVert(a, c);
                        const std::uint32_t ad = edgeVert(a, d);
                        const std::uint32_t bc = edgeVert(b, c);
                        const std::uint32_t bd = edgeVert(b, d);
                        emitTri(ac, ad, bc);
                        emitTri(ad, bd, bc);
                    }
                }
            }
        }
    }

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "SdfAndProcgeo_SdfScene";
    AppendTriangleMeshData(*mesh, data);
    FinalizeMesh(*mesh);
    return mesh;
}

} // namespace

uint64_t HashSdfAndProcgeoMesh(const Components::SdfProceduralGeometry& comp)
{
    Components::SdfProceduralGeometry s = comp;
    s.Sanitize();

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, static_cast<uint8_t>(s.Mode));

    switch (s.Mode)
    {
    case SdfAndProcgeoMode::SdfScene:
        h = HashFloat(h, s.Sdf.SmoothBlendK);
        h = HashFloat(h, s.Sdf.Scale);
        h = HashFloat(h, s.Sdf.NormalEpsilon);
        break;
    case SdfAndProcgeoMode::RockFormation:
        h = Hashing::Fnv1a64Value(h, s.Rock.Seed);
        h = Hashing::Fnv1a64Value(h, static_cast<uint8_t>(s.Rock.Stone));
        h = Hashing::Fnv1a64Value(h, s.Rock.EllipsoidCount);
        h = Hashing::Fnv1a64Value(h, s.Rock.CutPlaneCount);
        h = HashFloat(h, s.Rock.BaseRadius);
        h = HashFloat(h, s.Rock.SmoothBlend);
        h = HashFloat(h, s.Rock.PlaneBevel);
        h = HashFloat(h, s.Rock.DisplacementScale);
        h = HashFloat(h, s.Rock.StratificationFrequency);
        h = HashFloat(h, s.Rock.TerrainY);
        h = Hashing::Fnv1a64Value(h, std::min(s.Rock.GridResolution, 32u));
        break;
    case SdfAndProcgeoMode::RoadJunction:
        h = Hashing::Fnv1a64Value(h, s.Road.ArmCount);
        h = HashFloat(h, s.Road.RoadHalfWidth);
        h = HashFloat(h, s.Road.SidewalkWidth);
        h = HashFloat(h, s.Road.SidewalkHeight);
        h = HashFloat(h, s.Road.KerbRadius);
        h = Hashing::Fnv1a64Value(h, s.Road.KerbSegments);
        h = HashFloat(h, s.Road.StubLength);
        h = HashFloat(h, s.Road.ElevationY);
        h = HashFloat(h, s.Road.BaseAngleDeg);
        h = Hashing::Fnv1a64Value(h, static_cast<uint8_t>(s.Road.Asymmetric ? 1u : 0u));
        break;
    case SdfAndProcgeoMode::BranchingSdf:
        h = Hashing::Fnv1a64Value(h, s.Branch.Seed);
        h = Hashing::Fnv1a64Value(h, s.Branch.MaxDepth);
        h = Hashing::Fnv1a64Value(h, s.Branch.LateralsPerNode);
        h = HashFloat(h, s.Branch.TrunkLength);
        h = HashFloat(h, s.Branch.TrunkRadius);
        h = HashFloat(h, s.Branch.LengthDecay);
        h = HashFloat(h, s.Branch.RadiusDecay);
        h = HashFloat(h, s.Branch.BranchAngleDeg);
        h = HashFloat(h, s.Branch.SmoothBlend);
        h = HashFloat(h, s.Branch.FadeWidth);
        h = HashFloat(h, s.Branch.CupDepth);
        h = HashFloat(h, s.Branch.BudScale);
        break;
    case SdfAndProcgeoMode::OrganismGrowth:
        h = Hashing::Fnv1a64Value(h, s.Organism.Seed);
        h = Hashing::Fnv1a64Value(h, static_cast<uint8_t>(s.Organism.Archetype));
        h = Hashing::Fnv1a64Value(h, s.Organism.MaxGrammarDepth);
        h = Hashing::Fnv1a64Value(h, s.Organism.TubeSides);
        h = HashFloat(h, s.Organism.GlobalScale);
        h = HashFloat(h, s.Organism.LimbFlexBias);
        break;
    }

    return (h == 0u) ? 1u : h;
}

SdfAndProcgeoMeshOutput BuildSdfAndProcgeoMeshOutput(const Components::SdfProceduralGeometry& comp)
{
    Components::SdfProceduralGeometry s = comp;
    s.Sanitize();

    SdfAndProcgeoMeshOutput output{};
    output.Revision = HashSdfAndProcgeoMesh(s);

    switch (s.Mode)
    {
    case SdfAndProcgeoMode::SdfScene:
        output.CpuMesh = BuildSdfSceneMesh(s.Sdf);
        output.BaseColor = Mathematics::Vector4(0.48f, 0.60f, 0.74f, 1.0f);
        output.Roughness = 0.42f;
        output.Metallic = 0.15f;
        break;

    case SdfAndProcgeoMode::RockFormation:
    {
        RockFormationSettings preview = s.Rock;
        preview.GridResolution = std::min(preview.GridResolution, 32u);
        const RockFormationResult res = GenerateRockFormation(preview);
        auto mesh = std::make_shared<Mesh>();
        mesh->Name = "SdfAndProcgeo_RockFormation";
        AppendTriangleMeshData(*mesh, res.Mesh);
        FinalizeMesh(*mesh);
        output.CpuMesh = std::move(mesh);
        switch (preview.Stone)
        {
        case StoneType::Granite:
            output.BaseColor = Mathematics::Vector4(0.54f, 0.53f, 0.51f, 1.0f);
            output.Roughness = 0.86f;
            break;
        case StoneType::Sandstone:
            output.BaseColor = Mathematics::Vector4(0.74f, 0.58f, 0.42f, 1.0f);
            output.Roughness = 0.90f;
            break;
        case StoneType::Limestone:
            output.BaseColor = Mathematics::Vector4(0.79f, 0.77f, 0.70f, 1.0f);
            output.Roughness = 0.84f;
            break;
        }
        output.Metallic = 0.0f;
        break;
    }

    case SdfAndProcgeoMode::RoadJunction:
    {
        const RoadJunctionResult res = GenerateRoadJunction(s.Road);
        auto mesh = std::make_shared<Mesh>();
        mesh->Name = "SdfAndProcgeo_RoadJunction";
        AppendTriangleMeshData(*mesh, res.RoadMesh);
        AppendTriangleMeshData(*mesh, res.SidewalkMesh);
        FinalizeMesh(*mesh);
        output.CpuMesh = std::move(mesh);
        output.BaseColor = Mathematics::Vector4(0.36f, 0.37f, 0.40f, 1.0f);
        output.Roughness = 0.88f;
        output.Metallic = 0.0f;
        break;
    }

    case SdfAndProcgeoMode::BranchingSdf:
        output.CpuMesh = BuildBranchingSdfMesh(s.Branch);
        output.BaseColor = Mathematics::Vector4(0.46f, 0.34f, 0.24f, 1.0f);
        output.Roughness = 0.85f;
        output.Metallic = 0.0f;
        break;

    case SdfAndProcgeoMode::OrganismGrowth:
    {
        const OrganismResult res = GenerateOrganism(s.Organism);
        auto mesh = std::make_shared<Mesh>();
        mesh->Name = "SdfAndProcgeo_OrganismGrowth";
        AppendTriangleMeshData(*mesh, res.Mesh);
        FinalizeMesh(*mesh);
        output.CpuMesh = std::move(mesh);
        output.BaseColor = Mathematics::Vector4(0.42f, 0.62f, 0.50f, 1.0f);
        output.Roughness = 0.58f;
        output.Metallic = 0.08f;
        break;
    }
    }

    return output;
}

std::shared_ptr<Mesh> BuildSdfAndProcgeoMesh(const Components::SdfProceduralGeometry& comp)
{
    return BuildSdfAndProcgeoMeshOutput(comp).CpuMesh;
}

} // namespace GameEngine::SdfAndProcgeo
