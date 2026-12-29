#include "WeedsMeshBuilder.h"

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Types/Fnv1a.h"
#include "WeedsCatalog.h"
#include "WeedsField.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace GameEngine::WeedsJs
{
namespace
{

constexpr float kGoldenAngle = 2.39996323f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;

uint64_t HashFloatBits(uint64_t h, float v) noexcept
{
    const float safe = std::isfinite(v) ? v : 0.0f;
    uint32_t bits = 0u;
    std::memcpy(&bits, &safe, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

float Sat(float x) noexcept
{
    return std::clamp(x, 0.0f, 1.0f);
}

float ComputeDryBlend(const Components::WeedsField& c) noexcept
{
    const float autumnDry = SeasonalDrying(static_cast<Season>(c.Season));
    const float ageStraw = Sat(c.Maturity * 1.4f - 0.55f) * 0.72f;
    return Sat(std::max(autumnDry, ageStraw + c.Drought * 0.65f));
}

Mathematics::Vector3 ApplyWindOffset(const Mathematics::Vector3& localPos,
                                     const Mathematics::Vector3& rootPos,
                                     float heightNorm,
                                     const WindState& wind,
                                     float flex,
                                     float lodging,
                                     float lodgingBearing) noexcept
{
    const float gust = wind.SampleGust(rootPos.x, rootPos.z, 0.14f, 1.0f);
    const Mathematics::Vector2 dir = wind.DirectionNormalized();
    const float strength = wind.Strength();
    const float bend = heightNorm * heightNorm * flex * strength * gust * 0.35f;
    const float lodgeBend = heightNorm * heightNorm * lodging * 0.45f;
    const float dx = dir.x * bend + std::cos(lodgingBearing) * lodgeBend;
    const float dz = dir.y * bend + std::sin(lodgingBearing) * lodgeBend;
    const float droop = (dx * dx + dz * dz) * 0.28f;
    return Mathematics::Vector3(localPos.x + dx, std::max(0.0f, localPos.y - droop), localPos.z + dz);
}

uint32_t PushVertex(Mesh& mesh,
                    const Mathematics::Vector3& pos,
                    const Mathematics::Vector3& normal,
                    float u,
                    float v,
                    const Mathematics::Vector3& tangent)
{
    Vertex vert{};
    vert.Position[0] = pos.x;
    vert.Position[1] = pos.y;
    vert.Position[2] = pos.z;

    const float nLen = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    const Mathematics::Vector3 n = (std::isfinite(nLen) && nLen > 1e-4f)
        ? Mathematics::Vector3(normal.x / nLen, normal.y / nLen, normal.z / nLen)
        : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    vert.Normal[0] = n.x;
    vert.Normal[1] = n.y;
    vert.Normal[2] = n.z;

    vert.TexCoords[0] = u;
    vert.TexCoords[1] = v;

    const float tLen = std::sqrt(tangent.x * tangent.x + tangent.y * tangent.y + tangent.z * tangent.z);
    const Mathematics::Vector3 t = (std::isfinite(tLen) && tLen > 1e-4f)
        ? Mathematics::Vector3(tangent.x / tLen, tangent.y / tLen, tangent.z / tLen)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    vert.Tangent[0] = t.x;
    vert.Tangent[1] = t.y;
    vert.Tangent[2] = t.z;
    vert.Tangent[3] = 1.0f;

    mesh.Vertices.push_back(vert);
    return static_cast<uint32_t>(mesh.Vertices.size() - 1u);
}

// Arched ribbon blade matching WeedsJS blades.js segment profile.
void AppendRibbonBlade(Mesh& mesh,
                       const Mathematics::Vector3& base,
                       const Mathematics::Vector3& rootWorld,
                       float azimuth,
                       float height,
                       float baseWidth,
                       float lean,
                       int32_t segments,
                       const WindState& wind,
                       float flex,
                       float lodging = 0.0f,
                       float lodgingBearing = 0.0f)
{
    const float dx = std::cos(azimuth);
    const float dz = std::sin(azimuth);
    const Mathematics::Vector3 side(-dz, 0.0f, dx);
    const Mathematics::Vector3 dir(dx, 0.0f, dz);
    const int32_t segs = std::max<int32_t>(1, segments);

    uint32_t prevL = 0u;
    uint32_t prevR = 0u;
    for (int32_t i = 0; i <= segs; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(segs);
        const float width = baseWidth * (1.0f - 0.85f * t * t);
        const float archOut = lean * height * t * t;
        const float archY = height * (t - 0.16f * lean * t * t * t);
        const Mathematics::Vector3 centerLocal(base.x + dx * archOut, base.y + std::max(0.0f, archY), base.z + dz * archOut);
        const Mathematics::Vector3 swayed = ApplyWindOffset(centerLocal, rootWorld, t, wind, flex, lodging, lodgingBearing);
        const Mathematics::Vector3 n(-dx * 0.45f, 0.88f, -dz * 0.45f);
        const uint32_t l = PushVertex(mesh, swayed - side * (width * 0.5f), n, 0.0f, t, dir);
        const uint32_t r = PushVertex(mesh, swayed + side * (width * 0.5f), n, 1.0f, t, dir);
        if (i > 0)
        {
            mesh.Indices.push_back(prevL);
            mesh.Indices.push_back(prevR);
            mesh.Indices.push_back(l);
            mesh.Indices.push_back(l);
            mesh.Indices.push_back(prevR);
            mesh.Indices.push_back(r);
        }
        prevL = l;
        prevR = r;
    }
}

void AppendTaperedTube(Mesh& mesh,
                       const std::vector<Mathematics::Vector3>& path,
                       const std::vector<float>& radii,
                       int32_t sides,
                       float vScale = 1.0f)
{
    if (path.size() < 2u || radii.size() != path.size() || sides < 3)
        return;

    const std::size_t ringVerts = static_cast<std::size_t>(sides) + 1u;
    std::vector<uint32_t> prevRing;
    prevRing.reserve(ringVerts);
    Mathematics::Vector3 refX(1.0f, 0.0f, 0.0f);

    for (std::size_t i = 0; i < path.size(); ++i)
    {
        const std::size_t lo = (i > 0u) ? (i - 1u) : 0u;
        const std::size_t hi = std::min(i + 1u, path.size() - 1u);
        Mathematics::Vector3 tangent = path[hi] - path[lo];
        const float tLen = std::sqrt(tangent.x * tangent.x + tangent.y * tangent.y + tangent.z * tangent.z);
        if (tLen > 1e-5f)
            tangent = tangent * (1.0f / tLen);
        else
            tangent = Mathematics::Vector3(0.0f, 1.0f, 0.0f);

        if (std::fabs(Mathematics::Vector3::Dot(refX, tangent)) > 0.96f)
            refX = Mathematics::Vector3(0.0f, 0.0f, 1.0f);
        refX = refX - tangent * Mathematics::Vector3::Dot(refX, tangent);
        const float xLen = std::sqrt(refX.x * refX.x + refX.y * refX.y + refX.z * refX.z);
        if (xLen > 1e-5f)
            refX = refX * (1.0f / xLen);
        const Mathematics::Vector3 refZ = Mathematics::Vector3::Cross(tangent, refX);

        const float r = std::max(0.001f, radii[i]);
        const float v = (static_cast<float>(i) / static_cast<float>(path.size() - 1u)) * vScale;
        std::vector<uint32_t> ring;
        ring.reserve(ringVerts);
        for (int32_t s = 0; s <= sides; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(sides);
            const float a = u * kTwoPi;
            const Mathematics::Vector3 n = refX * std::cos(a) + refZ * std::sin(a);
            ring.push_back(PushVertex(mesh, path[i] + n * r, n, u, v, tangent));
        }

        if (i > 0u)
        {
            for (int32_t s = 0; s < sides; ++s)
            {
                const uint32_t a0 = prevRing[static_cast<std::size_t>(s)];
                const uint32_t a1 = prevRing[static_cast<std::size_t>(s + 1)];
                const uint32_t b0 = ring[static_cast<std::size_t>(s)];
                const uint32_t b1 = ring[static_cast<std::size_t>(s + 1)];
                mesh.Indices.push_back(a0);
                mesh.Indices.push_back(a1);
                mesh.Indices.push_back(b0);
                mesh.Indices.push_back(b0);
                mesh.Indices.push_back(a1);
                mesh.Indices.push_back(b1);
            }
        }
        prevRing = std::move(ring);
    }
}

void AppendFlowerHead(Mesh& mesh,
                      const Mathematics::Vector3& center,
                      float radius,
                      int32_t petals,
                      float cupLift)
{
    const uint32_t hub = PushVertex(
        mesh, center, Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.5f, 0.5f,
        Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const int32_t count = std::max<int32_t>(4, petals);
    for (int32_t i = 0; i < count; ++i)
    {
        const float a0 = (static_cast<float>(i) / static_cast<float>(count)) * kTwoPi;
        const float a1 = ((static_cast<float>(i) + 0.72f) / static_cast<float>(count)) * kTwoPi;
        const float am = 0.5f * (a0 + a1);
        const Mathematics::Vector3 p0(center.x + std::cos(a0) * radius * 0.65f,
                                      center.y + cupLift * radius * 0.35f,
                                      center.z + std::sin(a0) * radius * 0.65f);
        const Mathematics::Vector3 p1(center.x + std::cos(am) * radius * 1.15f,
                                      center.y + cupLift * radius,
                                      center.z + std::sin(am) * radius * 1.15f);
        const Mathematics::Vector3 p2(center.x + std::cos(a1) * radius * 0.65f,
                                      center.y + cupLift * radius * 0.35f,
                                      center.z + std::sin(a1) * radius * 0.65f);
        const Mathematics::Vector3 n(std::cos(am) * 0.25f, 0.96f, std::sin(am) * 0.25f);
        const Mathematics::Vector3 t(-std::sin(am), 0.0f, std::cos(am));
        const uint32_t v0 = PushVertex(mesh, p0, n, 0.0f, 0.6f, t);
        const uint32_t v1 = PushVertex(mesh, p1, n, 0.5f, 1.0f, t);
        const uint32_t v2 = PushVertex(mesh, p2, n, 1.0f, 0.6f, t);
        mesh.Indices.push_back(hub);
        mesh.Indices.push_back(v0);
        mesh.Indices.push_back(v1);
        mesh.Indices.push_back(hub);
        mesh.Indices.push_back(v1);
        mesh.Indices.push_back(v2);
    }
}

void AppendMossDome(Mesh& mesh,
                    const Mathematics::Vector3& center,
                    float radius,
                    float height,
                    int32_t radialSegs)
{
    const int32_t segs = std::max<int32_t>(5, radialSegs);
    const uint32_t apex = PushVertex(
        mesh, Mathematics::Vector3(center.x, center.y + height, center.z),
        Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.5f, 0.5f,
        Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    std::vector<uint32_t> midRing;
    std::vector<uint32_t> baseRing;
    midRing.reserve(static_cast<std::size_t>(segs));
    baseRing.reserve(static_cast<std::size_t>(segs));
    for (int32_t i = 0; i < segs; ++i)
    {
        const float a = (static_cast<float>(i) / static_cast<float>(segs)) * kTwoPi;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        const float lobe = 0.85f + 0.15f * std::sin(a * 3.0f + center.x * 4.0f);
        const float rMid = radius * 0.62f * lobe;
        const float rBase = radius * lobe;
        const Mathematics::Vector3 nMid(ca * 0.45f, 0.89f, sa * 0.45f);
        const Mathematics::Vector3 nBase(ca * 0.85f, 0.52f, sa * 0.85f);
        const Mathematics::Vector3 t(-sa, 0.0f, ca);
        midRing.push_back(PushVertex(
            mesh, Mathematics::Vector3(center.x + ca * rMid, center.y + height * 0.68f, center.z + sa * rMid),
            nMid, 0.5f + 0.3f * ca, 0.5f + 0.3f * sa, t));
        baseRing.push_back(PushVertex(
            mesh, Mathematics::Vector3(center.x + ca * rBase, center.y, center.z + sa * rBase),
            nBase, 0.5f + 0.5f * ca, 0.5f + 0.5f * sa, t));
    }
    for (int32_t i = 0; i < segs; ++i)
    {
        const int32_t next = (i + 1) % segs;
        mesh.Indices.push_back(apex);
        mesh.Indices.push_back(midRing[static_cast<std::size_t>(i)]);
        mesh.Indices.push_back(midRing[static_cast<std::size_t>(next)]);
        mesh.Indices.push_back(midRing[static_cast<std::size_t>(i)]);
        mesh.Indices.push_back(baseRing[static_cast<std::size_t>(i)]);
        mesh.Indices.push_back(baseRing[static_cast<std::size_t>(next)]);
        mesh.Indices.push_back(midRing[static_cast<std::size_t>(i)]);
        mesh.Indices.push_back(baseRing[static_cast<std::size_t>(next)]);
        mesh.Indices.push_back(midRing[static_cast<std::size_t>(next)]);
    }
}

void AppendBoxBar(Mesh& mesh,
                  const Mathematics::Vector3& center,
                  float hx, float hy, float hz)
{
    const std::array<Mathematics::Vector3, 8> corners = {{
        {center.x - hx, center.y - hy, center.z - hz},
        {center.x + hx, center.y - hy, center.z - hz},
        {center.x + hx, center.y + hy, center.z - hz},
        {center.x - hx, center.y + hy, center.z - hz},
        {center.x - hx, center.y - hy, center.z + hz},
        {center.x + hx, center.y - hy, center.z + hz},
        {center.x + hx, center.y + hy, center.z + hz},
        {center.x - hx, center.y + hy, center.z + hz},
    }};
    auto quad = [&](int a, int b, int c, int d,
                    const Mathematics::Vector3& n,
                    const Mathematics::Vector3& t) {
        const uint32_t v0 = PushVertex(mesh, corners[a], n, 0.0f, 0.0f, t);
        const uint32_t v1 = PushVertex(mesh, corners[b], n, 1.0f, 0.0f, t);
        const uint32_t v2 = PushVertex(mesh, corners[c], n, 1.0f, 1.0f, t);
        const uint32_t v3 = PushVertex(mesh, corners[d], n, 0.0f, 1.0f, t);
        mesh.Indices.push_back(v0);
        mesh.Indices.push_back(v1);
        mesh.Indices.push_back(v2);
        mesh.Indices.push_back(v0);
        mesh.Indices.push_back(v2);
        mesh.Indices.push_back(v3);
    };
    quad(0, 1, 2, 3, {0, 0, -1}, {1, 0, 0});
    quad(5, 4, 7, 6, {0, 0, 1}, {-1, 0, 0});
    quad(4, 0, 3, 7, {-1, 0, 0}, {0, 0, -1});
    quad(1, 5, 6, 2, {1, 0, 0}, {0, 0, 1});
    quad(3, 2, 6, 7, {0, 1, 0}, {1, 0, 0});
    quad(4, 5, 1, 0, {0, -1, 0}, {1, 0, 0});
}

FieldPlacementParams MakePlacementParams(const Components::WeedsField& c) noexcept
{
    FieldPlacementParams p{};
    p.Seed = c.Seed;
    p.Mode = static_cast<FieldMode>(c.Mode);
    p.Grass = static_cast<GrassStyle>(c.GrassStyle);
    p.SpeciesIndex = c.SpeciesIndex;
    p.Training = static_cast<VineyardTraining>(c.Training);
    p.Cultivation = static_cast<CultivationStyle>(c.Cultivation);
    p.Surface = static_cast<SurfaceKind>(c.SurfaceKind);
    p.Extent = c.Extent;
    p.RowSpacing = c.RowSpacing;
    p.Spacing = c.Spacing;
    p.Jitter = c.Jitter;
    p.Clumping = c.Clumping;
    p.FlowerDensity = c.FlowerDensity;
    p.MaxInstances = c.MaxInstances;
    return p;
}

WindState MakeWindState(const Components::WeedsField& c) noexcept
{
    WindState w{};
    w.VelX = c.WindX;
    w.VelZ = c.WindZ;
    w.GustScale = c.GustStrength;
    w.OffsetX = 2.0f * c.WindX * c.WindTime;
    w.OffsetZ = 2.0f * c.WindZ * c.WindTime;
    return w;
}

void ChooseMaterial(const Components::WeedsField& c,
                    Mathematics::Vector4& outColor,
                    float& outRoughness,
                    float& outMetallic,
                    bool& outFoliage) noexcept
{
    const float dry = ComputeDryBlend(c);
    RgbColor fresh{};
    RgbColor dryCol{};
    float wetDarken = 1.0f - c.Wetness * 0.24f;
    outMetallic = 0.0f;
    outFoliage = true;

    switch (static_cast<FieldMode>(c.Mode))
    {
    case FieldMode::Grass:
    {
        const PlantProfile& prof = GetGrassProfile(static_cast<GrassStyle>(c.GrassStyle));
        fresh = RgbColor::FromHex(prof.FreshHex);
        dryCol = RgbColor::FromHex(prof.DryHex);
        outRoughness = std::max(0.32f, 0.85f - c.Wetness * 0.42f);
        break;
    }
    case FieldMode::RowCrop:
    {
        const PlantProfile& prof = GetPlantProfileByIndex(c.SpeciesIndex);
        fresh = RgbColor::FromHex(prof.FreshHex);
        dryCol = RgbColor::FromHex(prof.DryHex);
        outRoughness = std::max(0.35f, 0.86f - c.Wetness * 0.40f);
        break;
    }
    case FieldMode::Vineyard:
    {
        fresh = RgbColor::FromHex(0x3B6E2Au);
        dryCol = RgbColor::FromHex(0xD58C29u);
        outRoughness = std::max(0.34f, 0.80f - c.Wetness * 0.36f);
        break;
    }
    case FieldMode::Wildflowers:
    {
        fresh = RgbColor::FromHex(0x528036u);
        dryCol = RgbColor::FromHex(0xB89B54u);
        outRoughness = std::max(0.36f, 0.84f - c.Wetness * 0.38f);
        break;
    }
    case FieldMode::TallGrass:
    {
        const PlantProfile* prof = FindPlantProfile(c.SpeciesIndex % 2 == 0 ? "hay" : "reeds");
        fresh = RgbColor::FromHex(prof ? prof->FreshHex : 0x689244u);
        dryCol = RgbColor::FromHex(prof ? prof->DryHex : 0xC9A45Bu);
        outRoughness = std::max(0.38f, 0.86f - c.Wetness * 0.38f);
        break;
    }
    case FieldMode::SurfaceCover:
    default:
    {
        const SurfaceProfile& sp = GetSurfaceProfile(static_cast<SurfaceKind>(c.SurfaceKind));
        fresh = RgbColor::FromHex(sp.HighHex).Lerp(RgbColor::FromHex(sp.LowHex), 0.35f);
        dryCol = RgbColor::FromHex(sp.DryHex);
        outRoughness = std::max(0.45f, 0.92f - c.Wetness * 0.35f);
        outFoliage = false;
        break;
    }
    }

    const RgbColor blended = fresh.Lerp(dryCol, dry);
    outColor = Mathematics::Vector4(
        std::clamp(blended.R * wetDarken, 0.02f, 1.0f),
        std::clamp(blended.G * wetDarken, 0.02f, 1.0f),
        std::clamp(blended.B * wetDarken, 0.02f, 1.0f),
        1.0f);
}

void BuildGrassGeometry(Mesh& mesh,
                        const Components::WeedsField& c,
                        const std::vector<PlantPlacement>& placements,
                        const WindState& wind)
{
    const PlantProfile& prof = GetGrassProfile(static_cast<GrassStyle>(c.GrassStyle));
    const float baseH = prof.Height * c.HeightScale;
    const float cut = (c.GrassStyle == static_cast<uint8_t>(GrassStyle::Lawn))
        ? std::max(0.02f, c.CutHeight)
        : c.CutHeight;
    const float h = cut + (baseH - cut) * c.Growth;
    const float bladeW = (c.GrassStyle == static_cast<uint8_t>(GrassStyle::Painterly))
        ? 0.036f
        : (c.GrassStyle == static_cast<uint8_t>(GrassStyle::Lawn) ? 0.016f : 0.022f);
    const int32_t bladesPerClump = 7; // Exact upstream WeedsJS ribbon count.
    const int32_t segs = (c.Growth < 0.35f) ? 2 : 3;

    for (const PlantPlacement& p : placements)
    {
        for (int32_t b = 0; b < bladesPerClump; ++b)
        {
            const float az = p.YawRad + static_cast<float>(b) * kGoldenAngle;
            const bool isPanicle = (b == 6 && prof.SeedHeads > 0.0f && c.Growth > 0.55f);
            const float bh = h * p.HeightScale * (isPanicle ? 1.24f : (0.78f + 0.14f * static_cast<float>(b % 3)));
            const float lean = (isPanicle ? 0.22f : 0.35f) + 0.12f * p.AgeBias;
            const Mathematics::Vector3 offset(std::cos(az) * 0.025f * p.WidthScale, 0.0f, std::sin(az) * 0.025f * p.WidthScale);
            AppendRibbonBlade(mesh, p.Position + offset, p.Position, az, bh, bladeW * p.WidthScale, lean, segs, wind, prof.Flex);
        }
    }
}

void BuildRowCropGeometry(Mesh& mesh,
                          const Components::WeedsField& c,
                          const std::vector<PlantPlacement>& placements,
                          const WindState& wind)
{
    const PlantProfile& prof = GetPlantProfileByIndex(c.SpeciesIndex);
    const float seasonKeep = IsSpeciesInSeason(prof, static_cast<Season>(c.Season)) ? 1.0f : 0.28f;
    const float stemH = std::max(0.08f, prof.Height * c.HeightScale * (0.18f + 0.82f * c.Growth) * seasonKeep);
    const float stemR = std::clamp(stemH * 0.015f, 0.006f, 0.026f);

    for (const PlantPlacement& p : placements)
    {
        const float h = stemH * p.HeightScale;
        const Mathematics::Vector3 tipLocal(0.0f, h, 0.0f);
        const Mathematics::Vector3 midLocal(0.0f, h * 0.52f, 0.0f);
        const Mathematics::Vector3 mid = ApplyWindOffset(midLocal, p.Position, 0.52f, wind, prof.Flex, p.Lodging, p.LodgingBearingRad);
        const Mathematics::Vector3 tip = ApplyWindOffset(tipLocal, p.Position, 1.0f, wind, prof.Flex, p.Lodging, p.LodgingBearingRad);

        AppendTaperedTube(mesh, {p.Position, mid, tip}, {stemR, stemR * 0.78f, stemR * 0.35f}, 4);

        // Paired leaves along the stalk.
        for (int32_t i = 0; i < 3; ++i)
        {
            const float f = 0.28f + 0.24f * static_cast<float>(i);
            const Mathematics::Vector3 anchor = p.Position * (1.0f - f) + tip * f;
            const float az = p.YawRad + static_cast<float>(i) * kGoldenAngle;
            AppendRibbonBlade(mesh, anchor, p.Position, az, h * 0.36f, stemR * 4.5f, 0.65f, 2, wind, prof.Flex * 0.7f, p.Lodging, p.LodgingBearingRad);
        }

        // Bloom head or grain ear at maturity.
        if (prof.Blooms && c.Maturity > 0.2f && c.Growth > 0.45f)
        {
            AppendFlowerHead(mesh, tip, std::clamp(h * 0.14f, 0.04f, 0.22f), 6, 0.25f);
        }
        else if (c.Maturity > 0.15f && c.Growth > 0.4f)
        {
            const Mathematics::Vector3 earTip = tip + Mathematics::Vector3(0.0f, h * 0.16f, 0.0f);
            AppendTaperedTube(mesh, {tip, earTip}, {stemR * 1.65f, stemR * 0.55f}, 4);
        }
    }
}

void BuildVineyardGeometry(Mesh& mesh,
                           const Components::WeedsField& c,
                           const std::vector<PlantPlacement>& placements,
                           const WindState& wind)
{
    const auto training = static_cast<VineyardTraining>(c.Training);
    const VineyardLayoutResult layout = ComputeVineyardLayout(training, c.RowSpacing, c.Spacing, 1.0f);
    const float hScale = c.HeightScale;
    const float headY = layout.HeadHeight * hScale;
    const float postY = layout.PostHeight * hScale;
    const float tiltSin = std::sin(layout.LyreTiltRad);
    const bool showLeaves = (c.Season != static_cast<uint8_t>(Season::Winter)) && (c.Growth > 0.12f);

    // Track row X positions so we can run trellis wires along each row.
    std::vector<float> rowXs;
    for (const PlantPlacement& p : placements)
    {
        if (std::none_of(rowXs.begin(), rowXs.end(), [&](float rx) { return std::fabs(rx - p.Position.x) < 0.05f; }))
            rowXs.push_back(p.Position.x);
    }

    for (float rx : rowXs)
    {
        const float halfZ = c.Extent;
        if (training == VineyardTraining::Lyre)
        {
            const float spread = (postY - headY) * tiltSin;
            AppendBoxBar(mesh, Mathematics::Vector3(rx - spread, headY + 0.12f, 0.0f), 0.012f, 0.012f, halfZ);
            AppendBoxBar(mesh, Mathematics::Vector3(rx + spread, headY + 0.12f, 0.0f), 0.012f, 0.012f, halfZ);
            AppendBoxBar(mesh, Mathematics::Vector3(rx - spread, postY * 0.88f, 0.0f), 0.010f, 0.010f, halfZ);
            AppendBoxBar(mesh, Mathematics::Vector3(rx + spread, postY * 0.88f, 0.0f), 0.010f, 0.010f, halfZ);
        }
        else
        {
            AppendBoxBar(mesh, Mathematics::Vector3(rx, headY, 0.0f), 0.012f, 0.012f, halfZ);
            AppendBoxBar(mesh, Mathematics::Vector3(rx, postY * 0.72f, 0.0f), 0.010f, 0.010f, halfZ);
            AppendBoxBar(mesh, Mathematics::Vector3(rx, postY * 0.94f, 0.0f), 0.010f, 0.010f, halfZ);
        }
    }

    for (const PlantPlacement& p : placements)
    {
        if (p.Kind == PlacementKind::VinePost)
        {
            const Mathematics::Vector3 base = p.Position;
            AppendBoxBar(mesh, Mathematics::Vector3(base.x, postY * 0.5f, base.z), 0.04f, postY * 0.5f, 0.04f);
            if (training == VineyardTraining::Lyre)
            {
                const float spread = (postY - headY) * tiltSin;
                AppendTaperedTube(mesh,
                                  {{base.x, headY, base.z}, {base.x - spread, postY, base.z}},
                                  {0.028f, 0.020f}, 4);
                AppendTaperedTube(mesh,
                                  {{base.x, headY, base.z}, {base.x + spread, postY, base.z}},
                                  {0.028f, 0.020f}, 4);
            }
            continue;
        }

        // Curved vine trunk up to the head height.
        const Mathematics::Vector3 root = p.Position;
        const float crook = (p.AgeBias - 0.5f) * 0.09f;
        const Mathematics::Vector3 mid(root.x + crook, headY * 0.52f, root.z + crook * 0.6f);
        const Mathematics::Vector3 head(root.x, headY, root.z);
        AppendTaperedTube(mesh, {root, mid, head}, {0.036f, 0.028f, 0.022f}, 5);

        auto buildArm = [&](float armDirZ, float armSpreadX) {
            const float armLen = layout.Spacing * 0.48f;
            const Mathematics::Vector3 arch(
                root.x + armSpreadX * 0.55f,
                headY + 0.16f * hScale,
                root.z + armDirZ * armLen * 0.48f);
            const Mathematics::Vector3 tip(
                root.x + armSpreadX,
                headY + 0.04f * hScale,
                root.z + armDirZ * armLen);
            AppendTaperedTube(mesh, {head, arch, tip}, {0.016f, 0.012f, 0.008f}, 4);

            if (!showLeaves)
                return;

            // Vertical shoots & grapevine foliage along the cane.
            const int32_t shoots = 3;
            for (int32_t s = 0; s < shoots; ++s)
            {
                const float f = 0.25f + 0.30f * static_cast<float>(s);
                const Mathematics::Vector3 node(
                    root.x + armSpreadX * f,
                    headY + 0.12f * hScale * std::sin(f * kPi),
                    root.z + armDirZ * armLen * f);
                const float shootH = (0.45f + 0.35f * c.Growth) * hScale;
                const Mathematics::Vector3 sTip = ApplyWindOffset(
                    Mathematics::Vector3(node.x + armSpreadX * 0.25f, node.y + shootH, node.z),
                    root, 1.0f, wind, 0.14f, 0.0f, 0.0f);
                AppendTaperedTube(mesh, {node, sTip}, {0.008f, 0.004f}, 3);
                for (int32_t l = 0; l < 3; ++l)
                {
                    const float lf = 0.35f + 0.28f * static_cast<float>(l);
                    const Mathematics::Vector3 lp = node * (1.0f - lf) + sTip * lf;
                    const float az = p.YawRad + static_cast<float>(s * 3 + l) * kGoldenAngle;
                    AppendRibbonBlade(mesh, lp, root, az, 0.18f * hScale, 0.12f * hScale, 0.55f, 1, wind, 0.16f);
                }
                if (c.Maturity > 0.35f && c.Growth > 0.43f)
                {
                    const Mathematics::Vector3 clusterPos(node.x, node.y - 0.06f, node.z);
                    AppendMossDome(mesh, clusterPos, 0.055f, 0.11f, 5);
                }
            }
        };

        if (training == VineyardTraining::SingleArch)
        {
            const float sign = (p.YawRad > kPi * 0.5f) ? 1.0f : -1.0f;
            buildArm(sign, 0.0f);
        }
        else if (training == VineyardTraining::DoubleArch)
        {
            buildArm(1.0f, 0.0f);
            buildArm(-1.0f, 0.0f);
        }
        else // Lyre: open V on both sides of the row.
        {
            const float sideSpread = (postY - headY) * tiltSin * 0.85f;
            buildArm(1.0f, sideSpread);
            buildArm(-1.0f, -sideSpread);
        }
    }
}

void BuildWildflowerGeometry(Mesh& mesh,
                             const Components::WeedsField& c,
                             const std::vector<PlantPlacement>& placements,
                             const WindState& wind)
{
    for (const PlantPlacement& p : placements)
    {
        const char* id = (p.Kind == PlacementKind::Poppy)
            ? "poppy"
            : (p.Kind == PlacementKind::Cornflower ? "cornflower" : "chamomile");
        const PlantProfile* prof = FindPlantProfile(id);
        const float baseH = (prof ? prof->Height : 0.65f) * c.HeightScale * p.HeightScale;
        const float h = baseH * (0.20f + 0.80f * c.Growth);
        const float flex = prof ? prof->Flex : 0.37f;

        const Mathematics::Vector3 tipLocal(0.0f, h, 0.0f);
        const Mathematics::Vector3 mid = ApplyWindOffset(Mathematics::Vector3(0.0f, h * 0.55f, 0.0f), p.Position, 0.55f, wind, flex, 0.0f, 0.0f);
        const Mathematics::Vector3 tip = ApplyWindOffset(tipLocal, p.Position, 1.0f, wind, flex, 0.0f, 0.0f);
        AppendTaperedTube(mesh, {p.Position, mid, tip}, {0.008f, 0.006f, 0.0035f}, 4);

        for (int32_t i = 0; i < 3; ++i)
        {
            const float az = p.YawRad + static_cast<float>(i) * kGoldenAngle;
            AppendRibbonBlade(mesh, p.Position, p.Position, az, h * 0.35f, 0.032f, 0.58f, 2, wind, flex * 0.5f);
        }

        if (c.Growth > 0.35f && c.Season != static_cast<uint8_t>(Season::Winter))
        {
            const int32_t petals = (p.Kind == PlacementKind::Poppy) ? 5 : (p.Kind == PlacementKind::Cornflower ? 7 : 8);
            const float radius = (p.Kind == PlacementKind::Poppy) ? 0.068f : 0.052f;
            AppendFlowerHead(mesh, tip, radius * c.HeightScale, petals, 0.28f);
        }
    }
}

void BuildTallGrassGeometry(Mesh& mesh,
                            const Components::WeedsField& c,
                            const std::vector<PlantPlacement>& placements,
                            const WindState& wind)
{
    const bool isReed = (c.SpeciesIndex % 2 != 0);
    const PlantProfile* prof = FindPlantProfile(isReed ? "reeds" : "hay");
    const float baseH = (prof ? prof->Height : 1.0f) * c.HeightScale * (0.20f + 0.80f * c.Growth);
    const float flex = prof ? prof->Flex : 0.42f;

    for (const PlantPlacement& p : placements)
    {
        const float h = baseH * p.HeightScale;
        const Mathematics::Vector3 mid = ApplyWindOffset(Mathematics::Vector3(0.0f, h * 0.5f, 0.0f), p.Position, 0.5f, wind, flex, 0.0f, 0.0f);
        const Mathematics::Vector3 tip = ApplyWindOffset(Mathematics::Vector3(0.0f, h, 0.0f), p.Position, 1.0f, wind, flex, 0.0f, 0.0f);
        AppendTaperedTube(mesh, {p.Position, mid, tip}, {isReed ? 0.014f : 0.006f, 0.009f, 0.003f}, 4);

        const int32_t blades = isReed ? 5 : 3;
        for (int32_t i = 0; i < blades; ++i)
        {
            const float f = 0.16f + 0.14f * static_cast<float>(i);
            const Mathematics::Vector3 anchor = p.Position * (1.0f - f) + tip * f;
            const float az = p.YawRad + static_cast<float>(i) * kPi + 0.35f;
            AppendRibbonBlade(mesh, anchor, p.Position, az, h * 0.38f, isReed ? 0.044f : 0.024f, 0.52f, 2, wind, flex * 0.8f);
        }

        // Plume / spike head.
        const Mathematics::Vector3 plumeEnd = tip + Mathematics::Vector3(std::cos(p.YawRad) * 0.04f, h * 0.18f, std::sin(p.YawRad) * 0.04f);
        AppendTaperedTube(mesh, {tip, plumeEnd}, {isReed ? 0.026f : 0.014f, 0.005f}, 4);
    }
}

void BuildSurfaceCoverGeometry(Mesh& mesh,
                               const Components::WeedsField& c,
                               const std::vector<PlantPlacement>& placements)
{
    const SurfaceProfile& sp = GetSurfaceProfile(static_cast<SurfaceKind>(c.SurfaceKind));
    const float hScale = std::max(0.005f, sp.Height * c.HeightScale * (2.5f + 2.5f * c.Growth));
    const bool isCrust = (c.SurfaceKind == static_cast<uint8_t>(SurfaceKind::SilverLichen) ||
                          c.SurfaceKind == static_cast<uint8_t>(SurfaceKind::GoldenLichen));

    for (const PlantPlacement& p : placements)
    {
        const float r = (isCrust ? 0.22f : 0.14f) * p.WidthScale;
        const float h = hScale * p.HeightScale * (isCrust ? 0.35f : 1.0f);
        AppendMossDome(mesh, p.Position, r, h, isCrust ? 7 : 6);
    }
}

} // namespace

uint64_t HashWeedsField(const Components::WeedsField& comp) noexcept
{
    Components::WeedsField c = comp;
    SanitizeWeedsField(c);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, c.Seed);
    h = Hashing::HashCombine(h, c.Mode);
    h = Hashing::HashCombine(h, c.GrassStyle);
    h = Hashing::HashCombine(h, c.Training);
    h = Hashing::HashCombine(h, c.Season);
    h = Hashing::HashCombine(h, c.Cultivation);
    h = Hashing::HashCombine(h, c.SurfaceKind);
    h = Hashing::HashCombine(h, c.CastsShadows);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(c.SpeciesIndex));
    h = Hashing::HashCombine(h, static_cast<uint64_t>(c.MaxInstances));
    h = HashFloatBits(h, c.Extent);
    h = HashFloatBits(h, c.RowSpacing);
    h = HashFloatBits(h, c.Spacing);
    h = HashFloatBits(h, c.HeightScale);
    h = HashFloatBits(h, c.Jitter);
    h = HashFloatBits(h, c.Growth);
    h = HashFloatBits(h, c.Maturity);
    h = HashFloatBits(h, c.Wetness);
    h = HashFloatBits(h, c.Drought);
    h = HashFloatBits(h, c.CutHeight);
    h = HashFloatBits(h, c.Clumping);
    h = HashFloatBits(h, c.FlowerDensity);
    h = HashFloatBits(h, c.WindX);
    h = HashFloatBits(h, c.WindZ);
    h = HashFloatBits(h, c.GustStrength);
    h = HashFloatBits(h, c.WindTime);
    h = Hashing::HashCombine(h, c.Revision);
    return h == 0u ? 1u : h;
}

WeedsFieldMetrics EvaluateWeedsMetrics(const Components::WeedsField& comp)
{
    Components::WeedsField c = comp;
    SanitizeWeedsField(c);
    const std::vector<PlantPlacement> placements = GenerateFieldPlacements(MakePlacementParams(c));
    const WindState wind = MakeWindState(c);

    WeedsFieldMetrics m{};
    m.InstanceCount = static_cast<int32_t>(placements.size());
    float gustSum = 0.0f;
    for (const auto& p : placements)
    {
        if (p.Kind == PlacementKind::VinePost)
            ++m.PostCount;
        gustSum += wind.SampleGust(p.Position.x, p.Position.z, 0.14f, 1.0f);
    }
    m.AverageGust = placements.empty() ? 0.51f : (gustSum / static_cast<float>(placements.size()));
    m.DryBlend = ComputeDryBlend(c);

    if (static_cast<FieldMode>(c.Mode) == FieldMode::RowCrop)
        m.InSeason = IsSpeciesInSeason(GetPlantProfileByIndex(c.SpeciesIndex), static_cast<Season>(c.Season));
    else if (static_cast<FieldMode>(c.Mode) == FieldMode::Grass)
        m.InSeason = IsSpeciesInSeason(GetGrassProfile(static_cast<GrassStyle>(c.GrassStyle)), static_cast<Season>(c.Season));
    else
        m.InSeason = true;

    return m;
}

WeedsFieldCpuMesh BuildWeedsField(const Components::WeedsField& comp)
{
    Components::WeedsField c = comp;
    SanitizeWeedsField(c);

    const std::vector<PlantPlacement> placements = GenerateFieldPlacements(MakePlacementParams(c));
    const WindState wind = MakeWindState(c);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "WeedsField";

    switch (static_cast<FieldMode>(c.Mode))
    {
    case FieldMode::Grass:
        BuildGrassGeometry(*mesh, c, placements, wind);
        break;
    case FieldMode::RowCrop:
        BuildRowCropGeometry(*mesh, c, placements, wind);
        break;
    case FieldMode::Vineyard:
        BuildVineyardGeometry(*mesh, c, placements, wind);
        break;
    case FieldMode::Wildflowers:
        BuildWildflowerGeometry(*mesh, c, placements, wind);
        break;
    case FieldMode::TallGrass:
        BuildTallGrassGeometry(*mesh, c, placements, wind);
        break;
    case FieldMode::SurfaceCover:
    default:
        BuildSurfaceCoverGeometry(*mesh, c, placements);
        break;
    }

    // Ensure non-empty fallback mesh for extreme parameter combinations.
    if (mesh->Vertices.empty())
        AppendMossDome(*mesh, Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.35f, 0.12f, 6);

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    WeedsFieldCpuMesh out{};
    ChooseMaterial(c, out.BaseColor, out.Roughness, out.Metallic, out.IsTreeOrFoliage);
    out.DoubleSided = true;
    out.LocalBounds = bounds;
    out.Revision = HashWeedsField(c);

    out.Metrics = EvaluateWeedsMetrics(c);
    out.Metrics.VertexCount = static_cast<int32_t>(mesh->Vertices.size());
    out.Metrics.TriangleCount = static_cast<int32_t>(mesh->Indices.size() / 3u);
    out.CpuMesh = std::move(mesh);
    return out;
}

} // namespace GameEngine::WeedsJs
