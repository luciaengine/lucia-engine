#include "KonstruktMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "KonstruktCatalog.h"
#include "KonstruktTerrainFit.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace GameEngine::KonstruktJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}

Vec3 Normalize(const Vec3& v, const Vec3& fallback = {0.0f, 1.0f, 0.0f})
{
    const float lenSq = Dot(v, v);
    if (!std::isfinite(lenSq) || lenSq < 1e-10f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

float Length(const Vec3& v)
{
    return std::sqrt(Dot(v, v));
}

struct MeshWriter
{
    Mesh& Target;
    std::size_t PartCount = 0u;

    void PushQuad(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3,
                  const Vec3& normal, const Vec3& tangent, float uScale, float vScale)
    {
        const uint32_t base = static_cast<uint32_t>(Target.Vertices.size());
        auto push = [&](const Vec3& p, float u, float v) {
            Vertex vert{};
            vert.Position[0] = p.x;
            vert.Position[1] = p.y;
            vert.Position[2] = p.z;
            vert.Normal[0] = normal.x;
            vert.Normal[1] = normal.y;
            vert.Normal[2] = normal.z;
            vert.TexCoords[0] = u;
            vert.TexCoords[1] = v;
            vert.Tangent[0] = tangent.x;
            vert.Tangent[1] = tangent.y;
            vert.Tangent[2] = tangent.z;
            vert.Tangent[3] = 1.0f;
            Target.Vertices.push_back(vert);
        };
        push(p0, 0.0f, 0.0f);
        push(p1, uScale, 0.0f);
        push(p2, uScale, vScale);
        push(p3, 0.0f, vScale);

        Target.Indices.push_back(base + 0u);
        Target.Indices.push_back(base + 1u);
        Target.Indices.push_back(base + 2u);
        Target.Indices.push_back(base + 0u);
        Target.Indices.push_back(base + 2u);
        Target.Indices.push_back(base + 3u);
    }

    void AddBox(const Vec3& center, const Vec3& halfSize)
    {
        const Vec3 c000{center.x - halfSize.x, center.y - halfSize.y, center.z - halfSize.z};
        const Vec3 c100{center.x + halfSize.x, center.y - halfSize.y, center.z - halfSize.z};
        const Vec3 c110{center.x + halfSize.x, center.y + halfSize.y, center.z - halfSize.z};
        const Vec3 c010{center.x - halfSize.x, center.y + halfSize.y, center.z - halfSize.z};
        const Vec3 c001{center.x - halfSize.x, center.y - halfSize.y, center.z + halfSize.z};
        const Vec3 c101{center.x + halfSize.x, center.y - halfSize.y, center.z + halfSize.z};
        const Vec3 c111{center.x + halfSize.x, center.y + halfSize.y, center.z + halfSize.z};
        const Vec3 c011{center.x - halfSize.x, center.y + halfSize.y, center.z + halfSize.z};

        const float sx = std::max(0.05f, halfSize.x * 2.0f);
        const float sy = std::max(0.05f, halfSize.y * 2.0f);
        const float sz = std::max(0.05f, halfSize.z * 2.0f);

        PushQuad(c011, c111, c110, c010, {0, 1, 0}, {1, 0, 0}, sx, sz);  // +Y
        PushQuad(c000, c100, c101, c001, {0, -1, 0}, {1, 0, 0}, sx, sz); // -Y
        PushQuad(c001, c101, c111, c011, {0, 0, 1}, {1, 0, 0}, sx, sy);  // +Z
        PushQuad(c100, c000, c010, c110, {0, 0, -1}, {-1, 0, 0}, sx, sy);// -Z
        PushQuad(c101, c100, c110, c111, {1, 0, 0}, {0, 0, -1}, sz, sy); // +X
        PushQuad(c000, c001, c011, c010, {-1, 0, 0}, {0, 0, 1}, sz, sy); // -X
        ++PartCount;
    }

    void AddBeam(const Vec3& a, const Vec3& b, float width, float height)
    {
        const Vec3 delta = b - a;
        const float len = Length(delta);
        if (len < 1e-4f)
            return;

        const Vec3 dir = delta * (1.0f / len);
        const Vec3 upHint = (std::fabs(dir.y) > 0.92f) ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
        const Vec3 right = Normalize(Cross(dir, upHint), {1, 0, 0});
        const Vec3 up = Normalize(Cross(right, dir), {0, 1, 0});
        const Vec3 r = right * (width * 0.5f);
        const Vec3 u = up * (height * 0.5f);

        const Vec3 a00 = a - r - u;
        const Vec3 a10 = a + r - u;
        const Vec3 a11 = a + r + u;
        const Vec3 a01 = a - r + u;

        const Vec3 b00 = b - r - u;
        const Vec3 b10 = b + r - u;
        const Vec3 b11 = b + r + u;
        const Vec3 b01 = b - r + u;

        PushQuad(a01, b01, b11, a11, up, dir, len, width);                 // top
        PushQuad(b00, a00, a10, b10, up * -1.0f, dir, len, width);         // bottom
        PushQuad(a10, b10, b11, a11, right, dir, len, height);             // right
        PushQuad(b00, a00, a01, b01, right * -1.0f, dir, len, height);     // left
        PushQuad(a00, a01, a11, a10, dir * -1.0f, up, height, width);      // start cap
        PushQuad(b10, b11, b01, b00, dir, up, height, width);              // end cap
        ++PartCount;
    }

    void AddCylinder(const Vec3& base, const Vec3& top, float radius, int sides = 8)
    {
        const Vec3 axis = top - base;
        const float len = Length(axis);
        if (len < 1e-4f || radius < 1e-4f)
            return;
        const int segs = std::clamp(sides, 5, 24);
        const Vec3 dir = axis * (1.0f / len);
        const Vec3 hint = (std::fabs(dir.y) > 0.92f) ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        const Vec3 u = Normalize(Cross(dir, hint), {1, 0, 0});
        const Vec3 v = Normalize(Cross(dir, u), {0, 0, 1});

        for (int i = 0; i < segs; ++i)
        {
            const float a0 = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segs);
            const float a1 = (2.0f * kPi * static_cast<float>(i + 1)) / static_cast<float>(segs);
            const Vec3 d0 = u * std::cos(a0) + v * std::sin(a0);
            const Vec3 d1 = u * std::cos(a1) + v * std::sin(a1);
            const Vec3 p0 = base + d0 * radius;
            const Vec3 p1 = base + d1 * radius;
            const Vec3 p2 = top + d1 * radius;
            const Vec3 p3 = top + d0 * radius;
            const Vec3 n = Normalize(d0 + d1);
            const Vec3 t = Normalize(d1 - d0);
            PushQuad(p0, p1, p2, p3, n, t, (2.0f * kPi * radius) / static_cast<float>(segs), len);

            // Top and bottom fans as degenerate quads
            PushQuad(top, top + d1 * radius, top + d0 * radius, top, dir, u, radius, radius);
            PushQuad(base, base + d0 * radius, base + d1 * radius, base, dir * -1.0f, u, radius, radius);
        }
        ++PartCount;
    }

    void AddGableRoof(float x0, float x1, float zCenter, float halfWidth, float eaveY, float ridgeY)
    {
        const float thick = 0.09f;
        const Vec3 ridgeA{x0, ridgeY, zCenter};
        const Vec3 ridgeB{x1, ridgeY, zCenter};
        const Vec3 eaveLA{x0, eaveY, zCenter - halfWidth};
        const Vec3 eaveLB{x1, eaveY, zCenter - halfWidth};
        const Vec3 eaveRA{x0, eaveY, zCenter + halfWidth};
        const Vec3 eaveRB{x1, eaveY, zCenter + halfWidth};

        const Vec3 nL = Normalize(Cross(eaveLB - eaveLA, ridgeA - eaveLA));
        const Vec3 nR = Normalize(Cross(ridgeB - ridgeA, eaveRA - ridgeA));
        PushQuad(eaveLA, eaveLB, ridgeB, ridgeA, nL, {1, 0, 0}, x1 - x0, halfWidth);
        PushQuad(ridgeA, ridgeB, eaveRB, eaveRA, nR, {1, 0, 0}, x1 - x0, halfWidth);
        PushQuad(eaveRA, eaveRB, ridgeB - Vec3{0, thick, 0}, ridgeA - Vec3{0, thick, 0},
                 nR * -1.0f, {1, 0, 0}, x1 - x0, halfWidth);
        PushQuad(ridgeA - Vec3{0, thick, 0}, ridgeB - Vec3{0, thick, 0}, eaveLB, eaveLA,
                 nL * -1.0f, {1, 0, 0}, x1 - x0, halfWidth);
        AddBeam(ridgeA, ridgeB, 0.14f, 0.14f);
        ++PartCount;
    }
};

bool IsBridgeWater(float x, float length)
{
    return std::fabs(x) < length * 0.34f;
}

TerrainFitResult FitForComponent(const Components::KonstruktStructure& comp, bool isBridge, std::size_t samples)
{
    const std::vector<PathPoint> path = BuildSampledPath(comp.Length, comp.CurveAmplitude, samples);
    const float trough = isBridge && comp.WaterLevel > -9.5f ? 0.85f : 0.0f;
    TerrainFitOptions opts{};
    opts.GroundAt = [comp, trough](float x, float z) {
        return EvaluateSlopeHeight(x, z, comp.SlopeX, comp.SlopeZ, trough);
    };
    if (comp.WaterLevel > -9.5f)
    {
        opts.WaterAt = [comp](float x, float /*z*/, float& outWaterY) {
            if (IsBridgeWater(x, comp.Length))
            {
                outWaterY = comp.WaterLevel;
                return true;
            }
            return false;
        };
    }
    opts.Freeboard = comp.Freeboard;
    opts.DeckRise = comp.DeckRise;
    opts.IsBridge = isBridge;
    return SolveTerrainFit(path, opts);
}

float SampleGround(const Components::KonstruktStructure& comp, float x, float z, float trough = 0.0f)
{
    return EvaluateSlopeHeight(x, z, comp.SlopeX, comp.SlopeZ, trough);
}

float UnitJitter(uint32_t seed, uint32_t index)
{
    return Hashing::PcgHashUnit(seed ^ (index * 2654435761u));
}

void BuildFenceMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const bool isLow = (comp.Detail == 1u);
    const bool isZigZag = (kind == StructureKind::Worm || kind == StructureKind::Stake);
    const bool isPrivacy = (kind == StructureKind::Privacy);
    const bool isPickets = (kind == StructureKind::Picket || kind == StructureKind::Pointed ||
                            kind == StructureKind::Chestnut || kind == StructureKind::Palisade ||
                            kind == StructureKind::EstateFence);
    const bool isCross = (kind == StructureKind::Cross);
    const bool isHorizontal = (kind == StructureKind::Horizontal);
    const int bays = std::max(1, static_cast<int>(std::ceil(comp.Length / std::max(0.6f, comp.BaySpacing))));
    const TerrainFitResult fit = FitForComponent(comp, false, static_cast<std::size_t>(bays + 1));

    const float embed = 0.25f;
    const float postSize = (kind == StructureKind::EstateFence) ? 0.09f : 0.12f;
    const float zigOffset = isZigZag ? std::min(0.42f, comp.Width * 0.48f) : 0.0f;

    std::vector<Vec3> postTops;
    std::vector<Vec3> postBases;
    postTops.reserve(fit.Stations.size());
    postBases.reserve(fit.Stations.size());

    for (std::size_t i = 0u; i < fit.Stations.size(); ++i)
    {
        const TerrainStation& s = fit.Stations[i];
        const float zz = isZigZag ? ((i % 2u == 0u) ? zigOffset : -zigOffset) : 0.0f;
        const Vec3 base{s.X, s.GroundY - embed, s.Z + zz};
        const Vec3 top{s.X, s.GroundY + comp.Height, s.Z + zz};
        postBases.push_back(base);
        postTops.push_back(top);
        out.AddBeam(base, top, postSize, postSize);
        if (!isLow)
            out.AddBox({s.X, top.y + 0.03f, s.Z + zz}, {postSize * 0.65f, 0.03f, postSize * 0.65f});

        // Stake & rider diagonal braces
        if (kind == StructureKind::Stake && i > 0u && i + 1u < fit.Stations.size())
        {
            out.AddBeam({s.X, s.GroundY - embed, s.Z + zz + 0.34f}, {s.X, top.y + 0.06f, s.Z + zz}, 0.075f, 0.075f);
            out.AddBeam({s.X, s.GroundY - embed, s.Z + zz - 0.34f}, {s.X, top.y + 0.06f, s.Z + zz}, 0.075f, 0.075f);
        }
    }

    const int gateBay = comp.HasGate ? (bays / 2) : -1;
    const int rows = isHorizontal ? std::max(4, comp.RailRows + 3) : std::max(2, comp.RailRows);

    for (int b = 0; b < bays; ++b)
    {
        const Vec3& a0 = postBases[static_cast<std::size_t>(b)];
        const Vec3& b0 = postBases[static_cast<std::size_t>(b + 1)];
        const Vec3& aT = postTops[static_cast<std::size_t>(b)];
        const Vec3& bT = postTops[static_cast<std::size_t>(b + 1)];

        if (b == gateBay)
        {
            // Swinging gate leaf angled slightly open
            const Vec3 hinge{a0.x, a0.y + embed + 0.08f, a0.z};
            const float leafLen = Length(Vec3{b0.x - a0.x, 0.0f, b0.z - a0.z}) * 0.92f;
            const Vec3 tip{hinge.x + leafLen * 0.86f, hinge.y, hinge.z + leafLen * 0.50f};
            const float leafH = comp.Height * 0.88f;
            out.AddBeam(hinge, hinge + Vec3{0, leafH, 0}, 0.08f, 0.08f);
            out.AddBeam(tip, tip + Vec3{0, leafH, 0}, 0.08f, 0.08f);
            out.AddBeam(hinge + Vec3{0, leafH * 0.85f, 0}, tip + Vec3{0, leafH * 0.85f, 0}, 0.07f, 0.09f);
            out.AddBeam(hinge + Vec3{0, leafH * 0.15f, 0}, tip + Vec3{0, leafH * 0.15f, 0}, 0.07f, 0.09f);
            out.AddBeam(hinge + Vec3{0, leafH * 0.15f, 0}, tip + Vec3{0, leafH * 0.85f, 0}, 0.055f, 0.08f);
            continue;
        }

        // Slope-following rails
        for (int r = 0; r < rows; ++r)
        {
            const float frac = (rows == 1) ? 0.5f : (0.18f + 0.72f * static_cast<float>(r) / static_cast<float>(rows - 1));
            const Vec3 pA{a0.x, a0.y + embed + comp.Height * frac, a0.z};
            const Vec3 pB{b0.x, b0.y + embed + comp.Height * frac, b0.z};
            const float thick = (kind == StructureKind::Rope) ? 0.036f : 0.055f;
            const float railH = isHorizontal ? 0.11f : (kind == StructureKind::Rope ? 0.036f : 0.09f);
            out.AddBeam(pA, pB, thick, railH);
        }

        if (isCross)
        {
            out.AddBeam({a0.x, a0.y + embed + comp.Height * 0.18f, a0.z},
                        {b0.x, b0.y + embed + comp.Height * 0.88f, b0.z}, 0.05f, 0.07f);
            out.AddBeam({a0.x, a0.y + embed + comp.Height * 0.88f, a0.z},
                        {b0.x, b0.y + embed + comp.Height * 0.18f, b0.z}, 0.05f, 0.07f);
        }

        if (isPickets || isPrivacy)
        {
            const float span = Length(Vec3{b0.x - a0.x, 0.0f, b0.z - a0.z});
            const float step = isLow ? 0.28f : (isPrivacy ? 0.135f : 0.155f);
            const int count = std::max(2, static_cast<int>(span / step));
            const float slatW = isPrivacy ? 0.125f : 0.072f;
            const float slatT = isPrivacy ? 0.025f : 0.028f;
            for (int p = 1; p < count; ++p)
            {
                const float t = static_cast<float>(p) / static_cast<float>(count);
                const float px = a0.x + (b0.x - a0.x) * t;
                const float pz = a0.z + (b0.z - a0.z) * t;
                const float py = (a0.y + embed) + ((b0.y + embed) - (a0.y + embed)) * t;
                const float topH = comp.Height * (0.96f + (kind == StructureKind::Pointed ? 0.06f * UnitJitter(comp.Seed, static_cast<uint32_t>(b * 37 + p)) : 0.0f));
                out.AddBeam({px, py + 0.04f, pz}, {px, py + topH, pz}, slatW, slatT);
            }
        }
        (void)aT;
        (void)bT;
    }
}

void BuildBridgeMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind, float& outLift)
{
    const bool isLow = (comp.Detail == 1u);
    const int segs = isLow ? 8 : std::max(10, static_cast<int>(std::ceil(comp.Length / 0.55f)));
    const TerrainFitResult fit = FitForComponent(comp, true, static_cast<std::size_t>(segs + 1));
    outLift = fit.Lift;

    const float halfW = comp.Width * 0.5f;
    const float deckThick = 0.14f;

    if (kind == StructureKind::SteppingLogs)
    {
        const int logs = std::max(3, static_cast<int>(comp.Length / std::max(0.35f, comp.BaySpacing)));
        for (int i = 0; i < logs; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(logs - 1);
            const float x = (t - 0.5f) * comp.Length;
            const float z = comp.CurveAmplitude * std::sin(t * kPi) + (UnitJitter(comp.Seed, static_cast<uint32_t>(i)) - 0.5f) * 0.25f;
            const float gy = SampleGround(comp, x, z, comp.WaterLevel > -9.5f ? 0.85f : 0.0f);
            const float topY = std::max(gy + comp.Height, (comp.WaterLevel > -9.5f ? comp.WaterLevel + 0.18f : gy + comp.Height));
            const float radius = std::max(0.16f, comp.Width * 0.44f);
            out.AddCylinder({x, gy - 0.28f, z}, {x, topY, z}, radius, isLow ? 6 : 10);
        }
        return;
    }

    if (kind == StructureKind::Culvert || kind == StructureKind::Vault)
    {
        const float wallT = 0.34f;
        const float innerH = std::max(0.95f, comp.Height - 0.35f);
        const float span = std::max(1.2f, comp.Length * 0.55f);
        const float baseY = SampleGround(comp, 0.0f, 0.0f, 0.4f) - 0.2f;
        // Side abutment walls
        out.AddBox({-span * 0.5f - wallT * 0.5f, baseY + innerH * 0.5f, 0.0f}, {wallT * 0.5f, innerH * 0.5f, halfW});
        out.AddBox({span * 0.5f + wallT * 0.5f, baseY + innerH * 0.5f, 0.0f}, {wallT * 0.5f, innerH * 0.5f, halfW});
        // Top slab
        out.AddBox({0.0f, baseY + innerH + 0.18f, 0.0f}, {comp.Length * 0.5f, 0.18f, halfW});
        // Headwall parapets
        out.AddBox({0.0f, baseY + innerH + 0.52f, -halfW + 0.16f}, {comp.Length * 0.5f, 0.24f, 0.16f});
        out.AddBox({0.0f, baseY + innerH + 0.52f, halfW - 0.16f}, {comp.Length * 0.5f, 0.24f, 0.16f});
        return;
    }

    // Abutment piers at both ends seated deep into terrain
    const TerrainStation& s0 = fit.Stations.front();
    const TerrainStation& s1 = fit.Stations.back();
    out.AddBox({s0.X, (s0.DeckY + s0.GroundY - 0.35f) * 0.5f, s0.Z},
               {0.34f, std::max(0.32f, (s0.DeckY - s0.GroundY + 0.35f) * 0.5f), halfW + 0.12f});
    out.AddBox({s1.X, (s1.DeckY + s1.GroundY - 0.35f) * 0.5f, s1.Z},
               {0.34f, std::max(0.32f, (s1.DeckY - s1.GroundY + 0.35f) * 0.5f), halfW + 0.12f});

    // Twin longitudinal stringers / arch ribs & deck planks
    for (std::size_t i = 0u; i + 1u < fit.Stations.size(); ++i)
    {
        const TerrainStation& a = fit.Stations[i];
        const TerrainStation& b = fit.Stations[i + 1u];
        const Vec3 aL{a.X, a.DeckY - deckThick * 0.5f, a.Z - halfW + 0.12f};
        const Vec3 bL{b.X, b.DeckY - deckThick * 0.5f, b.Z - halfW + 0.12f};
        const Vec3 aR{a.X, a.DeckY - deckThick * 0.5f, a.Z + halfW - 0.12f};
        const Vec3 bR{b.X, b.DeckY - deckThick * 0.5f, b.Z + halfW - 0.12f};
        out.AddBeam(aL, bL, 0.14f, deckThick);
        out.AddBeam(aR, bR, 0.14f, deckThick);

        // Arch rib underside for archBridge
        if (kind == StructureKind::ArchBridge)
        {
            const float tA = static_cast<float>(i) / static_cast<float>(fit.Stations.size() - 1u);
            const float tB = static_cast<float>(i + 1u) / static_cast<float>(fit.Stations.size() - 1u);
            const float dropA = (1.0f - std::sin(tA * kPi)) * comp.ArchRise * 0.55f + 0.18f;
            const float dropB = (1.0f - std::sin(tB * kPi)) * comp.ArchRise * 0.55f + 0.18f;
            out.AddBeam({a.X, a.DeckY - dropA, a.Z - halfW + 0.12f}, {b.X, b.DeckY - dropB, b.Z - halfW + 0.12f}, 0.16f, 0.18f);
            out.AddBeam({a.X, a.DeckY - dropA, a.Z + halfW - 0.12f}, {b.X, b.DeckY - dropB, b.Z + halfW - 0.12f}, 0.16f, 0.18f);
        }

        // Cross planks
        const int planks = isLow ? 2 : 3;
        for (int p = 0; p < planks; ++p)
        {
            const float f = (static_cast<float>(p) + 0.5f) / static_cast<float>(planks);
            const float px = a.X + (b.X - a.X) * f;
            const float py = a.DeckY + (b.DeckY - a.DeckY) * f;
            const float pz = a.Z + (b.Z - a.Z) * f;
            out.AddBox({px, py, pz}, {0.095f, 0.025f, halfW});
        }
    }

    // Handrail posts & top rails
    const float railH = std::max(0.85f, comp.Height * 0.42f);
    const std::size_t postStep = std::max<std::size_t>(1u, fit.Stations.size() / 6u);
    for (std::size_t i = 0u; i < fit.Stations.size(); ++i)
    {
        if (i % postStep != 0u && i + 1u != fit.Stations.size())
            continue;
        const TerrainStation& s = fit.Stations[i];
        for (float side : {-1.0f, 1.0f})
        {
            const float z = s.Z + side * (halfW - 0.08f);
            out.AddBeam({s.X, s.DeckY, z}, {s.X, s.DeckY + railH, z}, 0.085f, 0.085f);
        }
        if (i + postStep < fit.Stations.size() || i + 1u < fit.Stations.size())
        {
            const std::size_t nextIdx = std::min(i + postStep, fit.Stations.size() - 1u);
            const TerrainStation& n = fit.Stations[nextIdx];
            for (float side : {-1.0f, 1.0f})
            {
                const float zA = s.Z + side * (halfW - 0.08f);
                const float zB = n.Z + side * (halfW - 0.08f);
                out.AddBeam({s.X, s.DeckY + railH, zA}, {n.X, n.DeckY + railH, zB}, 0.09f, 0.07f);
                out.AddBeam({s.X, s.DeckY + railH * 0.52f, zA}, {n.X, n.DeckY + railH * 0.52f, zB}, 0.055f, 0.06f);
            }
        }
    }

    // Suspension bridge towers, sagging catenary cables, and hangers
    if (kind == StructureKind::SuspensionBridge)
    {
        const float towerH = std::max(2.1f, comp.Height);
        for (const TerrainStation* end : {&s0, &s1})
        {
            for (float side : {-1.0f, 1.0f})
            {
                out.AddBeam({end->X, end->GroundY - 0.25f, end->Z + side * (halfW + 0.06f)},
                            {end->X, end->DeckY + towerH, end->Z + side * (halfW + 0.06f)}, 0.18f, 0.18f);
            }
            out.AddBeam({end->X, end->DeckY + towerH - 0.12f, end->Z - halfW - 0.06f},
                        {end->X, end->DeckY + towerH - 0.12f, end->Z + halfW + 0.06f}, 0.16f, 0.16f);
        }
        const float sag = std::max(0.45f, towerH * 0.42f);
        for (std::size_t i = 0u; i + 1u < fit.Stations.size(); ++i)
        {
            const TerrainStation& a = fit.Stations[i];
            const TerrainStation& b = fit.Stations[i + 1u];
            const float tA = static_cast<float>(i) / static_cast<float>(fit.Stations.size() - 1u);
            const float tB = static_cast<float>(i + 1u) / static_cast<float>(fit.Stations.size() - 1u);
            const float cA = towerH - sag * 4.0f * tA * (1.0f - tA);
            const float cB = towerH - sag * 4.0f * tB * (1.0f - tB);
            for (float side : {-1.0f, 1.0f})
            {
                const float zA = a.Z + side * (halfW + 0.06f);
                const float zB = b.Z + side * (halfW + 0.06f);
                out.AddBeam({a.X, a.DeckY + cA, zA}, {b.X, b.DeckY + cB, zB}, 0.045f, 0.045f);
                if (i > 0u)
                    out.AddBeam({a.X, a.DeckY, zA}, {a.X, a.DeckY + cA, zA}, 0.025f, 0.025f);
            }
        }
    }

    // Covered timber bridge gable roof
    if (kind == StructureKind::TimberBridge)
    {
        const float eaveY = std::max(s0.DeckY, s1.DeckY) + std::max(2.15f, comp.Height * 0.72f);
        const float ridgeY = eaveY + std::max(0.65f, comp.Width * 0.42f);
        for (std::size_t i = 0u; i < fit.Stations.size(); i += postStep)
        {
            const TerrainStation& s = fit.Stations[i];
            for (float side : {-1.0f, 1.0f})
                out.AddBeam({s.X, s.DeckY, s.Z + side * (halfW - 0.08f)},
                            {s.X, eaveY, s.Z + side * (halfW - 0.08f)}, 0.14f, 0.14f);
        }
        out.AddGableRoof(s0.X - 0.35f, s1.X + 0.35f, 0.0f, halfW + 0.35f, eaveY, ridgeY);
    }
}

void BuildTimberMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const bool isLow = (comp.Detail == 1u);
    const float halfL = comp.Length * 0.5f;
    const float halfW = comp.Width * 0.5f;

    if (kind == StructureKind::Boardwalk || kind == StructureKind::Stairs)
    {
        const int segs = std::max(4, static_cast<int>(std::ceil(comp.Length / 0.65f)));
        const TerrainFitResult fit = FitForComponent(comp, false, static_cast<std::size_t>(segs + 1));
        for (std::size_t i = 0u; i < fit.Stations.size(); ++i)
        {
            const TerrainStation& s = fit.Stations[i];
            const float stepRise = (kind == StructureKind::Stairs)
                                       ? (comp.Height * static_cast<float>(i) / static_cast<float>(fit.Stations.size() - 1u))
                                       : 0.25f;
            const float y = s.GroundY + stepRise;
            out.AddBox({s.X, y, s.Z}, {std::max(0.16f, comp.Length / static_cast<float>(segs * 2) - 0.015f), 0.035f, halfW});
            if (i % 2u == 0u || i + 1u == fit.Stations.size())
            {
                for (float side : {-1.0f, 1.0f})
                    out.AddBeam({s.X, s.GroundY - 0.25f, s.Z + side * (halfW - 0.16f)},
                                {s.X, y - 0.03f, s.Z + side * (halfW - 0.16f)}, 0.12f, 0.12f);
            }
        }
        return;
    }

    const int bays = std::max(1, static_cast<int>(std::round(comp.Length / std::max(1.2f, comp.BaySpacing))));
    const float bayLen = comp.Length / static_cast<float>(bays);
    const bool hasRoof = (kind == StructureKind::Pavilion || kind == StructureKind::Gazebo ||
                          kind == StructureKind::Shelter || kind == StructureKind::Greenhouse ||
                          kind == StructureKind::WaterMill);

    std::vector<float> bayX;
    for (int i = 0; i <= bays; ++i)
        bayX.push_back(-halfL + bayLen * static_cast<float>(i));

    float minTopY = 1e9f;
    float maxTopY = -1e9f;
    for (float x : bayX)
    {
        for (float side : {-1.0f, 1.0f})
        {
            const float z = side * halfW;
            const float gy = SampleGround(comp, x, z);
            const float topY = gy + comp.Height;
            minTopY = std::min(minTopY, topY);
            maxTopY = std::max(maxTopY, topY);

            // Stone footing pad
            out.AddBox({x, gy - 0.06f, z}, {0.16f, 0.14f, 0.16f});
            // Vertical timber post
            out.AddBeam({x, gy + 0.08f, z}, {x, topY, z}, 0.14f, 0.14f);
        }
    }

    const float beamY = maxTopY;
    // Longitudinal ledger beams
    out.AddBeam({-halfL - 0.28f, beamY, -halfW}, {halfL + 0.28f, beamY, -halfW}, 0.16f, 0.20f);
    out.AddBeam({-halfL - 0.28f, beamY, halfW}, {halfL + 0.28f, beamY, halfW}, 0.16f, 0.20f);

    // Crossbeams & knee braces
    for (std::size_t i = 0u; i < bayX.size(); ++i)
    {
        const float x = bayX[i];
        out.AddBeam({x, beamY + 0.12f, -halfW - 0.28f}, {x, beamY + 0.12f, halfW + 0.28f}, 0.12f, 0.18f);
        if (!isLow)
        {
            const float braceDrop = 0.55f;
            if (i + 1u < bayX.size())
                out.AddBeam({x, beamY - braceDrop, -halfW}, {x + braceDrop, beamY, -halfW}, 0.09f, 0.09f);
            if (i > 0u)
                out.AddBeam({x, beamY - braceDrop, halfW}, {x - braceDrop, beamY, halfW}, 0.09f, 0.09f);
        }
    }

    if (hasRoof)
    {
        const float ridgeH = std::max(0.65f, comp.Width * 0.34f);
        out.AddGableRoof(-halfL - 0.38f, halfL + 0.38f, 0.0f, halfW + 0.38f, beamY + 0.16f, beamY + 0.16f + ridgeH);
        if (kind == StructureKind::WaterMill)
        {
            // Undershot water wheel on the +Z side
            const Vec3 center{0.0f, SampleGround(comp, 0.0f, halfW + 0.55f) + 1.15f, halfW + 0.52f};
            out.AddCylinder({center.x, center.y, center.z - 0.24f}, {center.x, center.y, center.z + 0.24f}, 1.05f, isLow ? 8 : 14);
        }
    }
    else
    {
        // Pergola / arbor / trellis overhead rafters
        const float rafterStep = isLow ? 0.85f : 0.45f;
        const int rafters = std::max(3, static_cast<int>((comp.Length + 0.4f) / rafterStep));
        for (int r = 0; r <= rafters; ++r)
        {
            const float t = static_cast<float>(r) / static_cast<float>(rafters);
            const float x = -halfL - 0.2f + (comp.Length + 0.4f) * t;
            out.AddBeam({x, beamY + 0.22f, -halfW - 0.34f}, {x, beamY + 0.22f, halfW + 0.34f}, 0.06f, 0.12f);
        }
    }
    (void)minTopY;
}

void BuildPoolMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const float halfL = comp.Length * 0.5f;
    const float halfW = comp.Width * 0.5f;
    const float copingW = 0.34f;
    const float wallW = 0.305f;
    const float depth = (kind == StructureKind::PoolCoping) ? 0.18f : std::max(0.55f, comp.Height);

    const float baseMax = std::max({
        SampleGround(comp, -halfL, -halfW), SampleGround(comp, halfL, -halfW),
        SampleGround(comp, -halfL, halfW), SampleGround(comp, halfL, halfW)});
    const float baseMin = std::min({
        SampleGround(comp, -halfL, -halfW), SampleGround(comp, halfL, -halfW),
        SampleGround(comp, -halfL, halfW), SampleGround(comp, halfL, halfW)});

    const float rimY = baseMax + 0.12f;
    const float waterY = rimY - 0.125f;
    const float floorY = std::min(baseMin - 0.18f, waterY - depth);

    // Basin floor
    out.AddBox({0.0f, floorY - 0.10f, 0.0f}, {halfL + wallW, 0.10f, halfW + wallW});

    // Four recessed basin walls
    const float wallH = (rimY - floorY) * 0.5f;
    const float wallMidY = floorY + wallH;
    out.AddBox({0.0f, wallMidY, -halfW - wallW * 0.5f}, {halfL + wallW, wallH, wallW * 0.5f});
    out.AddBox({0.0f, wallMidY, halfW + wallW * 0.5f}, {halfL + wallW, wallH, wallW * 0.5f});
    out.AddBox({-halfL - wallW * 0.5f, wallMidY, 0.0f}, {wallW * 0.5f, wallH, halfW});
    out.AddBox({halfL + wallW * 0.5f, wallMidY, 0.0f}, {wallW * 0.5f, wallH, halfW});

    // Overhanging stone coping rim
    const float copH = 0.055f;
    out.AddBox({0.0f, rimY + copH * 0.5f, -halfW - copingW * 0.5f}, {halfL + copingW, copH * 0.5f, copingW * 0.5f});
    out.AddBox({0.0f, rimY + copH * 0.5f, halfW + copingW * 0.5f}, {halfL + copingW, copH * 0.5f, copingW * 0.5f});
    out.AddBox({-halfL - copingW * 0.5f, rimY + copH * 0.5f, 0.0f}, {copingW * 0.5f, copH * 0.5f, halfW});
    out.AddBox({halfL + copingW * 0.5f, rimY + copH * 0.5f, 0.0f}, {copingW * 0.5f, copH * 0.5f, halfW});

    // Shallow entry steps at -X end
    if (kind == StructureKind::Pool)
    {
        const int steps = 4;
        for (int i = 0; i < steps; ++i)
        {
            const float stepH = (depth * 0.65f) / static_cast<float>(steps);
            const float topY = waterY - 0.15f - stepH * static_cast<float>(i);
            const float h = topY - floorY;
            if (h > 0.05f)
                out.AddBox({-halfL + 0.16f + 0.30f * static_cast<float>(i), floorY + h * 0.5f, 0.0f},
                           {0.15f, h * 0.5f, halfW - 0.02f});
        }
    }

    // Waterline surface quad
    if (kind != StructureKind::PoolCoping)
    {
        out.PushQuad({-halfL, waterY, halfW}, {halfL, waterY, halfW},
                     {halfL, waterY, -halfW}, {-halfL, waterY, -halfW},
                     {0, 1, 0}, {1, 0, 0}, comp.Length * 0.5f, comp.Width * 0.5f);
        ++out.PartCount;
    }
}

void BuildPlaygroundMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const float halfL = comp.Length * 0.5f;
    const float halfW = comp.Width * 0.5f;

    if (kind == StructureKind::PlayFrame)
    {
        const float topY = std::max(SampleGround(comp, -halfL, 0.0f), SampleGround(comp, halfL, 0.0f)) + comp.Height;
        for (float sx : {-halfL + 0.14f, halfL - 0.14f})
        {
            for (float sz : {-halfW, halfW})
            {
                const float gy = SampleGround(comp, sx, sz);
                out.AddBox({sx, gy - 0.08f, sz}, {0.15f, 0.12f, 0.15f});
                out.AddBeam({sx, gy + 0.02f, sz}, {sx, topY - 0.08f, (sz < 0.0f ? -0.07f : 0.07f)}, 0.13f, 0.13f);
            }
            const float tieY = SampleGround(comp, sx, 0.0f) + 0.72f;
            out.AddBeam({sx, tieY, -halfW * 0.7f}, {sx, tieY, halfW * 0.7f}, 0.09f, 0.09f);
        }
        out.AddBeam({-halfL, topY, 0.0f}, {halfL, topY, 0.0f}, 0.17f, 0.17f);
        // Two suspended swing seats & ropes
        const float ropeLen = std::min(1.55f, comp.Height * 0.72f);
        for (float seatX : {-std::min(0.68f, halfL * 0.42f), std::min(0.68f, halfL * 0.42f)})
        {
            out.AddBeam({seatX - 0.22f, topY - 0.08f, 0.0f}, {seatX - 0.22f, topY - ropeLen, 0.0f}, 0.025f, 0.025f);
            out.AddBeam({seatX + 0.22f, topY - 0.08f, 0.0f}, {seatX + 0.22f, topY - ropeLen, 0.0f}, 0.025f, 0.025f);
            out.AddBox({seatX, topY - ropeLen, 0.0f}, {0.24f, 0.03f, 0.14f});
        }
        return;
    }

    if (kind == StructureKind::Sandbox)
    {
        const float h = std::max(0.24f, comp.Height);
        out.AddBox({0.0f, h * 0.5f, -halfW}, {halfL, h * 0.5f, 0.12f});
        out.AddBox({0.0f, h * 0.5f, halfW}, {halfL, h * 0.5f, 0.12f});
        out.AddBox({-halfL, h * 0.5f, 0.0f}, {0.12f, h * 0.5f, halfW});
        out.AddBox({halfL, h * 0.5f, 0.0f}, {0.12f, h * 0.5f, halfW});
        out.AddBox({0.0f, h * 0.35f, 0.0f}, {halfL - 0.12f, h * 0.35f, halfW - 0.12f});
        return;
    }

    if (kind == StructureKind::Slide)
    {
        out.AddBeam({-halfL, comp.Height, -halfW * 0.5f}, {halfL, 0.18f, -halfW * 0.5f}, 0.07f, 0.18f);
        out.AddBeam({-halfL, comp.Height, halfW * 0.5f}, {halfL, 0.18f, halfW * 0.5f}, 0.07f, 0.18f);
        out.AddBeam({-halfL, comp.Height - 0.05f, 0.0f}, {halfL, 0.13f, 0.0f}, comp.Width * 0.9f, 0.05f);
        out.AddBeam({-halfL, 0.0f, -halfW * 0.45f}, {-halfL, comp.Height, -halfW * 0.45f}, 0.11f, 0.11f);
        out.AddBeam({-halfL, 0.0f, halfW * 0.45f}, {-halfL, comp.Height, halfW * 0.45f}, 0.11f, 0.11f);
        return;
    }

    if (kind == StructureKind::BalanceBeam)
    {
        out.AddBox({-halfL * 0.72f, 0.2f, 0.0f}, {0.14f, 0.22f, 0.14f});
        out.AddBox({halfL * 0.72f, 0.2f, 0.0f}, {0.14f, 0.22f, 0.14f});
        out.AddBeam({-halfL, comp.Height, 0.0f}, {halfL, comp.Height, 0.0f}, 0.14f, 0.14f);
        return;
    }

    if (kind == StructureKind::Ladder || kind == StructureKind::ClimbingNet)
    {
        out.AddBeam({-halfL, 0.0f, -halfW * 0.5f}, {-halfL, comp.Height, -halfW * 0.5f}, 0.10f, 0.10f);
        out.AddBeam({halfL, 0.0f, -halfW * 0.5f}, {halfL, comp.Height, -halfW * 0.5f}, 0.10f, 0.10f);
        const int rungs = std::max(4, static_cast<int>(comp.Height / 0.28f));
        for (int r = 1; r <= rungs; ++r)
        {
            const float y = comp.Height * static_cast<float>(r) / static_cast<float>(rungs + 1);
            out.AddBeam({-halfL, y, -halfW * 0.5f}, {halfL, y, -halfW * 0.5f}, 0.04f, 0.04f);
        }
        return;
    }

    // Play tower: 4 posts, raised platform, guardrails, gable roof
    const float deckY = comp.Height * 0.48f;
    for (float sx : {-halfL, halfL})
    {
        for (float sz : {-halfW, halfW})
        {
            const float gy = SampleGround(comp, sx, sz);
            out.AddBeam({sx, gy - 0.18f, sz}, {sx, comp.Height, sz}, 0.12f, 0.12f);
        }
    }
    out.AddBox({0.0f, deckY, 0.0f}, {halfL + 0.06f, 0.06f, halfW + 0.06f});
    out.AddGableRoof(-halfL - 0.22f, halfL + 0.22f, 0.0f, halfW + 0.22f, comp.Height, comp.Height + 0.65f);
}

void BuildMasonryMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const bool isLow = (comp.Detail == 1u);
    if (kind == StructureKind::Rotunda)
    {
        const float radius = std::max(1.4f, comp.Width * 0.5f);
        const int cols = isLow ? 6 : 8;
        out.AddCylinder({0.0f, -0.15f, 0.0f}, {0.0f, 0.22f, 0.0f}, radius + 0.35f, cols * 2);
        for (int i = 0; i < cols; ++i)
        {
            const float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(cols);
            const float cx = std::cos(a) * radius;
            const float cz = std::sin(a) * radius;
            out.AddCylinder({cx, 0.22f, cz}, {cx, comp.Height * 0.72f, cz}, 0.18f, isLow ? 6 : 10);
        }
        out.AddCylinder({0.0f, comp.Height * 0.72f, 0.0f}, {0.0f, comp.Height * 0.80f, 0.0f}, radius + 0.28f, cols * 2);
        out.AddCylinder({0.0f, comp.Height * 0.80f, 0.0f}, {0.0f, comp.Height, 0.0f}, radius * 0.25f, cols * 2);
        return;
    }

    if (kind == StructureKind::StoneStairs || kind == StructureKind::TerraceStairs || kind == StructureKind::RadialSteps)
    {
        const int steps = std::max(4, static_cast<int>(comp.Height / 0.18f));
        const float run = comp.Length / static_cast<float>(steps);
        for (int i = 0; i < steps; ++i)
        {
            const float x = -comp.Length * 0.5f + run * (static_cast<float>(i) + 0.5f);
            const float h = comp.Height * static_cast<float>(i + 1) / static_cast<float>(steps);
            out.AddBox({x, h * 0.5f, 0.0f}, {run * 0.52f, h * 0.5f, comp.Width * 0.5f});
        }
        return;
    }

    // Coursed masonry wall / balustrade / arcade / portal
    const int bays = std::max(1, static_cast<int>(std::ceil(comp.Length / std::max(1.2f, comp.BaySpacing))));
    const TerrainFitResult fit = FitForComponent(comp, false, static_cast<std::size_t>(bays + 1));
    const float halfW = comp.Width * 0.5f;

    for (std::size_t i = 0u; i + 1u < fit.Stations.size(); ++i)
    {
        const TerrainStation& a = fit.Stations[i];
        const TerrainStation& b = fit.Stations[i + 1u];
        const float midX = (a.X + b.X) * 0.5f;
        const float midZ = (a.Z + b.Z) * 0.5f;
        const float gy = std::min(a.GroundY, b.GroundY) - 0.18f;
        const float segLen = std::hypot(b.X - a.X, b.Z - a.Z);
        if (kind == StructureKind::Balustrade || kind == StructureKind::TerraceRail)
        {
            out.AddBox({midX, gy + 0.24f, midZ}, {segLen * 0.5f, 0.12f, halfW});
            out.AddBox({midX, gy + comp.Height, midZ}, {segLen * 0.5f, 0.08f, halfW + 0.04f});
            const int balusters = isLow ? 3 : 5;
            for (int k = 1; k < balusters; ++k)
            {
                const float t = static_cast<float>(k) / static_cast<float>(balusters);
                out.AddCylinder({a.X + (b.X - a.X) * t, gy + 0.36f, a.Z + (b.Z - a.Z) * t},
                                {a.X + (b.X - a.X) * t, gy + comp.Height - 0.08f, a.Z + (b.Z - a.Z) * t},
                                0.06f, 6);
            }
        }
        else
        {
            out.AddBox({midX, gy + comp.Height * 0.5f, midZ}, {segLen * 0.5f, comp.Height * 0.5f, halfW});
            out.AddBox({midX, gy + comp.Height + 0.05f, midZ}, {segLen * 0.5f + 0.04f, 0.06f, halfW + 0.06f});
        }
    }
    // End piers
    for (const TerrainStation& s : {fit.Stations.front(), fit.Stations.back()})
        out.AddBox({s.X, s.GroundY + comp.Height * 0.5f, s.Z}, {halfW + 0.12f, comp.Height * 0.56f, halfW + 0.12f});
}

void BuildPathMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const float halfW = comp.Width * 0.5f;
    if (kind == StructureKind::Roundabout || kind == StructureKind::Plaza)
    {
        const float radius = std::max(1.8f, comp.Length * 0.5f);
        out.AddCylinder({0.0f, -0.08f, 0.0f}, {0.0f, comp.Height * 0.5f, 0.0f}, radius, 20);
        if (kind == StructureKind::Roundabout)
            out.AddCylinder({0.0f, comp.Height * 0.5f, 0.0f}, {0.0f, comp.Height + 0.18f, 0.0f}, radius * 0.34f, 16);
        return;
    }

    const int segs = std::max(4, static_cast<int>(std::ceil(comp.Length / std::max(0.6f, comp.BaySpacing))));
    const TerrainFitResult fit = FitForComponent(comp, false, static_cast<std::size_t>(segs + 1));
    if (kind == StructureKind::Stepping)
    {
        for (std::size_t i = 0u; i < fit.Stations.size(); ++i)
        {
            const TerrainStation& s = fit.Stations[i];
            const float jitterZ = (UnitJitter(comp.Seed, static_cast<uint32_t>(i)) - 0.5f) * 0.18f;
            out.AddBox({s.X, s.GroundY + comp.Height * 0.5f, s.Z + jitterZ},
                       {0.26f, comp.Height * 0.5f, halfW * 0.72f});
        }
        return;
    }

    for (std::size_t i = 0u; i + 1u < fit.Stations.size(); ++i)
    {
        const TerrainStation& a = fit.Stations[i];
        const TerrainStation& b = fit.Stations[i + 1u];
        out.AddBeam({a.X, a.GroundY + comp.Height * 0.5f, a.Z},
                    {b.X, b.GroundY + comp.Height * 0.5f, b.Z}, comp.Width, std::max(0.08f, comp.Height));
        // Raised curbs for roads and drains
        if (kind == StructureKind::Road || kind == StructureKind::RoadJunction || kind == StructureKind::Drain)
        {
            for (float side : {-1.0f, 1.0f})
            {
                const float dz = side * (halfW + 0.10f);
                out.AddBeam({a.X, a.GroundY + comp.Height + 0.06f, a.Z + dz},
                            {b.X, b.GroundY + comp.Height + 0.06f, b.Z + dz}, 0.20f, 0.14f);
            }
        }
    }
}

void BuildGardenMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const float halfL = comp.Length * 0.5f;
    const float halfW = comp.Width * 0.5f;
    if (kind == StructureKind::RainBarrel)
    {
        const float r = std::max(0.28f, comp.Width * 0.48f);
        out.AddCylinder({0.0f, 0.0f, 0.0f}, {0.0f, comp.Height, 0.0f}, r, 14);
        out.AddCylinder({0.0f, comp.Height * 0.22f, 0.0f}, {0.0f, comp.Height * 0.26f, 0.0f}, r + 0.02f, 14);
        out.AddCylinder({0.0f, comp.Height * 0.74f, 0.0f}, {0.0f, comp.Height * 0.78f, 0.0f}, r + 0.02f, 14);
        return;
    }
    if (kind == StructureKind::Parasol)
    {
        out.AddCylinder({0.0f, 0.0f, 0.0f}, {0.0f, comp.Height, 0.0f}, 0.045f, 8);
        out.AddCylinder({0.0f, comp.Height * 0.78f, 0.0f}, {0.0f, comp.Height, 0.0f}, halfW, 8);
        return;
    }
    if (kind == StructureKind::ShadeSail)
    {
        for (float sx : {-halfL, halfL})
            for (float sz : {-halfW, halfW})
                out.AddCylinder({sx, -0.15f, sz}, {sx, comp.Height, sz}, 0.06f, 8);
        out.PushQuad({-halfL, comp.Height - 0.15f, halfW}, {halfL, comp.Height - 0.02f, halfW},
                     {halfL, comp.Height - 0.18f, -halfW}, {-halfL, comp.Height - 0.04f, -halfW},
                     {0, 1, 0}, {1, 0, 0}, 1.0f, 1.0f);
        ++out.PartCount;
        return;
    }
    if (kind == StructureKind::Bench || kind == StructureKind::Table || kind == StructureKind::Lounge)
    {
        const float topY = (kind == StructureKind::Bench) ? 0.45f : comp.Height;
        out.AddBox({0.0f, topY, 0.0f}, {halfL, 0.035f, halfW});
        for (float sx : {-halfL + 0.14f, halfL - 0.14f})
            for (float sz : {-halfW + 0.08f, halfW - 0.08f})
                out.AddBeam({sx, 0.0f, sz}, {sx, topY, sz}, 0.065f, 0.065f);
        if (kind == StructureKind::Bench)
            out.AddBox({0.0f, topY + 0.24f, -halfW + 0.04f}, {halfL, 0.18f, 0.03f});
        return;
    }
    // Raised bed / planter / compost bin / bedEdge / clothesline
    out.AddBox({0.0f, comp.Height * 0.5f, 0.0f}, {halfL, comp.Height * 0.5f, halfW});
}

void BuildWildwoodMesh(MeshWriter& out, const Components::KonstruktStructure& comp, StructureKind kind)
{
    const int bays = std::max(2, static_cast<int>(std::ceil(comp.Length / std::max(0.9f, comp.BaySpacing))));
    const TerrainFitResult fit = FitForComponent(comp, false, static_cast<std::size_t>(bays + 1));

    if (kind == StructureKind::Hedge || kind == StructureKind::DeadHedge)
    {
        for (std::size_t i = 0u; i + 1u < fit.Stations.size(); ++i)
        {
            const TerrainStation& a = fit.Stations[i];
            const TerrainStation& b = fit.Stations[i + 1u];
            out.AddBeam({a.X, a.GroundY + comp.Height * 0.5f, a.Z},
                        {b.X, b.GroundY + comp.Height * 0.5f, b.Z}, comp.Width, comp.Height);
        }
        return;
    }

    // Woven wattle / hurdle / living willow / fascine: upright stakes + horizontal woven bands
    for (std::size_t i = 0u; i < fit.Stations.size(); ++i)
    {
        const TerrainStation& s = fit.Stations[i];
        out.AddCylinder({s.X, s.GroundY - 0.18f, s.Z}, {s.X, s.GroundY + comp.Height, s.Z}, 0.035f, 6);
        if (i + 1u < fit.Stations.size())
        {
            const TerrainStation& n = fit.Stations[i + 1u];
            const int bands = 5;
            for (int r = 0; r < bands; ++r)
            {
                const float yOff = 0.12f + (comp.Height - 0.22f) * static_cast<float>(r) / static_cast<float>(bands - 1);
                const float weaveZ = ((r + static_cast<int>(i)) % 2 == 0) ? 0.03f : -0.03f;
                out.AddBeam({s.X, s.GroundY + yOff, s.Z + weaveZ},
                            {n.X, n.GroundY + yOff, n.Z - weaveZ}, 0.045f, 0.055f);
            }
        }
    }
}

} // namespace

uint64_t HashKonstruktStructure(const Components::KonstruktStructure& comp)
{
    Components::KonstruktStructure clean = comp;
    SanitizeKonstruktComponent(clean);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, clean.Seed);
    h = Hashing::Fnv1a64Value(h, clean.Kind);
    h = Hashing::Fnv1a64Value(h, clean.Detail);
    h = Hashing::Fnv1a64Value(h, clean.HasGate);
    h = Hashing::Fnv1a64Value(h, clean.CastsShadows);
    h = Hashing::Fnv1a64Value(h, clean.Length);
    h = Hashing::Fnv1a64Value(h, clean.Width);
    h = Hashing::Fnv1a64Value(h, clean.Height);
    h = Hashing::Fnv1a64Value(h, clean.BaySpacing);
    h = Hashing::Fnv1a64Value(h, clean.CurveAmplitude);
    h = Hashing::Fnv1a64Value(h, clean.SlopeX);
    h = Hashing::Fnv1a64Value(h, clean.SlopeZ);
    h = Hashing::Fnv1a64Value(h, clean.DeckRise);
    h = Hashing::Fnv1a64Value(h, clean.WaterLevel);
    h = Hashing::Fnv1a64Value(h, clean.Freeboard);
    h = Hashing::Fnv1a64Value(h, clean.ArchRise);
    h = Hashing::Fnv1a64Value(h, clean.RailRows);
    h = Hashing::Fnv1a64Value(h, clean.Revision);
    return (h == 0u) ? 1u : h;
}

KonstruktCpuMesh BuildKonstruktStructure(const Components::KonstruktStructure& comp)
{
    Components::KonstruktStructure clean = comp;
    SanitizeKonstruktComponent(clean);

    const auto kind = static_cast<StructureKind>(clean.Kind);
    const StructurePreset& preset = GetPreset(kind);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = std::string("Konstrukt_") + preset.Key;
    MeshWriter writer{*mesh};
    float computedLift = 0.0f;

    switch (preset.Family)
    {
    case StructureFamily::Fence: BuildFenceMesh(writer, clean, kind); break;
    case StructureFamily::Bridge: BuildBridgeMesh(writer, clean, kind, computedLift); break;
    case StructureFamily::Timber: BuildTimberMesh(writer, clean, kind); break;
    case StructureFamily::Pool: BuildPoolMesh(writer, clean, kind); break;
    case StructureFamily::Playground: BuildPlaygroundMesh(writer, clean, kind); break;
    case StructureFamily::Masonry: BuildMasonryMesh(writer, clean, kind); break;
    case StructureFamily::Path: BuildPathMesh(writer, clean, kind); break;
    case StructureFamily::Garden: BuildGardenMesh(writer, clean, kind); break;
    case StructureFamily::Wildwood: BuildWildwoodMesh(writer, clean, kind); break;
    default: BuildTimberMesh(writer, clean, kind); break;
    }

    if (mesh->Vertices.empty())
        writer.AddBox({0.0f, 0.5f, 0.0f}, {0.5f, 0.5f, 0.5f});

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    KonstruktCpuMesh out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashKonstruktStructure(clean);
    out.BaseColor = Mathematics::Vector4(preset.BaseColorR, preset.BaseColorG, preset.BaseColorB, 1.0f);
    out.Roughness = preset.Roughness;
    out.Metallic = preset.Metallic;
    out.ComputedLift = computedLift;
    out.PartCount = writer.PartCount;
    return out;
}

} // namespace GameEngine::KonstruktJs
