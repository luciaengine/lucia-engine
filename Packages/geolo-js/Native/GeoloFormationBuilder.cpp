#include "GeoloFormationBuilder.h"

#include "GeoloGeology.h"
#include "GeoloNoise.h"
#include "GeoloStoneBuilder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::GeoloJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

using Vec3 = std::array<float, 3>;

struct MeshAppender
{
    GeoloMeshData& Mesh;

    uint32_t AddVertex(float x, float y, float z, float pr = 1.0f, float pg = 1.0f, float pb = 1.0f,
                       float rx = 0.0f, float ry = 0.0f, float rz = 0.0f, bool customRockPos = false)
    {
        const uint32_t id = static_cast<uint32_t>(Mesh.Positions.size() / 3u);
        Mesh.Positions.push_back(x);
        Mesh.Positions.push_back(y);
        Mesh.Positions.push_back(z);
        Mesh.Pigment.push_back(pr);
        Mesh.Pigment.push_back(pg);
        Mesh.Pigment.push_back(pb);
        if (customRockPos)
        {
            Mesh.RockPositions.push_back(rx);
            Mesh.RockPositions.push_back(ry);
            Mesh.RockPositions.push_back(rz);
        }
        else
        {
            Mesh.RockPositions.push_back(x);
            Mesh.RockPositions.push_back(y);
            Mesh.RockPositions.push_back(z);
        }
        return id;
    }

    void AddTri(uint32_t a, uint32_t b, uint32_t c)
    {
        if (a != b && b != c && c != a)
        {
            Mesh.Indices.push_back(a);
            Mesh.Indices.push_back(b);
            Mesh.Indices.push_back(c);
        }
    }

    void AddLoft(const std::vector<std::vector<uint32_t>>& rings)
    {
        if (rings.size() < 2u)
            return;
        for (std::size_t r = 0u; r + 1u < rings.size(); ++r)
        {
            const auto& lo = rings[r];
            const auto& hi = rings[r + 1u];
            const std::size_t n = std::min(lo.size(), hi.size());
            for (std::size_t i = 0u; i < n; ++i)
            {
                const std::size_t ni = (i + 1u) % n;
                AddTri(lo[i], hi[i], hi[ni]);
                AddTri(lo[i], hi[ni], lo[ni]);
            }
        }
    }

    void AddFan(const std::vector<uint32_t>& ring, uint32_t center, bool outwardTop)
    {
        const std::size_t n = ring.size();
        for (std::size_t i = 0u; i < n; ++i)
        {
            const std::size_t ni = (i + 1u) % n;
            if (outwardTop)
                AddTri(center, ring[ni], ring[i]);
            else
                AddTri(center, ring[i], ring[ni]);
        }
    }
};

void ApplyScale(GeoloMeshData& mesh, const std::array<float, 3>& scale)
{
    const float sx = ClampFinite(scale[0], 0.1f, 10.0f, 1.0f);
    const float sy = ClampFinite(scale[1], 0.1f, 10.0f, 1.0f);
    const float sz = ClampFinite(scale[2], 0.1f, 10.0f, 1.0f);
    if (sx == 1.0f && sy == 1.0f && sz == 1.0f)
        return;
    for (std::size_t i = 0u; i + 2u < mesh.Positions.size(); i += 3u)
    {
        mesh.Positions[i + 0u] *= sx;
        mesh.Positions[i + 1u] *= sy;
        mesh.Positions[i + 2u] *= sz;
    }
}

void AppendHexColumn(MeshAppender& app,
                     float cx, float cz,
                     float yBottom, float yTop,
                     float radius, int sides, int segs,
                     float leanX, float leanZ,
                     float tiltX, float tiltZ,
                     float dish, float phase,
                     float weather, bool hasBevel,
                     const std::vector<float>& jointHeights,
                     float tone, float rust)
{
    std::vector<float> angles(static_cast<std::size_t>(sides));
    std::vector<float> radii(static_cast<std::size_t>(sides));
    for (int i = 0; i < sides; ++i)
    {
        const float a = phase + kTwoPi * static_cast<float>(i) / static_cast<float>(sides);
        angles[static_cast<std::size_t>(i)] = a;
        radii[static_cast<std::size_t>(i)] = radius * (0.94f + 0.10f * std::sin(a * 3.0f + phase * 1.7f));
    }

    std::vector<std::pair<float, bool>> stops;
    const float span = std::max(0.15f, yTop - yBottom);
    stops.push_back({yBottom, false});
    for (int s = 1; s < segs; ++s)
        stops.push_back({yBottom + span * static_cast<float>(s) / static_cast<float>(segs), false});
    for (float jy : jointHeights)
    {
        if (jy > yBottom + 0.14f && jy < yTop - 0.14f)
            stops.push_back({jy, true});
    }
    stops.push_back({yTop, false});
    std::sort(stops.begin(), stops.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    auto makeRing = [&](float y, float rScale, float shade, bool capOffset) {
        const float t = ClampF((y - yBottom) / span, 0.0f, 1.0f);
        const float ox = cx + leanX * t * t;
        const float oz = cz + leanZ * t * t;
        std::vector<uint32_t> ring;
        ring.reserve(static_cast<std::size_t>(sides));
        for (int i = 0; i < sides; ++i)
        {
            const float a = angles[static_cast<std::size_t>(i)];
            const float chip = capOffset ? (weather * 0.10f * std::pow(std::max(0.0f, std::sin(a * 4.0f + phase)), 3.0f)) : 0.0f;
            const float rr = radii[static_cast<std::size_t>(i)] * (rScale - chip);
            const float px = ox + std::cos(a) * rr;
            const float pz = oz + std::sin(a) * rr;
            const float py = y + (capOffset ? ((px - ox) * tiltX + (pz - oz) * tiltZ) : 0.0f);
            const float g = tone * shade;
            ring.push_back(app.AddVertex(px, py, pz,
                                         g * (1.0f + 0.36f * rust),
                                         g * (1.0f + 0.08f * rust),
                                         g * (1.0f - 0.16f * rust)));
        }
        return ring;
    };

    std::vector<std::vector<uint32_t>> rings;
    float sizeFactor = 1.0f;
    for (std::size_t i = 0u; i < stops.size(); ++i)
    {
        const float y = stops[i].first;
        const bool isJoint = stops[i].second;
        if (i == 0u)
        {
            rings.push_back(makeRing(y, hasBevel ? 0.93f : 1.0f, 0.80f, false));
            if (hasBevel)
                rings.push_back(makeRing(y + std::min(0.04f, span * 0.08f), 1.0f, 0.92f, false));
        }
        else if (i + 1u == stops.size())
        {
            if (hasBevel)
                rings.push_back(makeRing(y - std::min(0.05f, span * 0.10f), sizeFactor, 1.03f, false));
            rings.push_back(makeRing(y, sizeFactor * (hasBevel ? 0.94f : 0.98f), 1.12f, true));
        }
        else
        {
            rings.push_back(makeRing(y, sizeFactor, 1.0f, false));
            if (isJoint)
            {
                sizeFactor = 0.94f + 0.05f * (0.5f + 0.5f * std::sin(phase * 17.3f + y * 9.1f));
                rings.push_back(makeRing(std::min(y + 0.02f, yTop - 0.06f), sizeFactor, 0.84f, false));
            }
        }
    }

    app.AddLoft(rings);
    const float gBot = tone * 0.80f;
    const float gTop = tone * (1.12f + (dish < 0.0f ? -0.18f : 0.06f));
    const uint32_t botC = app.AddVertex(cx, yBottom, cz,
                                        gBot * (1.0f + 0.36f * rust),
                                        gBot * (1.0f + 0.08f * rust),
                                        gBot * (1.0f - 0.16f * rust));
    const uint32_t topC = app.AddVertex(cx + leanX, yTop + dish, cz + leanZ,
                                        gTop * (1.0f + 0.36f * rust),
                                        gTop * (1.0f + 0.08f * rust),
                                        gTop * (1.0f - 0.16f * rust));
    app.AddFan(rings.front(), botC, false);
    app.AddFan(rings.back(), topC, true);
}

int GridResForLod(LodTier lod, int nearVal, int midVal, int farVal) noexcept
{
    if (lod == LodTier::Near) return nearVal;
    if (lod == LodTier::Mid) return midVal;
    return farVal;
}

} // namespace

