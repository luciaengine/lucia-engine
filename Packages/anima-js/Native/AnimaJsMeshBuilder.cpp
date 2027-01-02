#include "AnimaJsMeshBuilder.h"

#include "AnimaJsAssetCache.h"
#include "AnimaJsCatalog.h"
#include "AnimaJsMotion.h"
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace GameEngine::AnimaJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTau = kPi * 2.0f;

uint64_t HashFloatBits(uint64_t h, float v) noexcept
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Vec3 Add(const Vec3& a, const Vec3& b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(const Vec3& a, const Vec3& b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Scale(const Vec3& a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }

Vec3 Cross(const Vec3& a, const Vec3& b) noexcept
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

Vec3 Normalize(const Vec3& v, const Vec3& fallback = {0.0f, 1.0f, 0.0f}) noexcept
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!std::isfinite(lenSq) || lenSq < 1e-10f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

Vec3 RotateX(const Vec3& v, float angle) noexcept
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {v.x, v.y * c - v.z * s, v.y * s + v.z * c};
}

Vec3 RotateY(const Vec3& v, float angle) noexcept
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}

Vec3 RotateZ(const Vec3& v, float angle) noexcept
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c, v.z};
}

Vec3 TransformBodyPoint(Vec3 p, const AnimalPoseState& pose, float bodyHeaveY) noexcept
{
    p = RotateZ(p, pose.BodyPitch);
    p = RotateX(p, pose.BodyBank);
    p.y += bodyHeaveY;
    return p;
}

Vec3 TransformBodyDir(Vec3 d, const AnimalPoseState& pose) noexcept
{
    d = RotateZ(d, pose.BodyPitch);
    d = RotateX(d, pose.BodyBank);
    return Normalize(d);
}

