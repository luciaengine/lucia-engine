#include "SurfaceAging/MicroScatterGenerator.h"

#include "LevelDesign/RubbleGenerator.h"
#include "Mathematics/Interpolation.h"
#include "SurfaceAging/SurfaceMaskEvaluator.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace GameEngine::SurfaceAging
{
namespace
{

using Mathematics::Quaternion;
using Mathematics::Vector3;

Vector3 SafeUnit(const Vector3& v, const Vector3& fallback)
{
    const float32 lenSq = v.LengthSquared();
    return std::isfinite(lenSq) && lenSq > 1.0e-12f ? v / std::sqrt(lenSq) : fallback;
}

Vector3 TransformPoint(const Mathematics::Matrix4x4& m, const Vector3& p)
{
    const glm::vec4 r = m.GetGLM() * glm::vec4(p.x, p.y, p.z, 1.0f);
    return Vector3(r.x, r.y, r.z);
}

Vector3 TransformDirection(const Mathematics::Matrix4x4& m, const Vector3& d)
{
    const glm::vec3 r = glm::mat3(m.GetGLM()) * glm::vec3(d.x, d.y, d.z);
    return SafeUnit(Vector3(r.x, r.y, r.z), Vector3(0.0f, 1.0f, 0.0f));
}

Quaternion AlignUpToNormal(const Vector3& normal, float32 yawRadians, float32 alignWeight)
{
    const Vector3 up(0.0f, 1.0f, 0.0f);
    const Vector3 target = SafeUnit(up * (1.0f - alignWeight) + normal * alignWeight, up);
    const float32 dot = std::clamp(Vector3::Dot(up, target), -1.0f, 1.0f);
    Quaternion tilt = Quaternion::Identity();
    if (dot < -0.9999f)
    {
        tilt = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), std::numbers::pi_v<float32>);
    }
    else if (dot < 0.9999f)
    {
        const Vector3 axis = SafeUnit(Vector3::Cross(up, target), Vector3(1.0f, 0.0f, 0.0f));
        tilt = Quaternion::FromAxisAngle(axis, std::acos(dot));
    }
    return (tilt * Quaternion::FromAxisAngle(up, yawRadians)).Normalized();
}

void FinalizeMeshNormalsAndBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
        return;
    Vector3 lo(std::numeric_limits<float32>::max(),
               std::numeric_limits<float32>::max(),
               std::numeric_limits<float32>::max());
    Vector3 hi(std::numeric_limits<float32>::lowest(),
               std::numeric_limits<float32>::lowest(),
               std::numeric_limits<float32>::lowest());
    for (Vertex& v : mesh.Vertices)
    {
        lo.x = std::min(lo.x, v.Position[0]);
        lo.y = std::min(lo.y, v.Position[1]);
        lo.z = std::min(lo.z, v.Position[2]);
        hi.x = std::max(hi.x, v.Position[0]);
        hi.y = std::max(hi.y, v.Position[1]);
        hi.z = std::max(hi.z, v.Position[2]);
    }
    mesh.MinBounds[0] = lo.x;
    mesh.MinBounds[1] = lo.y;
    mesh.MinBounds[2] = lo.z;
    mesh.MaxBounds[0] = hi.x;
    mesh.MaxBounds[1] = hi.y;
    mesh.MaxBounds[2] = hi.z;
}

