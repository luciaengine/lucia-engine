#include "RockFormation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

std::uint32_t Hash3D(int ix, int iy, int iz, std::uint32_t seed)
{
    std::uint32_t h = static_cast<std::uint32_t>(ix) * 374761393u +
                      static_cast<std::uint32_t>(iy) * 668265263u +
                      static_cast<std::uint32_t>(iz) * 2147483647u +
                      seed * 1597334677u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

float ValueNoise3D(const Mathematics::Vector3& p, std::uint32_t seed)
{
    const float fx = std::floor(p.x);
    const float fy = std::floor(p.y);
    const float fz = std::floor(p.z);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const int iz = static_cast<int>(fz);
    const float tx = p.x - fx;
    const float ty = p.y - fy;
    const float tz = p.z - fz;
    const float ux = tx * tx * (3.0f - 2.0f * tx);
    const float uy = ty * ty * (3.0f - 2.0f * ty);
    const float uz = tz * tz * (3.0f - 2.0f * tz);

    auto sampleCorner = [seed](int x, int y, int z) -> float {
        return static_cast<float>(Hash3D(x, y, z, seed) & 0x00FFFFFFu) * (1.0f / 8388608.0f) - 1.0f;
    };

    const float c000 = sampleCorner(ix, iy, iz);
    const float c100 = sampleCorner(ix + 1, iy, iz);
    const float c010 = sampleCorner(ix, iy + 1, iz);
    const float c110 = sampleCorner(ix + 1, iy + 1, iz);
    const float c001 = sampleCorner(ix, iy, iz + 1);
    const float c101 = sampleCorner(ix + 1, iy, iz + 1);
    const float c011 = sampleCorner(ix, iy + 1, iz + 1);
    const float c111 = sampleCorner(ix + 1, iy + 1, iz + 1);

    const float x00 = c000 + (c100 - c000) * ux;
    const float x10 = c010 + (c110 - c010) * ux;
    const float x01 = c001 + (c101 - c001) * ux;
    const float x11 = c011 + (c111 - c011) * ux;
    const float y0 = x00 + (x10 - x00) * uy;
    const float y1 = x01 + (x11 - x01) * uy;
    return y0 + (y1 - y0) * uz;
}

float Fbm3D(const Mathematics::Vector3& p, std::uint32_t seed, int octaves)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amp * ValueNoise3D(p * freq, seed + static_cast<std::uint32_t>(i) * 97u);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.03f;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

float EvalEllipsoidSdf(const RockEllipsoid& ellipsoid, const Mathematics::Vector3& p)
{
    const Mathematics::Vector3 local = ellipsoid.InvRotation.Rotate(p - ellipsoid.Center);
    const float rx = std::max(ellipsoid.Radii.x, 0.05f);
    const float ry = std::max(ellipsoid.Radii.y, 0.05f);
    const float rz = std::max(ellipsoid.Radii.z, 0.05f);
    const Mathematics::Vector3 q0(local.x / rx, local.y / ry, local.z / rz);
    const Mathematics::Vector3 q1(local.x / (rx * rx), local.y / (ry * ry), local.z / (rz * rz));
    const float k0 = q0.Length();
    const float k1 = q1.Length();
    if (k1 < 1.0e-6f)
        return -std::min(rx, std::min(ry, rz));
    return k0 * (k0 - 1.0f) / k1;
}

float ComputeRockDisplacement(const RockFormationSettings& settings, const Mathematics::Vector3& p)
{
    const float amp = settings.DisplacementScale;
    if (amp <= 1.0e-5f)
        return 0.0f;

    const float freq = settings.StratificationFrequency;
    const float coarse = Fbm3D(p * 1.15f, settings.Seed + 17u, 3);
    const float detail = Fbm3D(p * 2.75f, settings.Seed + 101u, 2);

    switch (settings.Stone)
    {
    case StoneType::Granite:
    {
        // Angular crystalline ridges with coarse isotropic fracturing.
        const float ridge = 1.0f - std::abs(coarse);
        const float grain = detail * 0.35f;
        return amp * ((ridge - 0.5f) * 1.1f + grain);
    }
    case StoneType::Sandstone:
    {
        // Prominent warped horizontal bedding planes with gentle erosion.
        const float warp = coarse * 0.35f;
        const float strata = std::sin((p.y + warp) * freq);
        const float thinBands = std::sin((p.y + warp * 0.5f) * freq * 2.3f) * 0.25f;
        return amp * (strata * 0.55f + thinBands + coarse * 0.28f);
    }
    case StoneType::Limestone:
    {
        // Terraced karst ledges with micro-pitted horizontal shelves.
        const float phase = (p.y + coarse * 0.18f) * (freq * 0.55f);
        const float frac = phase - std::floor(phase);
        const float ledge = SmoothStep(0.15f, 0.45f, frac) - 0.5f;
        const float pit = std::min(detail, 0.0f) * 0.55f;
        return amp * (ledge * 0.9f + pit + coarse * 0.2f);
    }
    }
    return 0.0f;
}

Mathematics::Quaternion RandomRotation(DeterministicRng& rng)
{
    const float u1 = rng.NextFloat01();
    const float u2 = rng.NextFloat01() * kTwoPi;
    const float u3 = rng.NextFloat01() * kTwoPi;
    const float s1 = std::sqrt(std::max(1.0f - u1, 0.0f));
    const float s2 = std::sqrt(std::max(u1, 0.0f));
    return Mathematics::Quaternion(
        s2 * std::cos(u3),
        s1 * std::sin(u2),
        s1 * std::cos(u2),
        s2 * std::sin(u3)).Normalized();
}

Mathematics::Vector3 RandomUnitVector(DeterministicRng& rng)
{
    const float z = rng.NextSigned();
    const float theta = rng.NextFloat01() * kTwoPi;
    const float r = std::sqrt(std::max(1.0f - z * z, 0.0f));
    return Mathematics::Vector3(r * std::cos(theta), z, r * std::sin(theta));
}

} // namespace