float BasaltColumnWidth(float cooling) noexcept
{
    return 0.6f * std::pow(0.5f, ClampF(cooling, 0.0f, 1.0f));
}

GeoloMeshData BuildBedrockOutcrop(const FormationBuildParams& params)
{
    const OutcropForm form = static_cast<OutcropForm>(params.Variant % static_cast<uint8_t>(OutcropForm::Count));
    const float cell = (params.Lod == LodTier::Near) ? 0.19f : (params.Lod == LodTier::Mid ? 0.25f : 0.34f);

    std::array<float, 3> minB{-3.8f, -0.6f, -1.8f};
    std::array<float, 3> maxB{3.8f, 3.2f, 1.8f};
    if (form == OutcropForm::Shelf)
    {
        minB = {-3.6f, -0.5f, -1.3f};
        maxB = {3.6f, 2.2f, 1.5f};
    }
    else if (form == OutcropForm::Pillar)
    {
        minB = {-1.9f, -0.6f, -1.5f};
        maxB = {1.9f, 4.4f, 1.7f};
    }
    else if (form == OutcropForm::Alcove)
    {
        minB = {-2.8f, -0.6f, -2.0f};
        maxB = {2.8f, 3.8f, 2.0f};
    }

    ScalarGrid3D grid{};
    grid.Cell = cell;
    grid.Nx = static_cast<int32_t>(std::ceil((maxB[0] - minB[0]) / cell)) + 3;
    grid.Ny = static_cast<int32_t>(std::ceil((maxB[1] - minB[1]) / cell)) + 3;
    grid.Nz = static_cast<int32_t>(std::ceil((maxB[2] - minB[2]) / cell)) + 3;
    grid.OriginX = minB[0] - cell;
    grid.OriginY = minB[1] - cell;
    grid.OriginZ = minB[2] - cell;
    grid.Values.resize(static_cast<std::size_t>(grid.Nx) * grid.Ny * grid.Nz);

    const RockNoise noise(static_cast<int32_t>(params.Seed * 977u + 13u));
    const float strata = ClampF(params.StrataStrength, 0.0f, 1.0f);
    const float frac = ClampF(params.FractureDensity, 0.0f, 1.0f);
    const float weather = ClampF(params.Weathering, 0.0f, 1.0f);
    const float erosion = ClampF(params.Process, 0.0f, 1.0f);

    const std::vector<std::array<float, 2>> wallOutline = {
        {-3.1f, -1.1f}, {-2.0f, -1.25f}, {-0.6f, -1.15f}, {0.9f, -1.22f}, {2.3f, -1.08f}, {3.1f, -0.8f},
        {3.0f, 0.45f}, {2.1f, 0.72f}, {0.8f, 0.65f}, {-0.5f, 0.85f}, {-2.0f, 0.62f}, {-3.0f, 0.35f},
    };

    const float hx = (maxB[0] - minB[0]) * 0.40f;
    const float hy = (maxB[1] - minB[1]) * 0.46f;
    const float hz = (maxB[2] - minB[2]) * 0.38f;
    const float cy = (minB[1] + maxB[1]) * 0.48f;

    std::size_t idx = 0u;
    for (int32_t z = 0; z < grid.Nz; ++z)
    {
        const float wz = grid.OriginZ + static_cast<float>(z) * cell;
        for (int32_t y = 0; y < grid.Ny; ++y)
        {
            const float wy = grid.OriginY + static_cast<float>(y) * cell;
            for (int32_t x = 0; x < grid.Nx; ++x)
            {
                const float wx = grid.OriginX + static_cast<float>(x) * cell;
                float d = 1.0f;
                const float broad = noise.Fbm3(wx * 0.68f, wy * 0.72f, wz * 0.66f, 3);
                const float fine = noise.Fbm3(wx * 2.2f, wy * 2.5f, wz * 2.1f, 2);

                if (form == OutcropForm::Wall)
                {
                    const float foot = PolygonSdf2D(wallOutline, wx, wz) + 0.22f * broad;
                    const float top = wy - (2.45f + 0.45f * noise.Fbm2(wx * 0.5f, wz * 0.5f, 2));
                    const float bot = -0.35f - wy;
                    d = SmoothMax(SmoothMax(foot, top, 0.26f), bot, 0.14f);
                }
                else if (form == OutcropForm::Shelf)
                {
                    const float dx = std::fabs(wx) - hx;
                    const float dy = std::fabs(wy - 0.65f) - 0.78f;
                    const float dz = std::fabs(wz) - hz;
                    d = SmoothMax(SmoothMax(dx, dy, 0.28f), dz, 0.18f);
                    d += 0.24f * broad;
                }
                else if (form == OutcropForm::Pillar)
                {
                    const float r = std::hypot(wx * 0.92f, wz * 1.05f) - (1.15f - 0.12f * wy);
                    const float top = wy - 3.65f;
                    const float bot = -0.35f - wy;
                    d = SmoothMax(SmoothMax(r, top, 0.22f), bot, 0.14f) + 0.20f * broad;
                }
                else // Alcove
                {
                    const float dx = std::fabs(wx) - hx;
                    const float dy = std::fabs(wy - cy) - hy;
                    const float dz = std::fabs(wz) - hz;
                    d = SmoothMax(SmoothMax(dx, dy, 0.30f), dz, 0.18f) + 0.18f * broad;
                    const float cavity = std::hypot(wx * 0.72f, (wy - 0.9f) * 0.92f) - 1.15f;
                    const float depth = wz - (-0.2f);
                    const float carve = std::max(cavity, -depth);
                    d = SmoothMax(d, -carve, 0.22f);
                }

                // Horizontal bedding/strata relief
                const float hBed = (params.Rock == Lithology::Gohrisch)
                                       ? ElbeBedHeight(wx, wy, wz)
                                       : SedimentHeight(wx, wy, wz);
                const float shelf = std::sin(hBed * 7.5f + 0.3f * broad);
                d += strata * (0.08f + 0.06f * erosion) * shelf;

                // Vertical Worley joint fissures
                if (frac > 0.02f)
                {
                    const WorleySample w = noise.Worley2((wx + 0.35f * wz) * (0.55f + 0.6f * frac), hBed * 0.85f);
                    const float seam = 1.0f - Smoothstep(0.02f, 0.14f, w.F2 - w.F1);
                    d += frac * (0.14f + 0.12f * weather) * seam;
                }

                // Fine weathering undercut
                d += weather * 0.06f * fine;

                // Close outer boundary deterministically
                const float borderPad = cell * 1.4f;
                const float bx = std::min(wx - (grid.OriginX + borderPad),
                                          (grid.OriginX + static_cast<float>(grid.Nx - 1) * cell - borderPad) - wx);
                const float by = std::min(wy - (grid.OriginY + borderPad),
                                          (grid.OriginY + static_cast<float>(grid.Ny - 1) * cell - borderPad) - wy);
                const float bz = std::min(wz - (grid.OriginZ + borderPad),
                                          (grid.OriginZ + static_cast<float>(grid.Nz - 1) * cell - borderPad) - wz);
                const float margin = std::min({bx, by, bz});
                if (margin < 0.0f)
                    d = std::max(d, -margin + 0.05f);

                grid.Values[idx++] = d;
            }
        }
    }

    GeoloMeshData mesh = ExtractMarchingTetrahedra(grid, params.Rock);
    RetainLargestComponent(mesh.Indices, mesh.VertexCount());
    CompactMesh(mesh);
    TaubinSmooth(mesh.Positions, mesh.Indices, 1, 0.43f, -0.241f);
    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildBasaltFormation(const FormationBuildParams& params)
{
    const BasaltForm form = static_cast<BasaltForm>(params.Variant % static_cast<uint8_t>(BasaltForm::Count));
    const float cooling = ClampF(params.Process, 0.0f, 1.0f);
    const float weather = ClampF(params.Weathering, 0.0f, 1.0f);
    const float pitch = BasaltColumnWidth(cooling);
    const int sides = (params.Lod == LodTier::Far) ? 5 : 6;
    const int segs = GridResForLod(params.Lod, 5, 3, 2);
    const bool hasBevel = (params.Lod == LodTier::Near);

    SeededStream rng(params.Seed, "basalt", "columns");
    RockNoise noise(static_cast<int32_t>(params.Seed) + 5);

    GeoloMeshData mesh;
    mesh.Rock = params.Rock;
    MeshAppender app{mesh};

    const float rowStep = pitch * 0.866f;
    const int nx = (form == BasaltForm::Rosette) ? 5 : GridResForLod(params.Lod, 7, 6, 4);
    const int nz = (form == BasaltForm::Causeway) ? GridResForLod(params.Lod, 7, 6, 4) : 3;

    for (int rz = -nz / 2; rz <= nz / 2; ++rz)
    {
        for (int rx = -nx / 2; rx <= nx / 2; ++rx)
        {
            const float offset = (rz & 1) ? pitch * 0.5f : 0.0f;
            float cx = static_cast<float>(rx) * pitch + offset + rng.Range(-0.04f, 0.04f) * pitch;
            float cz = static_cast<float>(rz) * rowStep + rng.Range(-0.04f, 0.04f) * pitch;

            float yBottom = -0.35f;
            float yTop = 2.0f;
            float leanX = 0.0f, leanZ = 0.0f;
            const float rDist = std::hypot(cx, cz);

            if (form == BasaltForm::Organ)
            {
                const float arch = 1.0f - ClampF(rDist / (pitch * static_cast<float>(nx) * 0.72f), 0.0f, 1.0f);
                yTop = 2.2f + 2.5f * arch + 0.65f * noise.Fbm2(cx * 0.6f, cz * 0.6f, 2) + rng.Range(-0.25f, 0.45f);
                leanX = rng.Range(-0.14f, 0.14f) * params.FractureDensity;
                leanZ = rng.Range(-0.12f, 0.12f) * params.FractureDensity;
            }
            else if (form == BasaltForm::Rosette)
            {
                const float angle = std::atan2(cz, cx);
                yTop = 1.6f + 1.8f * std::max(0.0f, 1.0f - rDist * 0.32f) + rng.Range(-0.2f, 0.2f);
                leanX = std::cos(angle) * rDist * 0.42f;
                leanZ = std::sin(angle) * rDist * 0.42f;
            }
            else // Causeway
            {
                const float step = std::round((2.6f - 0.38f * cz + 0.55f * noise.Fbm2(cx * 0.45f, cz * 0.45f, 2)) / 0.38f);
                yTop = std::max(0.28f, step * 0.38f);
            }

            std::vector<float> joints;
            const float spacing = 0.55f + 0.45f * (1.0f - params.FractureDensity);
            for (float jy = yBottom + spacing * (0.4f + rng.Next()); jy < yTop - 0.2f; jy += spacing * rng.Range(0.7f, 1.3f))
                joints.push_back(jy);

            const float tone = rng.Range(0.80f, 1.22f);
            const float rust = weather * 0.42f * std::pow(rng.Next(), 2.2f);
            AppendHexColumn(app, cx, cz, yBottom, yTop, pitch * 0.49f, sides, segs,
                            leanX, leanZ, rng.Range(-0.12f, 0.12f), rng.Range(-0.12f, 0.12f),
                            rng.Range(-0.08f, 0.08f) * pitch, rng.Range(0.0f, kTwoPi),
                            weather, hasBevel, joints, tone, rust);
        }
    }

    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildHoodooFormation(const FormationBuildParams& params)
{
    const HoodooForm form = static_cast<HoodooForm>(params.Variant % static_cast<uint8_t>(HoodooForm::Count));
    const float erosion = ClampF(params.Process, 0.0f, 1.0f);
    const float strata = ClampF(params.StrataStrength, 0.0f, 1.0f);
    const int ringSegs = GridResForLod(params.Lod, 22, 14, 10);
    const int heightSegs = GridResForLod(params.Lod, 20, 14, 10);

    SeededStream rng(params.Seed, "hoodoo", "towers");
    RockNoise noise(static_cast<int32_t>(params.Seed) + 29);

    GeoloMeshData mesh;
    mesh.Rock = params.Rock;
    MeshAppender app{mesh};

    const int towerCount = (form == HoodooForm::Mushroom) ? 1 : (form == HoodooForm::Goblins ? 4 : 3);
    for (int ti = 0; ti < towerCount; ++ti)
    {
        const float tx = (towerCount == 1) ? 0.0f : (static_cast<float>(ti) - static_cast<float>(towerCount - 1) * 0.5f) * 1.95f + rng.Range(-0.22f, 0.22f);
        const float tz = (towerCount == 1) ? 0.0f : rng.Range(-0.65f, 0.65f);
        const float height = (form == HoodooForm::Goblins) ? rng.Range(2.1f, 2.9f)
                           : (form == HoodooForm::Mushroom ? 3.2f : rng.Range(3.6f, 5.2f));
        const float baseR = (form == HoodooForm::Mushroom) ? 0.85f : rng.Range(0.68f, 0.96f);
        const float phase = rng.Range(0.0f, 50.0f);
        const float leanX = rng.Range(-0.22f, 0.22f);
        const float leanZ = rng.Range(-0.18f, 0.18f);

        std::vector<std::vector<uint32_t>> rings;
        for (int sIdx = 0; sIdx <= heightSegs; ++sIdx)
        {
            const float s = static_cast<float>(sIdx) / static_cast<float>(heightSegs);
            const float y = -0.35f + s * (height + 0.35f);
            float prof = 1.0f;
            if (form == HoodooForm::Chimneys)
            {
                const float neck = Smoothstep(0.70f, 0.86f, s) * (1.0f - Smoothstep(0.86f, 0.98f, s));
                prof = MixF(1.42f, 0.44f, std::pow(s, 0.72f)) - 0.14f * neck + (s > 0.88f ? 0.32f * (1.0f - Smoothstep(0.92f, 1.0f, s)) : 0.0f);
            }
            else if (form == HoodooForm::Goblins)
            {
                const float head = std::exp(-std::pow((s - 0.74f) / 0.18f, 2.0f));
                prof = 0.68f - 0.20f * erosion + 0.58f * head + 0.36f * (1.0f - Smoothstep(0.0f, 0.40f, s));
            }
            else if (form == HoodooForm::Mushroom)
            {
                const float stem = MixF(1.1f, 0.46f - 0.16f * erosion, Smoothstep(0.0f, 0.55f, s));
                const float cap = 0.92f * Smoothstep(0.54f, 0.76f, s) * (1.0f - 0.34f * Smoothstep(0.84f, 1.0f, s));
                prof = stem + cap;
            }
            else // Spires
            {
                const float notch = std::exp(-std::pow((s - 0.46f) / 0.09f, 2.0f));
                prof = (1.12f - 0.30f * s) * (1.0f - notch * (0.14f + 0.22f * erosion));
            }

            // Shared horizontal bedding ledges across all towers.
            const float bedMod = std::sin(y * 5.2f);
            const float hardLedge = (bedMod > 0.35f) ? (strata * (0.09f + 0.11f * erosion) * bedMod)
                                                    : (strata * 0.05f * erosion * bedMod);
            const float ox = tx + leanX * s * s;
            const float oz = tz + leanZ * s * s;

            const bool isCap = (s > 0.82f);
            const float pr = isCap ? 1.24f : (bedMod > 0.35f ? 1.22f : 0.96f);
            const float pg = isCap ? 1.18f : (bedMod > 0.35f ? 1.16f : 0.82f);
            const float pb = isCap ? 1.08f : (bedMod > 0.35f ? 1.08f : 0.72f);

            std::vector<uint32_t> ring;
            ring.reserve(static_cast<std::size_t>(ringSegs));
            for (int k = 0; k < ringSegs; ++k)
            {
                const float a = kTwoPi * static_cast<float>(k) / static_cast<float>(ringSegs);
                const float cx = std::cos(a);
                const float cz = std::sin(a);
                const float gullies = 0.08f * std::fabs(std::sin(a * 4.0f + phase));
                const float n = 0.16f * noise.Fbm3(cx * 1.4f + phase, y * 1.1f, cz * 1.4f, 3);
                const float r = std::max(0.18f, baseR * prof * (1.0f + hardLedge + n - gullies));
                ring.push_back(app.AddVertex(ox + cx * r, y, oz + cz * r, pr, pg, pb));
            }
            rings.push_back(std::move(ring));
        }

        app.AddLoft(rings);
        const uint32_t botC = app.AddVertex(tx, -0.35f, tz, 0.85f, 0.76f, 0.68f);
        const uint32_t topC = app.AddVertex(tx + leanX, height + 0.08f, tz + leanZ, 1.25f, 1.18f, 1.08f);
        app.AddFan(rings.front(), botC, false);
        app.AddFan(rings.back(), topC, true);
    }

    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildArchFormation(const FormationBuildParams& params)
{
    const ArchForm form = static_cast<ArchForm>(params.Variant % static_cast<uint8_t>(ArchForm::Count));
    const float erosion = ClampF(params.Process, 0.0f, 1.0f);
    const float strata = ClampF(params.StrataStrength, 0.0f, 1.0f);
    const float frac = ClampF(params.FractureDensity, 0.0f, 1.0f);

    const float halfSpan = (form == ArchForm::Bridge) ? 5.6f : (form == ArchForm::SeaArch ? 5.0f : 4.8f);
    const float height = (form == ArchForm::Bridge) ? 5.4f : (form == ArchForm::SeaArch ? 5.2f : 4.6f);
    const float depth = (form == ArchForm::Bridge) ? 2.6f : (form == ArchForm::SeaArch ? 3.2f : 3.0f);
    const float vaultRatio = (form == ArchForm::Bridge) ? 0.72f : (form == ArchForm::SeaArch ? 0.62f : 0.56f);

    const int uSegs = GridResForLod(params.Lod, 28, 18, 12);
    const int vSegs = GridResForLod(params.Lod, 16, 12, 8);
    const RockNoise noise(static_cast<int32_t>(params.Seed) + 71);

    GeoloMeshData mesh;
    mesh.Rock = params.Rock;
    MeshAppender app{mesh};

    // Sweep a closed cross-section along the vaulted arch spine from left root (t=0) to right root (t=pi).
    std::vector<std::vector<uint32_t>> rings;
    rings.reserve(static_cast<std::size_t>(uSegs + 1));

    for (int iu = 0; iu <= uSegs; ++iu)
    {
        const float u = static_cast<float>(iu) / static_cast<float>(uSegs);
        const float ang = u * kPi; // pi -> 0 across span
        const float spineX = -std::cos(ang) * halfSpan * 0.76f;
        const float spineY = std::sin(ang) * height * 0.78f - 0.35f;

        const float rootFlare = 1.0f + 0.65f * std::pow(std::fabs(std::cos(ang)), 2.2f);
        const float crownThin = 1.0f - (0.36f + 0.24f * erosion) * std::sin(ang);
        const float radY = std::max(0.45f, height * (1.0f - vaultRatio) * 0.78f * crownThin + 0.25f * rootFlare);
        const float radZ = std::max(0.42f, depth * 0.44f * rootFlare);

        const float nxDir = -std::cos(ang);
        const float nyDir = std::sin(ang);

        std::vector<uint32_t> ring;
        ring.reserve(static_cast<std::size_t>(vSegs));
        for (int iv = 0; iv < vSegs; ++iv)
        {
            const float vAng = -kTwoPi * static_cast<float>(iv) / static_cast<float>(vSegs);
            const float cv = std::cos(vAng);
            const float sv = std::sin(vAng);
            float px = spineX + nxDir * cv * radY;
            float py = spineY + nyDir * cv * radY;
            float pz = sv * radZ;

            const float hBed = (form == ArchForm::Gate) ? ElbeBedHeight(px, py, pz)
                             : (form == ArchForm::SeaArch ? (py - 0.41f * px + 0.18f * pz) : SedimentHeight(px, py, pz));
            const float bulk = noise.Fbm3(px * 0.48f, py * 0.52f, pz * 0.56f, 3);
            const float bedGroove = strata * 0.14f * std::sin(hBed * 4.5f);
            const float seam = frac * 0.12f * (1.0f - Smoothstep(0.02f, 0.14f, noise.Worley2(px * 0.55f, hBed * 0.7f).F2 - noise.Worley2(px * 0.55f, hBed * 0.7f).F1));

            const float disp = (0.34f * bulk + bedGroove - seam * erosion);
            px += (nxDir * cv) * disp;
            py += (nyDir * cv) * disp;
            pz += sv * disp * 0.75f;
            if (iu == 0 || iu == uSegs)
                py = std::min(py, -0.35f);

            const float tone = ClampF(1.0f + 0.24f * bulk - 0.35f * seam, 0.45f, 1.4f);
            ring.push_back(app.AddVertex(px, py, pz, tone, tone, tone));
        }
        rings.push_back(std::move(ring));
    }

    app.AddLoft(rings);
    const uint32_t leftCap = app.AddVertex(-halfSpan * 0.76f, -0.42f, 0.0f, 0.7f, 0.7f, 0.7f);
    const uint32_t rightCap = app.AddVertex(halfSpan * 0.76f, -0.42f, 0.0f, 0.7f, 0.7f, 0.7f);
    app.AddFan(rings.front(), leftCap, false);
    app.AddFan(rings.back(), rightCap, true);

    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildConcretionFormation(const FormationBuildParams& params)
{
    const ConcretionForm form = static_cast<ConcretionForm>(params.Variant % static_cast<uint8_t>(ConcretionForm::Count));
    const float process = ClampF(params.Process, 0.0f, 1.0f);
    const int lonSegs = GridResForLod(params.Lod, 26, 18, 12);
    const int latSegs = GridResForLod(params.Lod, 16, 12, 8);
    const RockNoise noise(static_cast<int32_t>(params.Seed) + 43);

    GeoloMeshData mesh;
    mesh.Rock = params.Rock;
    MeshAppender app{mesh};

    const float rx = (form == ConcretionForm::Trovant) ? 1.15f : 0.95f;
    const float ry = 0.85f;
    const float rz = 0.95f;

    std::vector<std::vector<uint32_t>> rings;
    for (int il = latSegs - 1; il >= 1; --il)
    {
        const float phi = kPi * static_cast<float>(il) / static_cast<float>(latSegs);
        const float sy = std::cos(phi);
        const float sr = std::sin(phi);
        std::vector<uint32_t> ring;
        ring.reserve(static_cast<std::size_t>(lonSegs));
        for (int io = 0; io < lonSegs; ++io)
        {
            const float theta = kTwoPi * static_cast<float>(io) / static_cast<float>(lonSegs);
            const float dx = sr * std::cos(theta);
            const float dy = sy;
            const float dz = sr * std::sin(theta);

            float r = 1.0f + 0.09f * noise.Fbm3(dx * 2.2f, dy * 2.2f, dz * 2.2f, 3);
            float pr = 1.0f, pg = 1.0f, pb = 1.0f;

            if (form == ConcretionForm::Split)
            {
                const WorleySample w = noise.Worley3(dx * 2.4f, dy * 2.4f, dz * 2.4f);
                const float vein = 1.0f - Smoothstep(0.02f, 0.14f, w.F2 - w.F1);
                r += vein * (0.04f * process - 0.02f);
                if (dy > 0.12f)
                {
                    pr = MixF(0.95f, 1.55f, vein);
                    pg = MixF(0.88f, 1.44f, vein);
                    pb = MixF(0.76f, 1.16f, vein);
                }
            }
            else if (form == ConcretionForm::Trovant)
            {
                const float lobe = std::max(0.0f, std::sin(theta * 3.0f + dy * 1.4f)) *
                                   std::max(0.0f, std::cos(phi * 2.0f - 0.6f));
                r += process * 0.34f * lobe;
            }

            ring.push_back(app.AddVertex(dx * rx * r, dy * ry * r, dz * rz * r, pr, pg, pb));
        }
        rings.push_back(std::move(ring));
    }

    app.AddLoft(rings);
    const uint32_t botPole = app.AddVertex(0.0f, -ry, 0.0f, 0.85f, 0.82f, 0.78f);
    const uint32_t topPole = app.AddVertex(0.0f, ry, 0.0f, 1.0f, 1.0f, 1.0f);
    app.AddFan(rings.front(), botPole, false);
    app.AddFan(rings.back(), topPole, true);

    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildTsingyFormation(const FormationBuildParams& params)
{
    const TsingyForm form = static_cast<TsingyForm>(params.Variant % static_cast<uint8_t>(TsingyForm::Count));
    const float rain = ClampF(params.Process, 0.0f, 1.0f);
    const int ringSegs = GridResForLod(params.Lod, 16, 12, 8);
    const int heightSegs = GridResForLod(params.Lod, 10, 7, 5);
    SeededStream rng(params.Seed, "tsingy", "blades");
    RockNoise noise(static_cast<int32_t>(params.Seed) + 89);

    GeoloMeshData mesh;
    mesh.Rock = params.Rock;
    MeshAppender app{mesh};

    const int count = (form == TsingyForm::Blade) ? 2 : (form == TsingyForm::Maze ? 9 : 8);
    for (int i = 0; i < count; ++i)
    {
        float bx = 0.0f, bz = 0.0f;
        if (form == TsingyForm::Blade)
        {
            bx = (i == 0) ? -0.45f : 0.45f;
            bz = (i == 0) ? -0.15f : 0.15f;
        }
        else if (form == TsingyForm::Corridor)
        {
            const float side = (i % 2 == 0) ? -1.0f : 1.0f;
            bx = side * (1.25f + rng.Range(0.0f, 1.2f));
            bz = (static_cast<float>(i / 2) - 1.5f) * 1.35f + rng.Range(-0.25f, 0.25f);
        }
        else // Maze
        {
            bx = (static_cast<float>(i % 3) - 1.0f) * 1.55f + rng.Range(-0.32f, 0.32f);
            bz = (static_cast<float>(i / 3) - 1.0f) * 1.45f + rng.Range(-0.32f, 0.32f);
        }

        const float h = rng.Range(2.4f, 4.4f);
        const float w = rng.Range(0.55f, 0.92f);
        const float d = rng.Range(0.22f, 0.42f);
        const float yaw = rng.Range(-0.35f, 0.35f);
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        const float phase = rng.Range(0.0f, kTwoPi);

        std::vector<std::vector<uint32_t>> rings;
        for (int hs = 0; hs <= heightSegs; ++hs)
        {
            const float t = static_cast<float>(hs) / static_cast<float>(heightSegs);
            const float y = -0.35f + t * (h + 0.35f);
            const float taper = std::pow(1.0f - t * 0.88f, 0.75f + 0.45f * rain);
            std::vector<uint32_t> ring;
            ring.reserve(static_cast<std::size_t>(ringSegs));
            for (int k = 0; k < ringSegs; ++k)
            {
                const float a = kTwoPi * static_cast<float>(k) / static_cast<float>(ringSegs);
                const float flute = 1.0f - (0.18f + 0.20f * rain) * std::pow(std::fabs(std::sin(a * 5.0f + phase)), 1.5f);
                const float lx = std::cos(a) * w * taper * flute;
                const float lz = std::sin(a) * d * taper * flute;
                const float disp = 0.08f * noise.Fbm3(lx * 2.0f + bx, y * 1.2f, lz * 2.0f + bz, 2);
                const float px = bx + cy * (lx + disp) - sy * lz;
                const float pz = bz + sy * (lx + disp) + cy * lz;
                const float shade = 0.86f + 0.28f * t;
                ring.push_back(app.AddVertex(px, y, pz, shade, shade, shade * 1.04f));
            }
            rings.push_back(std::move(ring));
        }

        app.AddLoft(rings);
        const uint32_t botC = app.AddVertex(bx, -0.35f, bz, 0.75f, 0.75f, 0.78f);
        const uint32_t topC = app.AddVertex(bx, h + 0.14f, bz, 1.18f, 1.18f, 1.22f);
        app.AddFan(rings.front(), botC, false);
        app.AddFan(rings.back(), topC, true);
    }

    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildTufaFormation(const FormationBuildParams& params)
{
    const TufaForm form = static_cast<TufaForm>(params.Variant % static_cast<uint8_t>(TufaForm::Count));
    const float porosity = ClampF(params.Process, 0.0f, 1.0f);
    const float cell = (params.Lod == LodTier::Near) ? 0.11f : (params.Lod == LodTier::Mid ? 0.14f : 0.19f);

    std::array<float, 3> half{0.75f, 0.58f, 0.65f};
    if (form == TufaForm::Pillar)
        half = {0.46f, 0.98f, 0.44f};
    else if (form == TufaForm::Ledge)
        half = {1.05f, 0.34f, 0.72f};

    ScalarGrid3D grid{};
    grid.Cell = cell;
    grid.Nx = static_cast<int32_t>(std::ceil(half[0] * 2.6f / cell)) + 3;
    grid.Ny = static_cast<int32_t>(std::ceil(half[1] * 2.6f / cell)) + 3;
    grid.Nz = static_cast<int32_t>(std::ceil(half[2] * 2.6f / cell)) + 3;
    grid.OriginX = -static_cast<float>(grid.Nx - 1) * cell * 0.5f;
    grid.OriginY = -static_cast<float>(grid.Ny - 1) * cell * 0.5f;
    grid.OriginZ = -static_cast<float>(grid.Nz - 1) * cell * 0.5f;
    grid.Values.resize(static_cast<std::size_t>(grid.Nx) * grid.Ny * grid.Nz);

    const RockNoise noise(static_cast<int32_t>(params.Seed) + 131);
    std::size_t idx = 0u;
    for (int32_t z = 0; z < grid.Nz; ++z)
    {
        const float wz = grid.OriginZ + static_cast<float>(z) * cell;
        for (int32_t y = 0; y < grid.Ny; ++y)
        {
            const float wy = grid.OriginY + static_cast<float>(y) * cell;
            for (int32_t x = 0; x < grid.Nx; ++x)
            {
                const float wx = grid.OriginX + static_cast<float>(x) * cell;
                const float ell = std::sqrt(
                    std::pow(wx / half[0], 2.0f) +
                    std::pow(wy / half[1], 2.0f) +
                    std::pow(wz / half[2], 2.0f)) - 1.0f;
                const float crust = 0.24f * noise.Fbm3(wx * 2.2f, wy * 3.8f, wz * 2.2f, 3);
                const float pore = 0.14f * porosity * std::max(0.0f, noise.Fbm3(wx * 5.2f, wy * 5.2f, wz * 5.2f, 2));
                const float tier = 0.08f * params.StrataStrength * std::sin(wy * 11.0f);
                grid.Values[idx++] = ell * std::min({half[0], half[1], half[2]}) + crust + pore + tier;
            }
        }
    }

    GeoloMeshData mesh = ExtractMarchingTetrahedra(grid, params.Rock);
    RetainLargestComponent(mesh.Indices, mesh.VertexCount());
    CompactMesh(mesh);
    TaubinSmooth(mesh.Positions, mesh.Indices, 1, 0.45f, -0.35f);
    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildLandformFormation(const FormationBuildParams& params)
{
    const LandformVariant var = static_cast<LandformVariant>(params.Variant % static_cast<uint8_t>(LandformVariant::Count));
    const float erosion = ClampF(params.Process, 0.0f, 1.0f);
    const float strata = ClampF(params.StrataStrength, 0.0f, 1.0f);
    const float cell = (params.Lod == LodTier::Near) ? 0.22f : (params.Lod == LodTier::Mid ? 0.30f : 0.40f);

    std::array<float, 3> half{4.2f, 2.2f, 2.4f};
    if (var == LandformVariant::Pavement || var == LandformVariant::Potholes)
        half = {3.8f, 0.85f, 3.0f};
    else if (var == LandformVariant::Mesa)
        half = {5.0f, 2.4f, 3.4f};
    else if (var == LandformVariant::SeaStack)
        half = {2.2f, 3.2f, 2.2f};

    ScalarGrid3D grid{};
    grid.Cell = cell;
    grid.Nx = static_cast<int32_t>(std::ceil(half[0] * 2.4f / cell)) + 3;
    grid.Ny = static_cast<int32_t>(std::ceil(half[1] * 2.4f / cell)) + 3;
    grid.Nz = static_cast<int32_t>(std::ceil(half[2] * 2.4f / cell)) + 3;
    grid.OriginX = -static_cast<float>(grid.Nx - 1) * cell * 0.5f;
    grid.OriginY = -0.55f;
    grid.OriginZ = -static_cast<float>(grid.Nz - 1) * cell * 0.5f;
    grid.Values.resize(static_cast<std::size_t>(grid.Nx) * grid.Ny * grid.Nz);

    const RockNoise noise(static_cast<int32_t>(params.Seed) + 199);
    std::size_t idx = 0u;
    for (int32_t z = 0; z < grid.Nz; ++z)
    {
        const float wz = grid.OriginZ + static_cast<float>(z) * cell;
        for (int32_t y = 0; y < grid.Ny; ++y)
        {
            const float wy = grid.OriginY + static_cast<float>(y) * cell;
            for (int32_t x = 0; x < grid.Nx; ++x)
            {
                const float wx = grid.OriginX + static_cast<float>(x) * cell;
                const float broad = noise.Fbm3(wx * 0.55f, wy * 0.65f, wz * 0.55f, 3);
                float d = 1.0f;

                if (var == LandformVariant::Fold)
                {
                    const float foldY = wy - 0.85f * std::sin(wx * 0.65f);
                    const float dx = std::fabs(wx) - half[0] * 0.82f;
                    const float dy = std::fabs(wy - 1.3f) - 1.65f;
                    const float dz = std::fabs(wz) - half[2] * 0.72f;
                    d = SmoothMax(SmoothMax(dx, dy, 0.25f), dz, 0.18f) +
                        0.18f * broad + 0.11f * strata * std::sin(foldY * 5.2f);
                }
                else if (var == LandformVariant::Tafoni)
                {
                    const float dx = std::fabs(wx) - 2.8f;
                    const float dy = std::fabs(wy - 1.2f) - 1.5f;
                    const float dz = std::fabs(wz) - 1.5f;
                    const WorleySample w = noise.Worley3(wx * 1.35f, wy * 1.35f, wz * 1.35f);
                    const float cavity = std::max(0.0f, 0.42f - w.F1) * (0.65f + 0.65f * erosion);
                    d = SmoothMax(SmoothMax(dx, dy, 0.28f), dz, 0.20f) + 0.16f * broad + cavity;
                }
                else if (var == LandformVariant::GraniteTor)
                {
                    const float b1 = std::hypot(wx + 1.2f, wy - 0.7f, wz) - 1.35f;
                    const float b2 = std::hypot(wx - 1.1f, wy - 0.6f, wz + 0.3f) - 1.25f;
                    const float b3 = std::hypot(wx, wy - 1.9f, wz - 0.1f) - 1.15f;
                    d = SmoothMin(SmoothMin(b1, b2, 0.28f), b3, 0.28f) + 0.22f * broad;
                }
                else if (var == LandformVariant::Talus)
                {
                    const float headwall = SmoothMax(std::fabs(wx) - 3.6f, wz + 1.0f, 0.25f);
                    const float skirt = wy - (2.4f - 0.62f * (wz + 1.6f) + 0.32f * broad);
                    d = SmoothMin(SmoothMax(headwall, wy - 2.8f, 0.25f), skirt, 0.35f);
                    d = SmoothMax(d, std::fabs(wx) - 3.9f, 0.2f);
                    d = SmoothMax(d, std::fabs(wz) - 2.4f, 0.2f);
                }
                else if (var == LandformVariant::Pavement)
                {
                    const WorleySample w = noise.Worley2(wx * 0.85f, wz * 0.85f);
                    const float gryke = 1.0f - Smoothstep(0.03f, 0.12f, w.F2 - w.F1);
                    d = wy - (0.65f - 0.48f * gryke * (0.4f + 0.6f * erosion) + 0.08f * broad);
                    d = SmoothMax(d, std::fabs(wx) - 3.2f, 0.16f);
                    d = SmoothMax(d, std::fabs(wz) - 2.5f, 0.16f);
                }
                else if (var == LandformVariant::Mesa)
                {
                    const float capY = 2.65f;
                    const float rTop = std::hypot(wx * 0.68f, wz * 0.82f) - 1.85f;
                    const float slope = std::hypot(wx * 0.62f, wz * 0.72f) - (1.85f + std::max(0.0f, capY - wy) * (0.55f + 0.35f * erosion));
                    d = SmoothMax(wy - capY, SmoothMin(rTop, slope, 0.2f), 0.16f) + 0.20f * broad +
                        0.09f * strata * std::sin(wy * 5.0f);
                }
                else if (var == LandformVariant::SeaStack)
                {
                    const float r = std::hypot(wx, wz) - (1.25f - 0.16f * wy + 0.22f * erosion * std::exp(-wy * wy));
                    d = SmoothMax(r, wy - 4.4f, 0.25f) + 0.24f * broad;
                }
                else if (var == LandformVariant::RocheMoutonnee)
                {
                    const float slopeH = 1.8f * std::exp(-std::pow((wx + 0.6f) * 0.36f, 2.0f)) *
                                         (wx > 0.7f ? (1.0f - Smoothstep(0.7f, 1.3f, wx) * (0.6f + 0.3f * erosion)) : 1.0f);
                    const float groove = 0.08f * std::sin(wz * 5.5f + 0.4f * broad);
                    d = wy - (slopeH + groove + 0.12f * broad);
                    d = SmoothMax(d, std::fabs(wx) - 3.6f, 0.2f);
                    d = SmoothMax(d, std::fabs(wz) - 2.2f, 0.2f);
                }
                else // Potholes
                {
                    const WorleySample w = noise.Worley2(wx * 0.75f, wz * 0.75f);
                    const float pool = std::max(0.0f, 0.42f - w.F1) * (0.9f + 0.8f * erosion);
                    d = wy - (0.78f - pool + 0.09f * broad);
                    d = SmoothMax(d, std::fabs(wx) - 3.2f, 0.16f);
                    d = SmoothMax(d, std::fabs(wz) - 2.5f, 0.16f);
                }

                // Clamp bottom and domain borders to guarantee closed manifold.
                d = SmoothMax(d, -0.25f - wy, 0.12f);
                const float pad = cell * 1.4f;
                const float bx = std::min(wx - (grid.OriginX + pad),
                                          (grid.OriginX + static_cast<float>(grid.Nx - 1) * cell - pad) - wx);
                const float by = std::min(wy - (grid.OriginY + pad),
                                          (grid.OriginY + static_cast<float>(grid.Ny - 1) * cell - pad) - wy);
                const float bz = std::min(wz - (grid.OriginZ + pad),
                                          (grid.OriginZ + static_cast<float>(grid.Nz - 1) * cell - pad) - wz);
                const float margin = std::min({bx, by, bz});
                if (margin < 0.0f)
                    d = std::max(d, -margin + 0.05f);

                grid.Values[idx++] = d;
            }
        }
    }

    GeoloMeshData mesh = ExtractMarchingTetrahedra(grid, params.Rock);
    RetainLargestComponent(mesh.Indices, mesh.VertexCount());
    CompactMesh(mesh);
    TaubinSmooth(mesh.Positions, mesh.Indices, 1, 0.43f, -0.241f);
    ApplyScale(mesh, params.Scale);
    FinishGeoloMesh(mesh, params.Rock, 1.0f, true);
    return mesh;
}

GeoloMeshData BuildGeoloGeometry(const FormationBuildParams& params)
{
    switch (params.Mode)
    {
    case GeoloMode::Outcrop:
        return BuildBedrockOutcrop(params);
    case GeoloMode::Stone:
    {
        StoneBuildParams sp{};
        sp.Seed = params.Seed;
        sp.Id = "stone";
        sp.Rock = params.Rock;
        sp.Kind = static_cast<StoneKind>(params.Variant % static_cast<uint8_t>(StoneKind::Count));
        sp.Lod = params.Lod;
        sp.Size = {
            std::max(0.15f, params.Scale[0] * (sp.Kind == StoneKind::Menhir ? 0.8f : 1.4f)),
            std::max(0.12f, params.Scale[1] * (sp.Kind == StoneKind::Slab ? 0.42f : (sp.Kind == StoneKind::Menhir ? 2.1f : 0.85f))),
            std::max(0.15f, params.Scale[2] * 1.15f),
        };
        sp.Age = ClampF(params.Process, 0.0f, 1.0f);
        sp.Weathering = ClampF(params.Weathering, 0.0f, 1.0f);
        sp.Transport = ClampF(params.Transport, 0.0f, 1.0f);
        return BuildGeoloStone(sp);
    }
    case GeoloMode::GravelCluster:
    {
        GravelClusterParams gp{};
        gp.Seed = params.Seed;
        gp.Rock = params.Rock;
        gp.Lod = params.Lod;
        gp.Count = params.GravelCount;
        gp.Spread = params.GravelSpread;
        gp.Transport = ClampF(params.Transport, 0.0f, 1.0f);
        gp.Weathering = ClampF(params.Weathering, 0.0f, 1.0f);
        GeoloMeshData mesh = BuildGeoloGravelCluster(gp);
        ApplyScale(mesh, params.Scale);
        ComputeMeshBounds(mesh);
        return mesh;
    }
    case GeoloMode::Basalt:
        return BuildBasaltFormation(params);
    case GeoloMode::Hoodoo:
        return BuildHoodooFormation(params);
    case GeoloMode::Arch:
        return BuildArchFormation(params);
    case GeoloMode::Concretion:
        return BuildConcretionFormation(params);
    case GeoloMode::Tsingy:
        return BuildTsingyFormation(params);
    case GeoloMode::Tufa:
        return BuildTufaFormation(params);
    case GeoloMode::Landform:
        return BuildLandformFormation(params);
    case GeoloMode::Count:
        break;
    }
    return BuildBedrockOutcrop(params);
}

SurfaceTileData GenerateSurfaceTile(SurfaceType type, uint32_t size, int32_t seed)
{
    SurfaceTileData out{};
    out.Type = type;
    out.Size = std::clamp(size, 16u, 1024u);
    const auto specIdx = static_cast<std::size_t>(type);
    const SurfaceSpec& spec = kSurfaceSpecs[specIdx < kSurfaceSpecs.size() ? specIdx : 0u];
    out.TileMeters = spec.TileMeters;

    const std::size_t s = out.Size;
    const std::size_t len = s * s;
    out.Albedo.assign(len * 4u, 255u);
    out.NormalRoughness.assign(len * 4u, 255u);
    std::vector<float> height(len, 0.0f);

    constexpr std::size_t kLat = 256u;
    SeededStream latRng(static_cast<uint32_t>(seed), spec.Key, "matrix");
    std::vector<float> lattice(kLat * kLat);
    for (float& v : lattice)
        v = 2.0f * latRng.Next() - 1.0f;

    auto sampleLat = [&](float u, float v, int n, int m) -> float {
        const float x = u * static_cast<float>(n);
        const float y = v * static_cast<float>(m);
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const float fx = x - static_cast<float>(ix);
        const float fy = y - static_cast<float>(iy);
        const float sx = fx * fx * (3.0f - 2.0f * fx);
        const float sy = fy * fy * (3.0f - 2.0f * fy);
        const std::size_t l = static_cast<std::size_t>(ix & (n - 1));
        const std::size_t r = static_cast<std::size_t>((ix + 1) & (n - 1));
        const std::size_t t = static_cast<std::size_t>(iy & (m - 1)) * kLat;
        const std::size_t b = static_cast<std::size_t>((iy + 1) & (m - 1)) * kLat;
        return MixF(MixF(lattice[t + l], lattice[t + r], sx),
                    MixF(lattice[b + l], lattice[b + r], sx), sy);
    };

    SeededStream grainRng(static_cast<uint32_t>(seed), spec.Key, "grains");
    const float phase = grainRng.Next();
    const float offset = grainRng.Next();
    float hMin = 1e9f;
    float hMax = -1e9f;

    auto toByte = [](float v) -> uint8_t {
        return static_cast<uint8_t>(std::round(ClampF(v, 0.0f, 1.0f) * 255.0f));
    };

    for (std::size_t j = 0u; j < s; ++j)
    {
        for (std::size_t i = 0u; i < s; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(s);
            const float v = static_cast<float>(j) / static_cast<float>(s);
            const std::size_t k = j * s + i;
            const float broad = sampleLat(u + phase, v, 4, 4);
            const float drift = sampleLat(u, v + offset, 8, 8);
            const float mid = sampleLat(u + 0.021f * drift, v + 0.021f * broad, 16, 16);
            const float chip = sampleLat(u + 0.015f * mid + phase, v + 0.02f * drift, 64, 64);
            const float fine = sampleLat(u + 0.009f * chip, v + 0.006f * mid, 128, 128);
            const float sand = grainRng.Next() - 0.5f;
            const float matrix = 0.39f * broad + 0.29f * drift + 0.21f * mid + 0.11f * chip;
            const float grit = 0.45f * fine + 0.27f * chip + 0.63f * sand;

            float r = 0.3f, g = 0.3f, b = 0.3f, h = 0.0f, rough = 0.85f;
            switch (type)
            {
            case SurfaceType::Gneiss:
            {
                const float dip = v + 0.069f * sampleLat(u + phase, v, 2, 4) + 0.018f * drift + 0.008f * mid;
                const float seam = sampleLat(u, dip, 4, 32) + 0.41f * sampleLat(u, dip, 16, 128);
                const float light = Smoothstep(-0.4f, 0.51f, seam + 0.63f * matrix);
                const float mica = Smoothstep(0.24f, 0.76f, sampleLat(u + 0.63f, dip, 32, 128) + 0.4f * grit) * (1.0f - 0.68f * light);
                const float t = (0.115f + 0.233f * light) * (1.0f - 0.65f * mica);
                r = t * (1.0f + 0.19f * light); g = t * 1.01f; b = t * (1.09f - 0.17f * light);
                h = 2.2f * matrix + 0.73f * light - 0.48f * mica + 0.48f * grit;
                rough = 0.83f - 0.11f * mica;
                break;
            }
            case SurfaceType::Slate:
            {
                const float dip = v + 0.013f * broad + 0.004f * mid;
                const float plane = sampleLat(u + offset, dip, 4, 32) + 0.36f * sampleLat(u, dip, 16, 64);
                const float sheet = Smoothstep(0.0f, 0.13f, plane);
                const float lip = 1.0f - Smoothstep(0.0f, 0.12f, std::fabs(plane + 0.034f));
                const float oxide = Smoothstep(0.49f, 0.92f, mid * 0.63f + 0.36f * chip) * (0.24f + 0.54f * lip);
                const float t = 0.088f + 0.03f * sheet - 0.033f * lip;
                r = t * (0.84f + 0.89f * oxide); g = t * (1.0f + 0.23f * oxide); b = t * (1.23f - 0.45f * oxide);
                h = 1.35f * matrix + 1.6f * sheet - 0.82f * lip + 0.33f * grit;
                rough = 0.71f + 0.11f * lip;
                break;
            }
            case SurfaceType::Marble:
            {
                const float axis = v + u + 0.14f * broad + 0.045f * drift + 0.019f * mid;
                const float vein = sampleLat(u, axis, 4, 8) + 0.22f * mid + 0.095f * chip;
                const float trace = 1.0f - Smoothstep(0.004f, 0.065f, std::fabs(vein));
                const float haze = 1.0f - Smoothstep(0.013f, 0.41f, std::fabs(vein));
                const float t = 0.633f + 0.079f * matrix - 0.165f * haze - 0.255f * trace;
                r = t * (1.0f + 0.045f * mid); g = t * 1.005f; b = t * (0.978f + 0.09f * haze);
                h = 0.94f * matrix + 0.27f * grit - 0.38f * trace;
                rough = 0.625f + 0.12f * haze;
                break;
            }
            case SurfaceType::Feldspar:
            {
                const float crystals = sampleLat(u, v, 64, 64) + 0.46f * sampleLat(v - u, u + v, 32, 32) + 0.28f * fine;
                const float pink = Smoothstep(0.03f, 0.46f, crystals);
                const float mica = Smoothstep(0.19f, 0.62f, fine + 0.48f * chip) * (1.0f - 0.81f * pink);
                const float t = 0.26f * (1.0f - 0.82f * mica);
                r = t * (1.0f + 0.48f * pink); g = t * (1.0f - 0.08f * pink); b = t * (1.025f - 0.27f * pink);
                h = 1.38f * matrix + 0.46f * grit + 0.29f * pink - 0.72f * mica;
                rough = 0.77f - 0.09f * mica;
                break;
            }
            case SurfaceType::Dune:
            {
                const float bed = v + 0.038f * broad + 0.012f * drift;
                const float line = sampleLat(u, bed + std::sin((u + phase) * kTwoPi) * 0.046f, 4, 128);
                const float iron = Smoothstep(0.21f, 0.71f, line * 0.47f + drift * 0.41f + mid * 0.28f);
                const float t = 0.455f + 0.041f * line + 0.051f * matrix;
                r = t * 1.12f; g = t * (0.82f - 0.23f * iron); b = t * (0.56f - 0.25f * iron);
                h = 2.2f * matrix + 0.52f * line - 0.41f * iron + 0.51f * grit;
                rough = 0.88f + 0.08f * iron;
                break;
            }
            case SurfaceType::Travertine:
            {
                const float dip = v + 0.024f * broad + 0.007f * mid;
                const float band = sampleLat(u, dip, 4, 32) + 0.35f * sampleLat(u, dip, 8, 128);
                const float pit = Smoothstep(0.49f, 0.89f, sampleLat(u, dip, 64, 128) + 0.42f * band);
                const float t = (0.415f + 0.077f * band) * (1.0f - 0.72f * pit);
                r = t * 1.16f; g = t * (1.0f - 0.062f * band); b = t * (0.77f - 0.1f * band);
                h = 1.9f * matrix + 0.56f * band - 3.8f * pit + 0.27f * grit;
                rough = 0.79f + 0.16f * pit;
                break;
            }
            case SurfaceType::Lava:
            {
                const float pit = Smoothstep(0.35f, 0.82f, chip + 0.45f * fine + 0.2f * drift);
                const float rust = Smoothstep(0.32f, 0.68f, matrix + 0.36f * chip);
                const float t = (0.062f + 0.019f * mid) * (1.0f - 0.68f * pit);
                r = t * (1.0f + 0.71f * rust); g = t * (1.06f + 0.16f * rust); b = t * (1.11f - 0.32f * rust);
                h = 3.1f * matrix + 0.92f * grit - 3.6f * pit;
                rough = 0.82f + 0.135f * pit;
                break;
            }
            case SurfaceType::Conglomerate:
            {
                const float pebble = Smoothstep(0.20f, 0.58f, mid + 0.35f * drift);
                const float shade = 0.18f + 0.26f * std::fabs(chip);
                r = MixF(0.265f, shade * 1.12f, pebble);
                g = MixF(0.201f, shade * 0.96f, pebble);
                b = MixF(0.148f, shade * 0.86f, pebble);
                h = 3.0f * matrix + pebble * 2.8f + grit * (1.0f - 0.6f * pebble);
                rough = 0.93f - 0.18f * pebble;
                break;
            }
            case SurfaceType::Laterite:
            {
                const float iron = Smoothstep(-0.16f, 0.52f, matrix + 0.42f * chip);
                const float pit = Smoothstep(0.42f, 0.91f, mid + 0.42f * fine);
                const float t = (1.0f - 0.42f * iron) * (1.0f - 0.5f * pit);
                r = 0.37f * t; g = (0.147f - 0.066f * iron) * t; b = (0.066f - 0.027f * iron) * t;
                h = 3.4f * matrix - 3.4f * pit + 0.97f * grit;
                rough = 0.92f + 0.05f * pit;
                break;
            }
            case SurfaceType::Varnish:
            case SurfaceType::Count:
            {
                const float stain = sampleLat(u + drift * 0.039f, v + offset, 16, 4);
                const float film = Smoothstep(-0.16f, 0.27f, 0.87f * matrix + 0.38f * stain + 0.17f * chip);
                const float bed = sampleLat(u, v + 0.012f * drift, 8, 128);
                const float t = 1.0f + 0.14f * bed + 0.17f * mid;
                r = MixF(0.39f, 0.069f, film) * t;
                g = MixF(0.177f, 0.048f, film) * t;
                b = MixF(0.084f, 0.046f, film) * t;
                h = 3.5f * matrix + 0.55f * bed + 0.74f * grit + 0.29f * film;
                rough = 0.93f - 0.27f * film;
                break;
            }
            }

            const float val = 1.0f + 0.31f * matrix + 0.28f * grit;
            out.Albedo[k * 4u + 0u] = toByte(r * val);
            out.Albedo[k * 4u + 1u] = toByte(g * val);
            out.Albedo[k * 4u + 2u] = toByte(b * val);
            out.Albedo[k * 4u + 3u] = 255u;
            out.NormalRoughness[k * 4u + 2u] = toByte(rough + 0.057f * grit);
            height[k] = h;
            hMin = std::min(hMin, h);
            hMax = std::max(hMax, h);
        }
    }

    const float scale = static_cast<float>(s) / (2000.0f * out.TileMeters);
    const float hSpan = std::max(1e-5f, hMax - hMin);
    for (std::size_t j = 0u; j < s; ++j)
    {
        for (std::size_t i = 0u; i < s; ++i)
        {
            const std::size_t k = j * s + i;
            const float dx = (height[j * s + (i + s - 1u) % s] - height[j * s + (i + 1u) % s]) * scale;
            const float dy = (height[(k + len - s) % len] - height[(k + s) % len]) * scale;
            const float inv = 1.0f / std::sqrt(dx * dx + dy * dy + 1.0f);
            out.NormalRoughness[k * 4u + 0u] = toByte(0.5f + 0.5f * dx * inv);
            out.NormalRoughness[k * 4u + 1u] = toByte(0.5f + 0.5f * dy * inv);
            out.NormalRoughness[k * 4u + 3u] = toByte((height[k] - hMin) / hSpan);
        }
    }
    out.HeightRangeMeters = {hMin * 0.001f, hMax * 0.001f};
    return out;
}

} // namespace GameEngine::GeoloJs