Mesh BuildDeformedSphereMesh(std::string_view name, uint32 rings, uint32 segs,
                             float32 sx, float32 sy, float32 sz, float32 lumpAmp, uint32 seed)
{
    Mesh mesh;
    mesh.Name = std::string(name);
    for (uint32 r = 0u; r <= rings; ++r)
    {
        const float32 v = static_cast<float32>(r) / static_cast<float32>(rings);
        const float32 phi = v * std::numbers::pi_v<float32>;
        for (uint32 s = 0u; s <= segs; ++s)
        {
            const float32 u = static_cast<float32>(s) / static_cast<float32>(segs);
            const float32 theta = u * 2.0f * std::numbers::pi_v<float32>;
            const Vector3 dir(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            const float32 lump =
                1.0f + lumpAmp * (std::sin(dir.x * 5.0f + static_cast<float32>(seed)) *
                                  std::cos(dir.z * 4.5f) * 0.6f +
                                  std::sin(dir.y * 6.0f) * 0.4f);
            const Vector3 pos(dir.x * sx * lump, (dir.y * sy + sy * 0.6f) * lump, dir.z * sz * lump);
            const Vector3 norm = SafeUnit(Vector3(dir.x / sx, dir.y / sy, dir.z / sz), Vector3(0.0f, 1.0f, 0.0f));

            Vertex vert{};
            vert.Position[0] = pos.x;
            vert.Position[1] = pos.y;
            vert.Position[2] = pos.z;
            vert.Normal[0] = norm.x;
            vert.Normal[1] = norm.y;
            vert.Normal[2] = norm.z;
            vert.TexCoords[0] = u;
            vert.TexCoords[1] = v;
            vert.Tangent[0] = -std::sin(theta);
            vert.Tangent[1] = 0.0f;
            vert.Tangent[2] = std::cos(theta);
            vert.Tangent[3] = 1.0f;
            mesh.Vertices.push_back(vert);
        }
    }
    const uint32 stride = segs + 1u;
    for (uint32 r = 0u; r < rings; ++r)
    {
        for (uint32 s = 0u; s < segs; ++s)
        {
            const uint32 a = r * stride + s;
            const uint32 b = (r + 1u) * stride + s;
            const uint32 c = (r + 1u) * stride + s + 1u;
            const uint32 d = r * stride + s + 1u;
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(d);
        }
    }
    FinalizeMeshNormalsAndBounds(mesh);
    return mesh;
}

Mesh BuildFallenPaintFlakeMesh()
{
    Mesh mesh;
    mesh.Name = "MicroScatterFallenFlake";
    constexpr uint32 kU = 3u;
    constexpr uint32 kV = 2u;
    for (uint32 iu = 0u; iu <= kU; ++iu)
    {
        const float32 u = static_cast<float32>(iu) / static_cast<float32>(kU);
        const float32 x = (u - 0.5f) * 1.4f;
        const float32 y = 0.05f + 0.32f * std::pow(std::fabs(u - 0.45f), 1.6f);
        for (uint32 iv = 0u; iv <= kV; ++iv)
        {
            const float32 v = static_cast<float32>(iv) / static_cast<float32>(kV);
            const float32 z = (v - 0.5f) * (0.95f - 0.35f * u);
            const float32 cupY = 0.10f * (v - 0.5f) * (v - 0.5f);
            Vertex vert{};
            vert.Position[0] = x;
            vert.Position[1] = y + cupY;
            vert.Position[2] = z;
            vert.Normal[0] = 0.0f;
            vert.Normal[1] = 1.0f;
            vert.Normal[2] = 0.0f;
            vert.TexCoords[0] = u;
            vert.TexCoords[1] = v;
            vert.Tangent[0] = 1.0f;
            vert.Tangent[1] = 0.0f;
            vert.Tangent[2] = 0.0f;
            vert.Tangent[3] = 1.0f;
            mesh.Vertices.push_back(vert);
        }
    }
    const uint32 stride = kV + 1u;
    for (uint32 iu = 0u; iu < kU; ++iu)
    {
        for (uint32 iv = 0u; iv < kV; ++iv)
        {
            const uint32 a = iu * stride + iv;
            const uint32 b = (iu + 1u) * stride + iv;
            const uint32 c = (iu + 1u) * stride + iv + 1u;
            const uint32 d = iu * stride + iv + 1u;
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(d);
        }
    }
    FinalizeMeshNormalsAndBounds(mesh);
    return mesh;
}

MicroScatterKind PickMicroScatterKind(const Components::SurfaceAging& config,
                                      const SurfaceAgingMaskSample& masks,
                                      bool nearBelowPeel,
                                      float32 draw01)
{
    const auto& ms = config.MicroScatter;
    std::array<float32, kMicroScatterKindCount> weights{{
        std::max(0.0f, ms.DirtClumpWeight) * (0.35f + masks.Dirt + masks.GroundSplash),
        std::max(0.0f, ms.DebrisChipWeight) * (0.30f + masks.Cavities + masks.EdgeWear),
        std::max(0.0f, ms.FallenFlakeWeight) *
            (config.DecayingPaint.Enabled ? (nearBelowPeel ? 2.5f : (0.15f + masks.PaintDecay)) : 0.0f),
        std::max(0.0f, ms.PebbleWeight) * (0.25f + masks.GroundSplash + masks.Cavities + masks.CurvatureMask),
        std::max(0.0f, ms.SpeckWeight) * 0.65f,
    }};

    float32 sum = 0.0f;
    for (float32 w : weights)
        sum += w;
    if (sum <= 1.0e-5f)
        return MicroScatterKind::SurfaceSpeck;

    float32 target = Math::Clamp01(draw01) * sum;
    for (uint32 i = 0u; i < kMicroScatterKindCount; ++i)
    {
        target -= weights[i];
        if (target <= 0.0f)
            return static_cast<MicroScatterKind>(i);
    }
    return MicroScatterKind::SurfaceSpeck;
}

ColorLinear TintForScatterKind(MicroScatterKind kind, const Components::SurfaceAging& config, float32 jitter01)
{
    const float32 scale = 0.85f + 0.30f * jitter01;
    ColorLinear base(0.4f, 0.38f, 0.34f, 1.0f);
    switch (kind)
    {
    case MicroScatterKind::DirtClump:
        base = config.Dirt.SideMudColor;
        break;
    case MicroScatterKind::DebrisChip:
        base = config.EdgeWear.ExposedColor;
        break;
    case MicroScatterKind::FallenPaintFlake:
        base = config.DecayingPaint.PaintColor;
        break;
    case MicroScatterKind::Pebble:
        base = ColorLinear(0.44f, 0.43f, 0.40f, 1.0f);
        break;
    case MicroScatterKind::SurfaceSpeck:
        base = config.Dirt.TopDustColor;
        break;
    }
    return ColorLinear(Math::Clamp01(base.r * scale),
                       Math::Clamp01(base.g * scale),
                       Math::Clamp01(base.b * scale), 1.0f);
}

bool PassesSlopeFilter(const Vector3& worldNormal, const Vector3& upDir, float32 minSlopeDeg, float32 maxSlopeDeg)
{
    const Vector3 up = SafeUnit(upDir, Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 n = SafeUnit(worldNormal, up);
    const float32 angleDeg =
        std::acos(std::clamp(Vector3::Dot(n, up), -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float32>;
    return angleDeg >= std::min(minSlopeDeg, maxSlopeDeg) && angleDeg <= std::max(minSlopeDeg, maxSlopeDeg);
}

float32 EvaluateScatterSuitability(const Components::SurfaceAging& config,
                                   const SurfaceAgingMaskSample& masks,
                                   float32 signedCurvature,
                                   bool nearBelowPeel)
{
    const auto& ms = config.MicroScatter;
    Components::SurfaceCurvatureSettings curvSettings = config.Curvature;
    curvSettings.Mode = ms.CurvatureMode;
    const float32 scatterCurv = EvaluateCurvatureMask(signedCurvature, curvSettings);

    const float32 score =
        masks.Cavities * ms.CavityWeight +
        masks.Orientation.Top * ms.TopLedgeWeight * 0.75f +
        masks.GroundSplash * ms.GroundBaseWeight +
        (nearBelowPeel ? ms.BelowPeelWeight : 0.0f) +
        scatterCurv * ms.CurvatureWeight;

    const float32 weightNorm =
        std::max(0.5f, ms.CavityWeight + ms.TopLedgeWeight + ms.GroundBaseWeight + ms.CurvatureWeight);
    const float32 normalized = Math::Clamp01(score / (weightNorm * 0.45f));
    return Math::Clamp01(normalized * masks.HeightMask);
}

} // namespace

Mesh BuildMicroScatterArchetypeMesh(MicroScatterKind kind, uint32 seed)
{
    switch (kind)
    {
    case MicroScatterKind::DirtClump:
        return BuildDeformedSphereMesh("MicroScatterDirtClump", 4u, 6u, 0.55f, 0.35f, 0.50f, 0.28f, seed + 1u);
    case MicroScatterKind::DebrisChip:
    {
        LevelDesign::RubbleOptions opts;
        opts.PieceCount = 1u;
        opts.MinRadius = 0.35f;
        opts.MaxRadius = 0.55f;
        opts.Seed = seed + 17u;
        const auto pieces = LevelDesign::GenerateRubblePieces(opts);
        if (!pieces.empty())
        {
            const auto built = LevelDesign::BuildLevelMesh(pieces.front());
            Mesh mesh;
            mesh.Name = "MicroScatterDebrisChip";
            mesh.Vertices.resize(built.Vertices.size());
            for (size_t i = 0u; i < built.Vertices.size(); ++i)
            {
                const auto& s = built.Vertices[i];
                Vertex& d = mesh.Vertices[i];
                d.Position[0] = s.Position.x;
                d.Position[1] = s.Position.y;
                d.Position[2] = s.Position.z;
                d.Normal[0] = s.Normal.x;
                d.Normal[1] = s.Normal.y;
                d.Normal[2] = s.Normal.z;
                d.TexCoords[0] = s.Uv0.x;
                d.TexCoords[1] = s.Uv0.y;
                d.Tangent[0] = s.Tangent.x;
                d.Tangent[1] = s.Tangent.y;
                d.Tangent[2] = s.Tangent.z;
                d.Tangent[3] = s.Tangent.w;
            }
            mesh.Indices.assign(built.Indices.begin(), built.Indices.end());
            FinalizeMeshNormalsAndBounds(mesh);
            return mesh;
        }
        return BuildDeformedSphereMesh("MicroScatterDebrisChip", 3u, 5u, 0.50f, 0.30f, 0.45f, 0.35f, seed + 17u);
    }
    case MicroScatterKind::FallenPaintFlake:
        return BuildFallenPaintFlakeMesh();
    case MicroScatterKind::Pebble:
        return BuildDeformedSphereMesh("MicroScatterPebble", 4u, 7u, 0.55f, 0.32f, 0.44f, 0.12f, seed + 37u);
    case MicroScatterKind::SurfaceSpeck:
        return BuildDeformedSphereMesh("MicroScatterSurfaceSpeck", 2u, 4u, 0.35f, 0.22f, 0.32f, 0.20f, seed + 53u);
    }
    return BuildDeformedSphereMesh("MicroScatterSurfaceSpeck", 2u, 4u, 0.35f, 0.22f, 0.32f, 0.20f, seed + 53u);
}

std::vector<MicroScatterInstance> GenerateMeshMicroScatter(
    const Mesh& sourceMesh,
    const AnalyzedMeshAttributes& attributes,
    const Components::SurfaceAging& config,
    const Mathematics::Matrix4x4& localToWorld,
    float32 groundHeight,
    std::span<const PaintPeelAnchor> peelAnchors,
    const Components::SurfaceAgingBrushMask* brushMask)
{
    std::vector<MicroScatterInstance> out;
    const auto& ms = config.MicroScatter;
    const float32 gi01 = Math::Clamp01(config.GlobalIntensity);
    const float32 scatterT = Math::Clamp01((gi01 - 0.45f) / 0.45f);
    const float32 scatterRamp = scatterT * scatterT * (3.0f - 2.0f * scatterT);
    if (!config.Enabled || !ms.Enabled || ms.Density <= 1.0e-4f || ms.MaxInstances == 0u ||
        scatterRamp <= 1.0e-3f ||
        sourceMesh.Vertices.empty() || sourceMesh.Indices.size() < 3u)
    {
        return out;
    }

    const uint32 triCount = static_cast<uint32>(sourceMesh.Indices.size() / 3u);
    std::vector<float32> cdf(triCount, 0.0f);
    float32 totalArea = 0.0f;
    for (uint32 t = 0u; t < triCount; ++t)
    {
        const uint32 i0 = sourceMesh.Indices[t * 3u + 0u];
        const uint32 i1 = sourceMesh.Indices[t * 3u + 1u];
        const uint32 i2 = sourceMesh.Indices[t * 3u + 2u];
        if (i0 < sourceMesh.Vertices.size() && i1 < sourceMesh.Vertices.size() && i2 < sourceMesh.Vertices.size())
        {
            const Vertex& v0 = sourceMesh.Vertices[i0];
            const Vertex& v1 = sourceMesh.Vertices[i1];
            const Vertex& v2 = sourceMesh.Vertices[i2];
            const Vector3 p0 = TransformPoint(localToWorld, Vector3(v0.Position[0], v0.Position[1], v0.Position[2]));
            const Vector3 p1 = TransformPoint(localToWorld, Vector3(v1.Position[0], v1.Position[1], v1.Position[2]));
            const Vector3 p2 = TransformPoint(localToWorld, Vector3(v2.Position[0], v2.Position[1], v2.Position[2]));
            totalArea += 0.5f * Vector3::Cross(p1 - p0, p2 - p0).Length();
        }
        cdf[t] = totalArea;
    }
    if (totalArea <= 1.0e-6f)
        return out;

    const uint32 maxCount = std::max(1u, static_cast<uint32>(std::min(ms.MaxInstances, 2000u) * scatterRamp));
    const uint32 candidates =
        std::clamp(static_cast<uint32>(totalArea * 90.0f * ms.Density + 96.0f), 64u, std::min(maxCount * 16u, 10000u));
    const float32 scaleMin = std::min(ms.ScaleMin, ms.ScaleMax);
    const float32 scaleMax = std::max(ms.ScaleMin, ms.ScaleMax);
    out.reserve(maxCount);

    for (uint32 idx = 0u; idx < candidates && out.size() < maxCount; ++idx)
    {
        const float32 rTri = Hashing::UnitDraw(config.Seed, 1201u, idx, 0u) * totalArea;
        const auto it = std::lower_bound(cdf.begin(), cdf.end(), rTri);
        const uint32 t = static_cast<uint32>(std::min<size_t>(static_cast<size_t>(it - cdf.begin()), triCount - 1u));

        const uint32 i0 = sourceMesh.Indices[t * 3u + 0u];
        const uint32 i1 = sourceMesh.Indices[t * 3u + 1u];
        const uint32 i2 = sourceMesh.Indices[t * 3u + 2u];
        if (i0 >= sourceMesh.Vertices.size() || i1 >= sourceMesh.Vertices.size() || i2 >= sourceMesh.Vertices.size())
            continue;

        float32 b0 = Hashing::UnitDraw(config.Seed, 1201u, idx, 1u);
        float32 b1 = Hashing::UnitDraw(config.Seed, 1201u, idx, 2u);
        if (b0 + b1 > 1.0f)
        {
            b0 = 1.0f - b0;
            b1 = 1.0f - b1;
        }
        const float32 b2 = 1.0f - b0 - b1;

        const Vertex& v0 = sourceMesh.Vertices[i0];
        const Vertex& v1 = sourceMesh.Vertices[i1];
        const Vertex& v2 = sourceMesh.Vertices[i2];

        const Vector3 localPos(v0.Position[0] * b0 + v1.Position[0] * b1 + v2.Position[0] * b2,
                               v0.Position[1] * b0 + v1.Position[1] * b1 + v2.Position[1] * b2,
                               v0.Position[2] * b0 + v1.Position[2] * b1 + v2.Position[2] * b2);
        const Vector3 localNormal = SafeUnit(
            Vector3(v0.Normal[0] * b0 + v1.Normal[0] * b1 + v2.Normal[0] * b2,
                    v0.Normal[1] * b0 + v1.Normal[1] * b1 + v2.Normal[1] * b2,
                    v0.Normal[2] * b0 + v1.Normal[2] * b1 + v2.Normal[2] * b2),
            Vector3(0.0f, 1.0f, 0.0f));
        const Vector3 worldPos = TransformPoint(localToWorld, localPos);
        const Vector3 worldNormal = TransformDirection(localToWorld, localNormal);

        if (!PassesSlopeFilter(worldNormal, config.Orientation.UpDirection, ms.MinSlopeDeg, ms.MaxSlopeDeg))
            continue;

        SurfaceSampleInput sIn;
        sIn.LocalPosition = localPos;
        sIn.WorldPosition = worldPos;
        sIn.LocalNormal = localNormal;
        sIn.WorldNormal = worldNormal;
        sIn.GroundHeight = groundHeight;
        if (attributes.VertexCount == sourceMesh.Vertices.size())
        {
            sIn.SignedCurvature = attributes.SignedCurvature[i0] * b0 + attributes.SignedCurvature[i1] * b1 +
                                  attributes.SignedCurvature[i2] * b2;
            sIn.Convexity = attributes.Convexity[i0] * b0 + attributes.Convexity[i1] * b1 +
                            attributes.Convexity[i2] * b2;
            sIn.Cavity = attributes.Cavity[i0] * b0 + attributes.Cavity[i1] * b1 +
                         attributes.Cavity[i2] * b2;
            sIn.LocalHeight01 = attributes.LocalHeight[i0] * b0 + attributes.LocalHeight[i1] * b1 +
                                attributes.LocalHeight[i2] * b2;
        }

        // Check whether a peeling paint anchor sits above this upward-facing ledge/base point.
        bool nearBelowPeel = false;
        if (!peelAnchors.empty() && ms.BelowPeelWeight > 1.0e-3f)
        {
            for (const PaintPeelAnchor& peel : peelAnchors)
            {
                if (peel.WorldPosition.y <= worldPos.y + 0.01f)
                    continue;
                const float32 dx = peel.WorldPosition.x - worldPos.x;
                const float32 dz = peel.WorldPosition.z - worldPos.z;
                const float32 dy = peel.WorldPosition.y - worldPos.y;
                if (dx * dx + dz * dz < 0.35f * 0.35f && dy < 3.0f)
                {
                    nearBelowPeel = true;
                    break;
                }
            }
        }

        const SurfaceAgingMaskSample masks = EvaluateSurfaceAgingMasks(config, sIn, brushMask);
        const float32 brush = EvaluateLocalBrushDelta(localPos, brushMask,
                                                      Components::SurfaceAgingMaskLayer::MicroScatter);
        float32 suitability = EvaluateScatterSuitability(config, masks, sIn.SignedCurvature, nearBelowPeel);
        if (brush > 0.0f)
            suitability = Math::Clamp01(suitability + (1.0f - suitability) * brush);
        else if (brush < 0.0f)
            suitability = Math::Clamp01(suitability * (1.0f + brush));

        if (suitability < 0.12f)
            continue;
        if (Hashing::UnitDraw(config.Seed, 1201u, idx, 3u) > suitability * ms.Density)
            continue;

        const MicroScatterKind kind =
            PickMicroScatterKind(config, masks, nearBelowPeel, Hashing::UnitDraw(config.Seed, 1201u, idx, 4u));
        const float32 baseScale =
            Math::Lerp(scaleMin, scaleMax, Hashing::UnitDraw(config.Seed, 1201u, idx, 5u));
        const float32 kindScale = kind == MicroScatterKind::SurfaceSpeck ? 0.45f : 1.0f;
        const float32 yaw =
            Hashing::UnitDraw(config.Seed, 1201u, idx, 6u) * 2.0f * std::numbers::pi_v<float32> * ms.RandomRotation;

        MicroScatterInstance inst{};
        inst.Kind = kind;
        inst.LocalPosition = localPos + localNormal * (baseScale * 0.08f);
        inst.LocalRotation = AlignUpToNormal(localNormal, yaw, ms.NormalAlignment);
        inst.Scale = Vector3(baseScale * kindScale * (0.85f + 0.30f * Hashing::UnitDraw(config.Seed, 1201u, idx, 7u)),
                             baseScale * kindScale * (0.75f + 0.40f * Hashing::UnitDraw(config.Seed, 1201u, idx, 8u)),
                             baseScale * kindScale * (0.85f + 0.30f * Hashing::UnitDraw(config.Seed, 1201u, idx, 9u)));
        inst.Tint = TintForScatterKind(kind, config, Hashing::UnitDraw(config.Seed, 1201u, idx, 10u));
        inst.LodFadeStartMeters = ms.LodFadeStartMeters;
        inst.CullDistanceMeters = ms.CullDistanceMeters;
        out.push_back(inst);
    }

    return out;
}

std::vector<MicroScatterInstance> GenerateTerrainMicroScatter(
    const Terrain::HeightfieldData& heightfield,
    const TerrainHeightfieldFrame& frame,
    const Components::SurfaceAging& config,
    const Vector3& focusCenterWorld,
    float32 scatterRadiusMeters,
    const Components::SurfaceAgingBrushMask* brushMask)
{
    std::vector<MicroScatterInstance> out;
    const auto& ms = config.MicroScatter;
    if (!config.Enabled || !ms.Enabled || ms.Density <= 1.0e-4f || ms.MaxInstances == 0u ||
        heightfield.IsEmpty() || scatterRadiusMeters <= 0.1f)
    {
        return out;
    }

    const uint32 maxCount = std::min(ms.MaxInstances, 2000u);
    const uint32 candidates = std::clamp(static_cast<uint32>(maxCount * 6u), 64u, 8000u);
    const float32 scaleMin = std::min(ms.ScaleMin, ms.ScaleMax);
    const float32 scaleMax = std::max(ms.ScaleMin, ms.ScaleMax);
    out.reserve(maxCount);

    for (uint32 idx = 0u; idx < candidates && out.size() < maxCount; ++idx)
    {
        const float32 r = std::sqrt(Hashing::UnitDraw(config.Seed, 1501u, idx, 0u)) * scatterRadiusMeters;
        const float32 theta = Hashing::UnitDraw(config.Seed, 1501u, idx, 1u) * 2.0f * std::numbers::pi_v<float32>;
        const float32 wx = std::clamp(focusCenterWorld.x + r * std::cos(theta), frame.Origin.x, frame.Origin.x + frame.SizeX);
        const float32 wz = std::clamp(focusCenterWorld.z + r * std::sin(theta), frame.Origin.z, frame.Origin.z + frame.SizeZ);

        const TerrainCurvatureSample tc =
            SampleHeightfieldCurvature(heightfield, frame, wx, wz, config.Curvature.RadiusMeters);
        if (!PassesSlopeFilter(tc.WorldNormal, config.Orientation.UpDirection, ms.MinSlopeDeg, ms.MaxSlopeDeg))
            continue;

        const Vector3 worldPos(wx, tc.WorldHeight, wz);
        const Vector3 localPos = worldPos - frame.Origin;

        SurfaceSampleInput sIn;
        sIn.LocalPosition = localPos;
        sIn.WorldPosition = worldPos;
        sIn.LocalNormal = tc.WorldNormal;
        sIn.WorldNormal = tc.WorldNormal;
        sIn.SignedCurvature = tc.SignedCurvature;
        sIn.Convexity = tc.Convexity;
        sIn.Cavity = tc.Cavity;
        sIn.LocalHeight01 = tc.NormalizedHeight;
        sIn.GroundHeight = frame.Origin.y;

        const SurfaceAgingMaskSample masks = EvaluateSurfaceAgingMasks(config, sIn, brushMask);
        const float32 suitability = EvaluateScatterSuitability(config, masks, tc.SignedCurvature, false);
        if (suitability < 0.14f)
            continue;
        if (Hashing::UnitDraw(config.Seed, 1501u, idx, 2u) > suitability * ms.Density)
            continue;

        const MicroScatterKind kind =
            PickMicroScatterKind(config, masks, false, Hashing::UnitDraw(config.Seed, 1501u, idx, 3u));
        const float32 baseScale = Math::Lerp(scaleMin, scaleMax, Hashing::UnitDraw(config.Seed, 1501u, idx, 4u));
        const float32 yaw =
            Hashing::UnitDraw(config.Seed, 1501u, idx, 5u) * 2.0f * std::numbers::pi_v<float32> * ms.RandomRotation;

        MicroScatterInstance inst{};
        inst.Kind = kind;
        inst.LocalPosition = localPos;
        inst.LocalRotation = AlignUpToNormal(tc.WorldNormal, yaw, ms.NormalAlignment);
        inst.Scale = Vector3(baseScale, baseScale * 0.85f, baseScale);
        inst.Tint = TintForScatterKind(kind, config, Hashing::UnitDraw(config.Seed, 1501u, idx, 6u));
        inst.LodFadeStartMeters = ms.LodFadeStartMeters;
        inst.CullDistanceMeters = ms.CullDistanceMeters;
        out.push_back(inst);
    }

    return out;
}

} // namespace GameEngine::SurfaceAging