void PushVertex(Mesh& mesh, const Vec3& pos, const Vec3& nrm, float u, float v)
{
    const Vec3 n = Normalize(nrm);
    const Vec3 ref = (std::fabs(n.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 t = Normalize(Cross(ref, n), {1.0f, 0.0f, 0.0f});

    Vertex vert{};
    vert.Position[0] = pos.x;
    vert.Position[1] = pos.y;
    vert.Position[2] = pos.z;
    vert.Normal[0] = n.x;
    vert.Normal[1] = n.y;
    vert.Normal[2] = n.z;
    vert.TexCoords[0] = u;
    vert.TexCoords[1] = v;
    vert.Tangent[0] = t.x;
    vert.Tangent[1] = t.y;
    vert.Tangent[2] = t.z;
    vert.Tangent[3] = 1.0f;
    mesh.Vertices.push_back(vert);
}

void AddTri(Mesh& mesh, uint32_t i0, uint32_t i1, uint32_t i2)
{
    mesh.Indices.push_back(i0);
    mesh.Indices.push_back(i1);
    mesh.Indices.push_back(i2);
}

// Appends a segmented, organically tapered tube along +X from `origin` with optional sinusoidal spine bend.
void AppendFusiformBody(Mesh& mesh,
                        const Vec3& center,
                        float length,
                        float halfWidth,
                        float halfHeight,
                        int rings,
                        int sectors,
                        float spineBend,
                        const AnimalPoseState& pose,
                        float baseHeave)
{
    const uint32_t baseVertex = static_cast<uint32_t>(mesh.Vertices.size());
    for (int r = 0; r <= rings; ++r)
    {
        const float u = static_cast<float>(r) / static_cast<float>(rings);
        const float x = (u - 0.5f) * length;
        const float profile = std::max(0.06f, std::sin(kPi * u));
        const float taper = std::pow(profile, 0.72f);
        const float zBend = spineBend * length * 0.18f * std::sin(kTau * u + pose.SwimWave);
        const float ry = halfHeight * taper;
        const float rz = halfWidth * taper;

        for (int s = 0; s <= sectors; ++s)
        {
            const float v = static_cast<float>(s) / static_cast<float>(sectors);
            const float ang = v * kTau;
            const float ca = std::cos(ang);
            const float sa = std::sin(ang);

            const Vec3 local = Add(center, {x, ry * ca, rz * sa + zBend});
            const Vec3 localNrm = Normalize({0.18f * std::cos(kPi * u), ca / std::max(1e-4f, ry), sa / std::max(1e-4f, rz)});
            PushVertex(mesh, TransformBodyPoint(local, pose, baseHeave), TransformBodyDir(localNrm, pose), u, v);
        }
    }

    const int stride = sectors + 1;
    for (int r = 0; r < rings; ++r)
    {
        for (int s = 0; s < sectors; ++s)
        {
            const uint32_t i0 = baseVertex + static_cast<uint32_t>(r * stride + s);
            const uint32_t i1 = i0 + static_cast<uint32_t>(stride);
            const uint32_t i2 = i1 + 1u;
            const uint32_t i3 = i0 + 1u;
            AddTri(mesh, i0, i2, i1);
            AddTri(mesh, i0, i3, i2);
        }
    }
}

void AppendEllipsoid(Mesh& mesh,
                     const Vec3& center,
                     const Vec3& radii,
                     int rings,
                     int sectors,
                     const AnimalPoseState& pose,
                     float baseHeave,
                     float headPitch = 0.0f,
                     float headYaw = 0.0f,
                     const Vec3& pivot = {0.0f, 0.0f, 0.0f})
{
    const uint32_t baseVertex = static_cast<uint32_t>(mesh.Vertices.size());
    for (int r = 0; r <= rings; ++r)
    {
        const float u = static_cast<float>(r) / static_cast<float>(rings);
        const float phi = u * kPi;
        const float sp = std::sin(phi);
        const float cp = std::cos(phi);

        for (int s = 0; s <= sectors; ++s)
        {
            const float v = static_cast<float>(s) / static_cast<float>(sectors);
            const float theta = v * kTau;
            const float st = std::sin(theta);
            const float ct = std::cos(theta);

            Vec3 local = {
                center.x + radii.x * sp * ct,
                center.y + radii.y * cp,
                center.z + radii.z * sp * st
            };
            Vec3 nrm = Normalize({sp * ct, cp, sp * st});

            if (headPitch != 0.0f || headYaw != 0.0f)
            {
                local = Sub(local, pivot);
                local = RotateY(RotateZ(local, headPitch), headYaw);
                local = Add(local, pivot);
                nrm = RotateY(RotateZ(nrm, headPitch), headYaw);
            }

            PushVertex(mesh, TransformBodyPoint(local, pose, baseHeave), TransformBodyDir(nrm, pose), u, v);
        }
    }

    const int stride = sectors + 1;
    for (int r = 0; r < rings; ++r)
    {
        for (int s = 0; s < sectors; ++s)
        {
            const uint32_t i0 = baseVertex + static_cast<uint32_t>(r * stride + s);
            const uint32_t i1 = i0 + static_cast<uint32_t>(stride);
            const uint32_t i2 = i1 + 1u;
            const uint32_t i3 = i0 + 1u;
            AddTri(mesh, i0, i1, i2);
            AddTri(mesh, i0, i2, i3);
        }
    }
}

void AppendSegmentCylinder(Mesh& mesh,
                           const Vec3& a,
                           const Vec3& b,
                           float radiusA,
                           float radiusB,
                           int sides,
                           const AnimalPoseState& pose,
                           float baseHeave)
{
    const Vec3 axis = Sub(b, a);
    const Vec3 dir = Normalize(axis, {0.0f, -1.0f, 0.0f});
    const Vec3 up = (std::fabs(dir.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 right = Normalize(Cross(up, dir), {1.0f, 0.0f, 0.0f});
    const Vec3 fwd = Normalize(Cross(dir, right), {0.0f, 0.0f, 1.0f});

    const uint32_t baseVertex = static_cast<uint32_t>(mesh.Vertices.size());
    for (int ring = 0; ring <= 1; ++ring)
    {
        const Vec3 center = (ring == 0) ? a : b;
        const float rad = (ring == 0) ? radiusA : radiusB;
        const float u = static_cast<float>(ring);
        for (int s = 0; s <= sides; ++s)
        {
            const float v = static_cast<float>(s) / static_cast<float>(sides);
            const float ang = v * kTau;
            const float ca = std::cos(ang);
            const float sa = std::sin(ang);
            const Vec3 radial = Add(Scale(right, ca), Scale(fwd, sa));
            const Vec3 local = Add(center, Scale(radial, rad));
            PushVertex(mesh, TransformBodyPoint(local, pose, baseHeave), TransformBodyDir(radial, pose), u, v);
        }
    }

    const int stride = sides + 1;
    for (int s = 0; s < sides; ++s)
    {
        const uint32_t i0 = baseVertex + static_cast<uint32_t>(s);
        const uint32_t i1 = i0 + static_cast<uint32_t>(stride);
        const uint32_t i2 = i1 + 1u;
        const uint32_t i3 = i0 + 1u;
        AddTri(mesh, i0, i2, i1);
        AddTri(mesh, i0, i3, i2);
    }
}

void AppendWingPanel(Mesh& mesh,
                     const Vec3& shoulder,
                     float sideSign,
                     float halfSpan,
                     float chord,
                     float thickness,
                     float elevRad,
                     float sweepRad,
                     float pitchRad,
                     float foldFactor,
                     int spanSegs,
                     const AnimalPoseState& pose,
                     float baseHeave)
{
    const float effectiveSpan = std::max(chord * 0.15f, halfSpan * (1.0f - 0.58f * std::clamp(foldFactor, 0.0f, 1.0f)));
    const float sweptBack = effectiveSpan * std::sin(sweepRad) + foldFactor * halfSpan * 0.45f;
    const uint32_t baseVertex = static_cast<uint32_t>(mesh.Vertices.size());

    // Build top and bottom airfoiled surfaces so wings read well from every angle without needing culling tricks.
    for (int sideIdx = 0; sideIdx < 2; ++sideIdx)
    {
        const float ySign = (sideIdx == 0) ? 1.0f : -1.0f;
        for (int i = 0; i <= spanSegs; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(spanSegs);
            const float taper = 1.0f - 0.72f * u * u;
            const float localChord = chord * taper;
            const float localThick = thickness * (1.0f - 0.65f * u) * ySign;

            const Vec3 leadingBase = {localChord * 0.38f - sweptBack * u, localThick, sideSign * effectiveSpan * u};
            const Vec3 trailingBase = {-localChord * 0.62f - sweptBack * u, localThick * 0.35f, sideSign * effectiveSpan * u};

            const Vec3 leadRot = Add(shoulder, RotateX(RotateZ(leadingBase, pitchRad), -sideSign * elevRad));
            const Vec3 trailRot = Add(shoulder, RotateX(RotateZ(trailingBase, pitchRad), -sideSign * elevRad));

            const Vec3 nrm = RotateX(RotateZ({0.0f, ySign, 0.0f}, pitchRad), -sideSign * elevRad);
            PushVertex(mesh, TransformBodyPoint(leadRot, pose, baseHeave), TransformBodyDir(nrm, pose), u, 0.0f);
            PushVertex(mesh, TransformBodyPoint(trailRot, pose, baseHeave), TransformBodyDir(nrm, pose), u, 1.0f);
        }
    }

    const int ringVerts = (spanSegs + 1) * 2;
    // Top skin
    for (int i = 0; i < spanSegs; ++i)
    {
        const uint32_t a = baseVertex + static_cast<uint32_t>(i * 2);
        const uint32_t b = a + 1u;
        const uint32_t c = a + 3u;
        const uint32_t d = a + 2u;
        if (sideSign > 0.0f) { AddTri(mesh, a, d, c); AddTri(mesh, a, c, b); }
        else { AddTri(mesh, a, c, d); AddTri(mesh, a, b, c); }
    }
    // Bottom skin
    const uint32_t botBase = baseVertex + static_cast<uint32_t>(ringVerts);
    for (int i = 0; i < spanSegs; ++i)
    {
        const uint32_t a = botBase + static_cast<uint32_t>(i * 2);
        const uint32_t b = a + 1u;
        const uint32_t c = a + 3u;
        const uint32_t d = a + 2u;
        if (sideSign > 0.0f) { AddTri(mesh, a, c, d); AddTri(mesh, a, b, c); }
        else { AddTri(mesh, a, d, c); AddTri(mesh, a, c, b); }
    }
}

void AppendTail(Mesh& mesh,
                const ArchetypeProportions& arch,
                const AnimalPoseState& pose,
                float baseHeave,
                int detailSegs)
{
    if (arch.TailLength <= 1e-4f)
        return;

    const Vec3 root = {-arch.BodyLength * 0.45f, 0.0f, 0.0f};
    const Vec3 tipDir = RotateY(RotateZ({-arch.TailLength, 0.0f, 0.0f}, pose.TailPitch), pose.TailYaw);
    const Vec3 tip = Add(root, tipDir);

    if (arch.FanTail || arch.ForkedTail)
    {
        const int blades = arch.FanTail ? 5 : 2;
        const float spread = arch.FanTail ? 0.55f : 0.28f;
        for (int i = 0; i < blades; ++i)
        {
            const float f = (blades > 1) ? (static_cast<float>(i) / static_cast<float>(blades - 1) - 0.5f) : 0.0f;
            const Vec3 bDir = RotateY(tipDir, f * spread * 2.0f);
            const Vec3 bTip = Add(root, bDir);
            AppendSegmentCylinder(mesh, root, bTip, arch.BodyWidth * 0.08f, arch.BodyWidth * 0.03f,
                                  std::max(4, detailSegs / 2), pose, baseHeave);
        }
    }
    else
    {
        const float baseRad = arch.BushyTail ? arch.BodyWidth * 0.34f : arch.BodyWidth * 0.18f;
        const float tipRad = arch.BushyTail ? arch.BodyWidth * 0.24f : arch.BodyWidth * 0.05f;
        AppendSegmentCylinder(mesh, root, tip, baseRad, tipRad, std::max(5, detailSegs / 2), pose, baseHeave);
    }
}

} // namespace

uint64_t HashAnimaCreature(const Components::AnimaCreature& comp)
{
    Components::AnimaCreature clean = comp;
    SanitizeAnimaCreature(clean);

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.SpeciesIndex);
    h = Hashing::HashCombine(h, clean.Activity);
    h = Hashing::HashCombine(h, clean.DetailLevel);
    h = Hashing::HashCombine(h, clean.Seed);
    h = HashFloatBits(h, clean.Scale);
    h = HashFloatBits(h, clean.Phase);
    h = HashFloatBits(h, clean.AnimationSpeed);
    h = HashFloatBits(h, clean.WingbeatScale);
    h = HashFloatBits(h, clean.StrideAmplitude);
    h = HashFloatBits(h, clean.BodyTilt);
    h = HashFloatBits(h, clean.WingSpread);
    h = HashFloatBits(h, clean.TailSway);
    h = HashFloatBits(h, clean.GaitDuty);
    h = HashFloatBits(h, clean.ColorTintR);
    h = HashFloatBits(h, clean.ColorTintG);
    h = HashFloatBits(h, clean.ColorTintB);
    h = HashFloatBits(h, clean.Roughness);
    h = HashFloatBits(h, clean.Metallic);
    h = Hashing::HashCombine(h, clean.Playing ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.PreferSculpted ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.Revision);
    h = Hashing::HashCombine(h, AnimaJsAssetCache::Get().GetCacheRevision());
    return (h == 0u) ? 1u : h;
}

namespace
{

bool IsPartName(std::string_view part, std::string_view target) noexcept
{
    if (part.size() < target.size())
        return false;
    return part.find(target) != std::string_view::npos;
}

bool TryBuildFromUpstreamGlb(const Components::AnimaCreature& clean,
                             const AnimalSettings& settings,
                             const SpeciesInfo& sp,
                             const ArchetypeProportions& arch,
                             const AnimalPoseState& pose,
                             bool allowNetworkDownload,
                             AnimaCreatureCpuMesh& out)
{
    const AnimaSpeciesAssetQuery query =
        AnimaJsAssetCache::Get().GetSpeciesAsset(settings.SpeciesIndex,
                                                 settings.PreferSculpted,
                                                 allowNetworkDownload);
    if (query.State != AnimaAssetState::Ready || !query.Asset || query.Asset->Parts.empty())
        return false;

    const AnimaGlbSpeciesAsset& asset = *query.Asset;
    const bool isBird = (sp.Kind == AnimalKind::Bird);
    const bool isFlight = (settings.Activity == AnimalActivity::Flight) ||
                          (settings.Activity == AnimalActivity::Auto && sp.DefaultActivity == AnimalActivity::Flight);
    const bool isRestPose = (!settings.Playing && std::fabs(settings.Phase) < 1e-5f);

    bool hasNeckAir = false;
    bool hasTuckedNeck = false;
    bool hasTrailing = false;
    for (const AnimaGlbPart& part : asset.Parts)
    {
        if (part.Part == "neckAir") hasNeckAir = true;
        else if (part.Part == "tuckedNeck") hasTuckedNeck = true;
        else if (part.Part == "trailing") hasTrailing = true;
    }

    auto shouldSkipPart = [&](const AnimaGlbPart& part) -> bool {
        if (part.Part == "veil" && !isFlight)
            return true;
        if (isBird)
        {
            if (!isFlight)
            {
                if (part.Part == "armL" || part.Part == "handL" ||
                    part.Part == "armR" || part.Part == "handR" ||
                    part.Part == "trailing" || part.Part == "neckAir" ||
                    part.Part == "tuckedNeck")
                    return true;
            }
            else
            {
                if (part.Part == "mantle")
                    return true;
                if ((hasNeckAir || hasTuckedNeck) && part.Part == "neck")
                    return true;
                if (hasTrailing && (part.Part == "feet" || part.Part == "tibia" || part.Part == "shank"))
                    return true;
            }
        }
        return false;
    };

    const float hipHalfZ = (asset.HipWidth > 0.0f) ? (asset.HipWidth * 0.334f) : 0.008f;
    auto isPairedBirdLegPart = [&](const AnimaGlbPart& part) -> bool {
        return isBird && part.Copies == 2u &&
               (part.Part == "feet" || part.Part == "tibia" ||
                part.Part == "shank" || part.Part == "trailing");
    };

    bool anyVertexColors = false;
    size_t totalVerts = 0u;
    size_t totalIndices = 0u;
    float restMinY = 1e30f;

    for (const AnimaGlbPart& part : asset.Parts)
    {
        if (shouldSkipPart(part))
            continue;
        if (part.HasVertexColors)
            anyVertexColors = true;
        const size_t vc = part.Positions.size() / 3u;
        const size_t emitCopies = isPairedBirdLegPart(part) ? 2u : 1u;
        totalVerts += vc * emitCopies;
        totalIndices += part.Indices.size() * emitCopies;
        for (size_t i = 0u; i < vc; ++i)
            restMinY = std::min(restMinY, part.Positions[i * 3u + 1u] + part.Pivot[1]);
    }
    if (totalVerts == 0u || totalIndices < 3u)
        return false;

    const float groundOffset = asset.HasFoot ? -asset.Foot
                             : (restMinY < 1e29f ? -restMinY : 0.0f);

    float minAxisZ = 1e30f, maxAxisZ = -1e30f;
    float minAxisX = 1e30f, maxAxisX = -1e30f;
    for (const AnimaGlbPart& part : asset.Parts)
    {
        if (shouldSkipPart(part))
            continue;
        const size_t vc = part.Positions.size() / 3u;
        for (size_t i = 0u; i < vc; ++i)
        {
            minAxisX = std::min(minAxisX, part.Positions[i * 3u + 0u] + part.Pivot[0]);
            maxAxisX = std::max(maxAxisX, part.Positions[i * 3u + 0u] + part.Pivot[0]);
            minAxisZ = std::min(minAxisZ, part.Positions[i * 3u + 2u] + part.Pivot[2]);
            maxAxisZ = std::max(maxAxisZ, part.Positions[i * 3u + 2u] + part.Pivot[2]);
        }
    }
    const float spanX = std::max(1e-4f, maxAxisX - minAxisX);
    const float spanZ = std::max(1e-4f, maxAxisZ - minAxisZ);
    const bool bodyAlongZ = spanZ >= spanX;
    const float bodySpan = bodyAlongZ ? spanZ : spanX;
    const float bodyCenterAxis = bodyAlongZ ? 0.5f * (minAxisZ + maxAxisZ) : 0.5f * (minAxisX + maxAxisX);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = std::string("AnimaCreature_GLB_") + sp.Key;
    mesh->Vertices.reserve(totalVerts);
    mesh->Indices.reserve(totalIndices);
    if (anyVertexColors)
        mesh->Color0.reserve(totalVerts * 4u);

    const float wingScale = std::clamp(settings.WingSpread, 0.0f, 1.8f);
    const float bodyHeaveY = isRestPose ? 0.0f : (pose.BodyHeave * 0.35f);
    const float gentlePitch = isRestPose ? 0.0f : (pose.BodyPitch * 0.25f);
    const float gentleBank = isRestPose ? 0.0f : (pose.BodyBank * 0.25f);
    const float bendAmp = isRestPose ? 0.0f : ((pose.SpineBend + pose.SwimWave * 0.45f) * 0.08f * bodySpan);
    const bool hasMultiParts = asset.Parts.size() > 1u;

    for (const AnimaGlbPart& part : asset.Parts)
    {
        if (shouldSkipPart(part))
            continue;
        const size_t vc = part.Positions.size() / 3u;
        if (vc == 0u || part.Indices.empty())
            continue;

        const bool isBirdWingPart = isBird && isFlight &&
                                    (part.Part == "armL" || part.Part == "handL" ||
                                     part.Part == "armR" || part.Part == "handR");
        const bool isWing = !isRestPose && hasMultiParts &&
                            (isBirdWingPart || IsPartName(part.Part, "wing") || IsPartName(part.Part, "elytr"));
        const bool isHindWing = isWing && IsPartName(part.Part, "hind");
        const bool isHead = !isRestPose && hasMultiParts && IsPartName(part.Part, "head") &&
                            (std::fabs(pose.HeadPitch) >= 1e-4f || std::fabs(pose.HeadYaw) >= 1e-4f);
        const bool isTail = !isRestPose && hasMultiParts && IsPartName(part.Part, "tail") &&
                            (std::fabs(pose.TailPitch) >= 1e-4f || std::fabs(pose.TailYaw) >= 1e-4f);

        float sideSign = 1.0f;
        if (part.Part == "armL" || part.Part == "handL" || part.Side == "left" || part.Side == "l" || part.Side == "L")
            sideSign = -1.0f;
        else if (part.Part == "armR" || part.Part == "handR" || part.Side == "right" || part.Side == "r" || part.Side == "R")
            sideSign = 1.0f;
        else if (part.Pivot[2] < -1e-4f)
            sideSign = -1.0f;

        const float wingElev = (isHindWing ? pose.HindWingElevation : pose.WingElevation) * wingScale * 0.65f;
        const float wingPitch = pose.WingPitch * 0.5f;

        const bool pairedLeg = isPairedBirdLegPart(part);
        const int copyCount = pairedLeg ? 2 : 1;

        for (int copyIdx = 0; copyIdx < copyCount; ++copyIdx)
        {
            const uint32_t baseVertex = static_cast<uint32_t>(mesh->Vertices.size());
            const float zOffset = pairedLeg ? (copyIdx == 0 ? -hipHalfZ : hipHalfZ) : 0.0f;
            const Vec3 pivot{part.Pivot[0], part.Pivot[1], part.Pivot[2] + zOffset};

            for (size_t i = 0u; i < vc; ++i)
            {
                Vec3 p{part.Positions[i * 3u + 0u],
                       part.Positions[i * 3u + 1u],
                       part.Positions[i * 3u + 2u]};
                Vec3 n{0.0f, 1.0f, 0.0f};
                if (part.Normals.size() == vc * 3u)
                {
                    n = {part.Normals[i * 3u + 0u],
                         part.Normals[i * 3u + 1u],
                         part.Normals[i * 3u + 2u]};
                }

                if (isWing)
                {
                    if (bodyAlongZ)
                    {
                        p = RotateZ(p, -sideSign * wingElev);
                        n = RotateZ(n, -sideSign * wingElev);
                        p = RotateX(p, wingPitch);
                        n = RotateX(n, wingPitch);
                    }
                    else
                    {
                        p = RotateX(p, -sideSign * wingElev);
                        n = RotateX(n, -sideSign * wingElev);
                        p = RotateZ(p, wingPitch);
                        n = RotateZ(n, wingPitch);
                    }
                }
                else if (isHead)
                {
                    p = RotateY(RotateX(p, pose.HeadPitch * 0.35f), pose.HeadYaw * 0.35f);
                    n = RotateY(RotateX(n, pose.HeadPitch * 0.35f), pose.HeadYaw * 0.35f);
                }
                else if (isTail)
                {
                    p = RotateY(RotateX(p, pose.TailPitch * 0.35f), pose.TailYaw * 0.35f);
                    n = RotateY(RotateX(n, pose.TailPitch * 0.35f), pose.TailYaw * 0.35f);
                }

                p = Add(p, pivot);

                if (!isRestPose && !hasMultiParts)
                {
                    const float axisCoord = ((bodyAlongZ ? p.z : p.x) - bodyCenterAxis) / bodySpan;
                    const float wave = std::sin(axisCoord * kPi * 2.0f) * bendAmp;
                    if (bodyAlongZ)
                        p.x += wave;
                    else
                        p.z += wave;
                }

                if (!isRestPose)
                {
                    // Subtle whole-body pitch/bank keeping mesh watertight
                    p = RotateX(p, bodyAlongZ ? gentlePitch : gentleBank);
                    p = RotateZ(p, bodyAlongZ ? gentleBank : gentlePitch);
                    n = RotateX(n, bodyAlongZ ? gentlePitch : gentleBank);
                    n = RotateZ(n, bodyAlongZ ? gentleBank : gentlePitch);
                }

                p.y += groundOffset + bodyHeaveY;
                p = Scale(p, settings.Scale);

                const float u = part.HasTexCoords ? part.TexCoords[i * 2u + 0u] : 0.0f;
                const float v = part.HasTexCoords ? part.TexCoords[i * 2u + 1u] : 0.0f;
                PushVertex(*mesh, p, n, u, v);

                if (anyVertexColors)
                {
                    if (part.HasVertexColors)
                    {
                        mesh->Color0.push_back(part.Colors[i * 4u + 0u]);
                        mesh->Color0.push_back(part.Colors[i * 4u + 1u]);
                        mesh->Color0.push_back(part.Colors[i * 4u + 2u]);
                        mesh->Color0.push_back(part.Colors[i * 4u + 3u]);
                    }
                    else
                    {
                        mesh->Color0.push_back(1.0f);
                        mesh->Color0.push_back(1.0f);
                        mesh->Color0.push_back(1.0f);
                        mesh->Color0.push_back(1.0f);
                    }
                }
            }

            for (uint32_t idx : part.Indices)
            {
                if (idx < vc)
                    mesh->Indices.push_back(baseVertex + idx);
            }
        }
    }

    if (mesh->Vertices.empty() || mesh->Indices.size() < 3u)
        return false;

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    out.VertexCount = static_cast<uint32_t>(mesh->Vertices.size());
    out.CpuMesh = std::move(mesh);
    out.AlbedoTexture = asset.AlbedoTexture;
    out.LocalBounds = bounds;
    out.Revision = HashAnimaCreature(clean);
    out.BaseColor = Mathematics::Vector4(
        std::clamp(settings.ColorTintR, 0.0f, 2.0f),
        std::clamp(settings.ColorTintG, 0.0f, 2.0f),
        std::clamp(settings.ColorTintB, 0.0f, 2.0f),
        1.0f);
    out.Roughness = std::clamp(settings.Roughness, 0.04f, 1.0f);
    out.Metallic = std::clamp(std::max(settings.Metallic, asset.Metallic), 0.0f, 1.0f);
    out.DoubleSided = asset.DoubleSided || (arch.WingPairs > 0u);
    out.UsedUpstreamGlb = true;
    out.IsSculpted = asset.IsSculpted;
    return true;
}

} // namespace

AnimaCreatureCpuMesh BuildAnimaCreature(const Components::AnimaCreature& comp,
                                        bool allowNetworkDownload)
{
    Components::AnimaCreature clean = comp;
    SanitizeAnimaCreature(clean);

    const AnimalSettings settings = ToAnimalSettings(clean);
    const SpeciesInfo& sp = GetSpeciesByIndex(settings.SpeciesIndex);
    const ArchetypeProportions arch = GetArchetypeProportions(sp);
    const AnimalPoseState pose = EvaluateAnimaPose(settings);

    AnimaCreatureCpuMesh upstreamOut{};
    if (TryBuildFromUpstreamGlb(clean, settings, sp, arch, pose, allowNetworkDownload, upstreamOut))
        return upstreamOut;

    const int rings = (settings.DetailLevel == AnimalDetailLevel::Low) ? 6
                    : (settings.DetailLevel == AnimalDetailLevel::High) ? 14 : 10;
    const int sectors = (settings.DetailLevel == AnimalDetailLevel::Low) ? 8
                      : (settings.DetailLevel == AnimalDetailLevel::High) ? 16 : 12;
    const int wingSegs = (settings.DetailLevel == AnimalDetailLevel::Low) ? 3
                       : (settings.DetailLevel == AnimalDetailLevel::High) ? 8 : 5;
    const int legSides = (settings.DetailLevel == AnimalDetailLevel::Low) ? 5
                       : (settings.DetailLevel == AnimalDetailLevel::High) ? 8 : 6;

    const float baseHeave = arch.LegLength + arch.BodyHeight * 0.5f + pose.BodyHeave;

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = std::string("AnimaCreature_") + sp.Key;

    // 1. Torso / Fusiform Body
    AppendFusiformBody(*mesh, {0.0f, 0.0f, 0.0f}, arch.BodyLength,
                       arch.BodyWidth * 0.5f, arch.BodyHeight * 0.5f,
                       rings, sectors, pose.SpineBend, pose, baseHeave);

    // 2. Neck & Head
    const Vec3 neckRoot = {arch.BodyLength * 0.42f, arch.BodyHeight * 0.14f, 0.0f};
    const Vec3 headCenter = {
        neckRoot.x + arch.NeckLength + arch.HeadRadius * 0.65f,
        neckRoot.y + arch.NeckLength * 0.35f,
        0.0f
    };
    if (arch.NeckLength > 1e-4f)
    {
        AppendSegmentCylinder(*mesh, neckRoot, headCenter,
                              arch.BodyWidth * 0.24f, arch.HeadRadius * 0.62f,
                              legSides, pose, baseHeave);
    }
    AppendEllipsoid(*mesh, headCenter,
                    {arch.HeadRadius * 1.15f, arch.HeadRadius * 0.92f, arch.HeadRadius * 0.90f},
                    std::max(5, rings / 2), std::max(6, sectors / 2),
                    pose, baseHeave, pose.HeadPitch, pose.HeadYaw, neckRoot);

    // 3. Distinctive head features: beak, ears, antennae, shell
    if (arch.HasBeak)
    {
        const Vec3 beakBase = Add(headCenter, {arch.HeadRadius * 0.95f, -arch.HeadRadius * 0.08f, 0.0f});
        const Vec3 beakTip = Add(headCenter, {arch.HeadRadius * 2.15f, -arch.HeadRadius * 0.18f, 0.0f});
        AppendSegmentCylinder(*mesh, beakBase, beakTip,
                              arch.HeadRadius * 0.26f, arch.HeadRadius * 0.04f,
                              5, pose, baseHeave);
    }
    if (arch.HasEars)
    {
        for (float side : {-1.0f, 1.0f})
        {
            const Vec3 earBase = Add(headCenter, {-arch.HeadRadius * 0.25f, arch.HeadRadius * 0.72f, side * arch.HeadRadius * 0.48f});
            const Vec3 earTip = Add(earBase, {-arch.HeadRadius * 0.18f, arch.HeadRadius * 0.95f, side * arch.HeadRadius * 0.14f});
            AppendSegmentCylinder(*mesh, earBase, earTip,
                                  arch.HeadRadius * 0.26f, arch.HeadRadius * 0.06f,
                                  5, pose, baseHeave);
        }
    }
    if (arch.HasAntennae)
    {
        for (float side : {-1.0f, 1.0f})
        {
            const Vec3 antBase = Add(headCenter, {arch.HeadRadius * 0.65f, arch.HeadRadius * 0.45f, side * arch.HeadRadius * 0.35f});
            const Vec3 antTip = Add(antBase, {arch.HeadRadius * 2.2f, arch.HeadRadius * 0.95f, side * arch.HeadRadius * 1.1f});
            AppendSegmentCylinder(*mesh, antBase, antTip,
                                  arch.HeadRadius * 0.09f, arch.HeadRadius * 0.03f,
                                  4, pose, baseHeave);
        }
    }
    if (arch.HasShell)
    {
        AppendEllipsoid(*mesh, {-arch.BodyLength * 0.08f, arch.BodyHeight * 0.78f, 0.0f},
                        {arch.BodyWidth * 1.45f, arch.BodyHeight * 1.25f, arch.BodyWidth * 1.20f},
                        std::max(6, rings / 2 + 2), std::max(8, sectors / 2 + 2),
                        pose, baseHeave);
    }

    // 4. Wings / Fins
    if (arch.WingPairs > 0u && arch.WingSpan > 1e-4f)
    {
        const float halfSpan = arch.WingSpan * 0.5f;
        const float thick = std::max(0.0015f, arch.WingChord * 0.08f);
        for (float side : {-1.0f, 1.0f})
        {
            const Vec3 shoulder = {arch.BodyLength * 0.12f, arch.BodyHeight * 0.22f, side * arch.BodyWidth * 0.38f};
            AppendWingPanel(*mesh, shoulder, side, halfSpan, arch.WingChord, thick,
                            pose.WingElevation, pose.WingSweep, pose.WingPitch, pose.WingFold,
                            wingSegs, pose, baseHeave);
            if (arch.WingPairs > 1u)
            {
                const Vec3 hindShoulder = {-arch.BodyLength * 0.08f, arch.BodyHeight * 0.18f, side * arch.BodyWidth * 0.34f};
                AppendWingPanel(*mesh, hindShoulder, side, halfSpan * 0.88f, arch.WingChord * 0.84f, thick,
                                pose.HindWingElevation, pose.WingSweep * 0.85f, pose.WingPitch * 0.9f, pose.WingFold,
                                wingSegs, pose, baseHeave);
            }
        }
        if (arch.HasFins)
        {
            const Vec3 dorsalBase = {0.0f, arch.BodyHeight * 0.45f, 0.0f};
            const Vec3 dorsalTip = {-arch.BodyLength * 0.14f, arch.BodyHeight * 0.95f, 0.0f};
            AppendSegmentCylinder(*mesh, dorsalBase, dorsalTip,
                                  arch.BodyWidth * 0.22f, arch.BodyWidth * 0.04f, 4, pose, baseHeave);
        }
    }

    // 5. Limbs (bipedal, quadrupedal, or hexapod alternating tripod)
    const uint8_t legCount = pose.ActiveLegs;
    if (legCount > 0u && arch.LegLength > 1e-4f)
    {
        for (uint8_t i = 0u; i < legCount; ++i)
        {
            const float side = (i % 2u == 0u) ? -1.0f : 1.0f;
            float xAnchor = 0.0f;
            if (legCount == 2u)
                xAnchor = -arch.BodyLength * 0.06f;
            else if (legCount == 4u)
                xAnchor = (i < 2u) ? (arch.BodyLength * 0.28f) : (-arch.BodyLength * 0.30f);
            else
            {
                const int row = static_cast<int>(i / 2u);
                xAnchor = (row == 0) ? arch.BodyLength * 0.22f : (row == 1 ? 0.0f : -arch.BodyLength * 0.22f);
            }

            const Vec3 hip = {xAnchor, -arch.BodyHeight * 0.28f, side * arch.BodyWidth * 0.38f};
            const float swing = pose.LegSwings[i];
            const float lift = pose.LegLifts[i];
            const float zSpread = (legCount == 6u) ? (side * arch.LegLength * 0.42f) : 0.0f;
            const Vec3 knee = {
                hip.x + std::sin(swing) * arch.LegLength * 0.45f,
                hip.y - arch.LegLength * 0.50f + lift * 0.55f,
                hip.z + zSpread * 0.65f
            };
            const Vec3 foot = {
                hip.x + std::sin(swing) * arch.LegLength * 0.72f,
                hip.y - arch.LegLength * 0.96f + lift,
                hip.z + zSpread
            };
            const float rTop = std::max(0.0012f, arch.BodyWidth * ((legCount == 6u) ? 0.09f : 0.16f));
            const float rMid = rTop * 0.72f;
            const float rFoot = rTop * 0.52f;
            AppendSegmentCylinder(*mesh, hip, knee, rTop, rMid, legSides, pose, baseHeave);
            AppendSegmentCylinder(*mesh, knee, foot, rMid, rFoot, legSides, pose, baseHeave);
        }
    }

    // 6. Tail
    AppendTail(*mesh, arch, pose, baseHeave, sectors);

    // Apply uniform species scale cleanly to vertex positions
    if (std::fabs(settings.Scale - 1.0f) > 1e-4f)
    {
        for (Vertex& v : mesh->Vertices)
        {
            v.Position[0] *= settings.Scale;
            v.Position[1] *= settings.Scale;
            v.Position[2] *= settings.Scale;
        }
    }

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    AnimaCreatureCpuMesh out{};
    out.VertexCount = static_cast<uint32_t>(mesh->Vertices.size());
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.Revision = HashAnimaCreature(clean);
    out.BaseColor = Mathematics::Vector4(
        std::clamp(arch.BaseColorR * settings.ColorTintR, 0.0f, 1.0f),
        std::clamp(arch.BaseColorG * settings.ColorTintG, 0.0f, 1.0f),
        std::clamp(arch.BaseColorB * settings.ColorTintB, 0.0f, 1.0f),
        1.0f);
    // Blend roughness/metallic lightly with authored values (preserving defaults at neutral settings).
    out.Roughness = std::clamp(settings.Roughness, 0.04f, 1.0f);
    out.Metallic = std::clamp(std::max(settings.Metallic, arch.Metallic * 0.5f), 0.0f, 1.0f);
    out.DoubleSided = (arch.WingPairs > 0u);
    out.UsedUpstreamGlb = false;
    out.IsSculpted = false;
    return out;
}

} // namespace GameEngine::AnimaJs