const char* StoneTypeLabel(StoneType type)
{
    switch (type)
    {
    case StoneType::Granite: return "Granite";
    case StoneType::Sandstone: return "Sandstone";
    case StoneType::Limestone: return "Limestone";
    }
    return "Granite";
}

void RockFormationSettings::Sanitize()
{
    EllipsoidCount = std::clamp(EllipsoidCount, 1u, 10u);
    CutPlaneCount = std::clamp(CutPlaneCount, 0u, 12u);
    BaseRadius = ClampFloat(BaseRadius, 0.35f, 8.0f);
    SmoothBlend = ClampFloat(SmoothBlend, 0.02f, 2.0f);
    PlaneBevel = ClampFloat(PlaneBevel, 0.01f, 0.6f);
    DisplacementScale = ClampFloat(DisplacementScale, 0.0f, 0.6f);
    StratificationFrequency = ClampFloat(StratificationFrequency, 0.5f, 20.0f);
    TerrainY = ClampFloat(TerrainY, -50.0f, 50.0f);
    GridResolution = std::clamp(GridResolution, 12u, 48u);
}

RockField BuildRockField(const RockFormationSettings& rawSettings)
{
    RockField field;
    field.Settings = rawSettings;
    field.Settings.Sanitize();

    const RockFormationSettings& s = field.Settings;
    DeterministicRng rng(static_cast<std::uint64_t>(s.Seed) * 2654435761ULL + 17ULL);

    const float baseY = s.TerrainY + s.BaseRadius * 0.48f;
    field.Ellipsoids.reserve(s.EllipsoidCount);

    for (std::uint32_t i = 0; i < s.EllipsoidCount; ++i)
    {
        RockEllipsoid lobe;
        if (i == 0)
        {
            lobe.Center = Mathematics::Vector3(0.0f, baseY, 0.0f);
            lobe.Radii = Mathematics::Vector3(
                s.BaseRadius * rng.NextRange(0.95f, 1.15f),
                s.BaseRadius * rng.NextRange(0.68f, 0.88f),
                s.BaseRadius * rng.NextRange(0.85f, 1.12f));
        }
        else
        {
            const float angle = (static_cast<float>(i - 1u) /
                                 std::max(static_cast<float>(s.EllipsoidCount - 1u), 1.0f)) * kTwoPi +
                                rng.NextRange(-0.45f, 0.45f);
            const float spread = s.BaseRadius * rng.NextRange(0.32f, 0.68f);
            lobe.Center = Mathematics::Vector3(
                std::cos(angle) * spread,
                baseY + s.BaseRadius * rng.NextRange(-0.18f, 0.25f),
                std::sin(angle) * spread);
            const float scale = rng.NextRange(0.45f, 0.78f);
            lobe.Radii = Mathematics::Vector3(
                s.BaseRadius * scale * rng.NextRange(0.8f, 1.25f),
                s.BaseRadius * scale * rng.NextRange(0.6f, 1.1f),
                s.BaseRadius * scale * rng.NextRange(0.8f, 1.25f));
        }
        lobe.InvRotation = RandomRotation(rng).Conjugated();
        field.Ellipsoids.push_back(lobe);
    }

    field.CutPlanes.reserve(s.CutPlaneCount);
    for (std::uint32_t i = 0; i < s.CutPlaneCount; ++i)
    {
        RockCutPlane plane;
        Mathematics::Vector3 n = RandomUnitVector(rng);
        // Bias cut planes gently upward/outward for stable grounded boulders.
        if (n.y < -0.35f)
            n.y = std::abs(n.y);
        plane.Normal = SafeNormalize(n, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        plane.Distance = s.BaseRadius * rng.NextRange(0.68f, 1.05f);
        field.CutPlanes.push_back(plane);
    }

    // Compute a generous sampling box that completely encloses the rock plus displacement & shell padding.
    const float extent = s.BaseRadius * 2.1f + s.SmoothBlend + s.DisplacementScale * 1.5f;
    field.SamplingBounds.Valid = true;
    field.SamplingBounds.Min = Mathematics::Vector3(-extent, s.TerrainY - s.BaseRadius * 0.45f, -extent);
    field.SamplingBounds.Max = Mathematics::Vector3(extent, s.TerrainY + extent * 1.15f, extent);
    return field;
}

float EvaluateRockField(const RockField& field, const Mathematics::Vector3& worldPoint)
{
    if (field.Ellipsoids.empty())
        return 1.0e6f;

    float d = EvalEllipsoidSdf(field.Ellipsoids[0], worldPoint);
    for (std::size_t i = 1; i < field.Ellipsoids.size(); ++i)
    {
        const float di = EvalEllipsoidSdf(field.Ellipsoids[i], worldPoint);
        d = SmoothMinPoly(d, di, field.Settings.SmoothBlend);
    }

    // Intersect with beveled fracture cut planes relative to primary rock center.
    const Mathematics::Vector3 rel = worldPoint - field.Ellipsoids[0].Center;
    for (const RockCutPlane& plane : field.CutPlanes)
    {
        const float planeDist = Mathematics::Vector3::Dot(rel, plane.Normal) - plane.Distance;
        d = SmoothMaxPoly(d, planeDist, field.Settings.PlaneBevel);
    }

    // Add world-space stratified rock displacement.
    d += ComputeRockDisplacement(field.Settings, worldPoint);

    // Clip cleanly to the flat terrain plane (interior keeps y >= TerrainY).
    const float terrainClip = field.Settings.TerrainY - worldPoint.y;
    return std::max(d, terrainClip);
}

RockFormationResult GenerateRockFormation(const RockFormationSettings& rawSettings)
{
    RockFormationResult result;
    result.Field = BuildRockField(rawSettings);

    const std::uint32_t res = result.Field.Settings.GridResolution;
    const std::uint32_t nx = res;
    const std::uint32_t ny = res;
    const std::uint32_t nz = res;
    const auto gridIndex = [nx, ny](std::uint32_t x, std::uint32_t y, std::uint32_t z) -> std::size_t {
        return static_cast<std::size_t>(x) +
               static_cast<std::size_t>(y) * nx +
               static_cast<std::size_t>(z) * nx * ny;
    };

    const Mathematics::Vector3 bMin = result.Field.SamplingBounds.Min;
    const Mathematics::Vector3 bMax = result.Field.SamplingBounds.Max;
    const Mathematics::Vector3 step(
        (bMax.x - bMin.x) / static_cast<float>(nx - 1u),
        (bMax.y - bMin.y) / static_cast<float>(ny - 1u),
        (bMax.z - bMin.z) / static_cast<float>(nz - 1u));
    const float minShellPos = std::min(step.x, std::min(step.y, step.z)) * 0.5f;

    std::vector<float> fieldValues(static_cast<std::size_t>(nx) * ny * nz, 1.0f);
    for (std::uint32_t z = 0; z < nz; ++z)
    {
        for (std::uint32_t y = 0; y < ny; ++y)
        {
            for (std::uint32_t x = 0; x < nx; ++x)
            {
                const bool isShell = (x == 0u || x == nx - 1u ||
                                      y == 0u || y == ny - 1u ||
                                      z == 0u || z == nz - 1u);
                const Mathematics::Vector3 pos(
                    bMin.x + static_cast<float>(x) * step.x,
                    bMin.y + static_cast<float>(y) * step.y,
                    bMin.z + static_cast<float>(z) * step.z);
                float val = EvaluateRockField(result.Field, pos);
                if (std::abs(val) < 1.0e-6f)
                    val = 1.0e-6f;
                if (isShell)
                    val = std::max(val, minShellPos);
                fieldValues[gridIndex(x, y, z)] = val;
            }
        }
    }

    // Conforming Freudenthal 6-tetrahedra decomposition of each voxel cell.
    // Adjacent cells share identical face diagonals, eliminating ambiguous saddle faces
    // and guaranteeing a strictly watertight oriented 2-manifold triangle mesh.
    static constexpr std::array<std::array<std::uint8_t, 4>, 6> kCubeTets = {{
        {{0, 1, 3, 7}},
        {{0, 3, 2, 7}},
        {{0, 2, 6, 7}},
        {{0, 6, 4, 7}},
        {{0, 4, 5, 7}},
        {{0, 5, 1, 7}}
    }};

    TriangleMeshData& mesh = result.Mesh;
    const float terrainY = result.Field.Settings.TerrainY;
    const float invExtentX = 1.0f / std::max(bMax.x - bMin.x, 1.0e-4f);
    const float invExtentZ = 1.0f / std::max(bMax.z - bMin.z, 1.0e-4f);
    const std::uint32_t matId = static_cast<std::uint32_t>(result.Field.Settings.Stone);

    std::unordered_map<std::uint64_t, std::uint32_t> edgeVertexCache;
    edgeVertexCache.reserve(static_cast<std::size_t>(nx) * ny * 3u);

    auto getEdgeVertex = [&](std::uint32_t g0, std::uint32_t g1,
                             const Mathematics::Vector3& p0, const Mathematics::Vector3& p1,
                             float v0, float v1) -> std::uint32_t {
        const std::uint32_t lo = std::min(g0, g1);
        const std::uint32_t hi = std::max(g0, g1);
        const std::uint64_t key = (static_cast<std::uint64_t>(lo) << 32u) | static_cast<std::uint64_t>(hi);
        const auto it = edgeVertexCache.find(key);
        if (it != edgeVertexCache.end())
            return it->second;

        // Always interpolate in canonical (lo -> hi) order for exact bit-identical vertex positions.
        const float denom = v1 - v0;
        const float t = (std::abs(denom) > 1.0e-8f) ? std::clamp(-v0 / denom, 0.0f, 1.0f) : 0.5f;
        Mathematics::Vector3 pos = LerpVec3(p0, p1, t);
        if (pos.y < terrainY)
            pos.y = terrainY;

        const std::uint32_t vertId = static_cast<std::uint32_t>(mesh.Vertices.size());
        mesh.Vertices.push_back(pos);
        mesh.UVs.emplace_back(
            (pos.x - bMin.x) * invExtentX,
            (pos.z - bMin.z) * invExtentZ);
        edgeVertexCache.emplace(key, vertId);
        return vertId;
    };

    auto tetOrientation = [](const Mathematics::Vector3& a, const Mathematics::Vector3& b,
                             const Mathematics::Vector3& c, const Mathematics::Vector3& d) -> float {
        return Mathematics::Vector3::Dot(Mathematics::Vector3::Cross(b - a, c - a), d - a);
    };

    auto emitTri = [&](std::uint32_t i0, std::uint32_t i1, std::uint32_t i2) {
        mesh.Indices.insert(mesh.Indices.end(), {i0, i1, i2});
        mesh.MaterialIds.push_back(matId);
    };

    for (std::uint32_t z = 0; z + 1u < nz; ++z)
    {
        for (std::uint32_t y = 0; y + 1u < ny; ++y)
        {
            for (std::uint32_t x = 0; x + 1u < nx; ++x)
            {
                std::uint32_t cGrid[8];
                float cVal[8];
                Mathematics::Vector3 cPos[8];
                bool cellHasInside = false;
                bool cellHasOutside = false;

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
                        cellHasInside = true;
                    else
                        cellHasOutside = true;
                }
                if (!cellHasInside || !cellHasOutside)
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
                    else // inCount == 2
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

    mesh.RecomputeVertexNormals();
    result.SignedVolume = mesh.ComputeSignedVolume();
    result.Topology = mesh.AnalyzeTopology();
    return result;
}

} // namespace GameEngine::SdfAndProcgeo
