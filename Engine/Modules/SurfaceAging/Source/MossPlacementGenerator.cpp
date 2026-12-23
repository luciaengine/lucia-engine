#include "SurfaceAging/MossPlacementGenerator.h"

#include "Mathematics/Interpolation.h"
#include "SurfaceAging/SurfaceMaskEvaluator.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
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

Quaternion AlignNormalWithYaw(const Vector3& normal, float32 yawRadians)
{
    const Vector3 up(0.0f, 1.0f, 0.0f);
    const Vector3 target = SafeUnit(normal, up);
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

Components::SurfaceMossSpecies ResolveSpecies(Components::SurfaceMossSpecies requested, uint32 drawIndex, uint32 seed)
{
    if (requested != Components::SurfaceMossSpecies::Mixed)
        return requested;
    const uint32 pick = static_cast<uint32>(Hashing::UnitDraw(seed, 777u, drawIndex, 0u) * 5.0f) % 5u;
    return static_cast<Components::SurfaceMossSpecies>(pick);
}

} // namespace

std::vector<MossTuftInstance> GenerateMeshMossTufts(
    const Mesh& sourceMesh,
    const AnalyzedMeshAttributes& attributes,
    const Components::SurfaceAging& config,
    const Mathematics::Matrix4x4& localToWorld,
    float32 groundHeight,
    const Components::SurfaceAgingBrushMask* brushMask)
{
    std::vector<MossTuftInstance> out;
    const auto& moss = config.Moss;
    if (!config.Enabled || !moss.Enabled || !moss.Spawn3DTufts || moss.Intensity <= 1.0e-4f ||
        moss.TuftDensity <= 1.0e-4f || moss.MaxTufts == 0u ||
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

    const uint32 maxTufts = std::min(moss.MaxTufts, 1000u);
    const uint32 candidates =
        std::clamp(static_cast<uint32>(totalArea * 55.0f * moss.TuftDensity + 64.0f), 48u, std::min(maxTufts * 14u, 8000u));
    const float32 minSpacing = std::max(moss.TuftScale * 0.55f, 0.025f);
    const float32 minSpacingSq = minSpacing * minSpacing;
    std::vector<Vector3> placedWorld;
    placedWorld.reserve(maxTufts);
    out.reserve(maxTufts);

    for (uint32 idx = 0u; idx < candidates && out.size() < maxTufts; ++idx)
    {
        const float32 rTri = Hashing::UnitDraw(config.Seed, 1701u, idx, 0u) * totalArea;
        const auto it = std::lower_bound(cdf.begin(), cdf.end(), rTri);
        const uint32 t = static_cast<uint32>(std::min<size_t>(static_cast<size_t>(it - cdf.begin()), triCount - 1u));

        const uint32 i0 = sourceMesh.Indices[t * 3u + 0u];
        const uint32 i1 = sourceMesh.Indices[t * 3u + 1u];
        const uint32 i2 = sourceMesh.Indices[t * 3u + 2u];
        if (i0 >= sourceMesh.Vertices.size() || i1 >= sourceMesh.Vertices.size() || i2 >= sourceMesh.Vertices.size())
            continue;

        float32 b0 = Hashing::UnitDraw(config.Seed, 1701u, idx, 1u);
        float32 b1 = Hashing::UnitDraw(config.Seed, 1701u, idx, 2u);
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

        const SurfaceAgingMaskSample masks = EvaluateSurfaceAgingMasks(config, sIn, brushMask);
        if (masks.Moss < 0.20f)
            continue;
        if (Hashing::UnitDraw(config.Seed, 1701u, idx, 3u) > masks.Moss * moss.TuftDensity * 1.4f)
            continue;

        bool tooClose = false;
        for (const Vector3& existing : placedWorld)
        {
            if ((existing - worldPos).LengthSquared() < minSpacingSq)
            {
                tooClose = true;
                break;
            }
        }
        if (tooClose)
            continue;

        const float32 scaleJitter = 0.65f + 0.70f * Hashing::UnitDraw(config.Seed, 1701u, idx, 4u);
        const float32 s = moss.TuftScale * scaleJitter * (0.65f + 0.55f * masks.Moss);
        const float32 yaw = Hashing::UnitDraw(config.Seed, 1701u, idx, 5u) * 2.0f * std::numbers::pi_v<float32>;
        const float32 tintScale = 0.82f + 0.36f * Hashing::UnitDraw(config.Seed, 1701u, idx, 6u);

        MossTuftInstance tuft{};
        tuft.Species = ResolveSpecies(moss.Species, static_cast<uint32>(out.size()), config.Seed);
        tuft.VariantIndex = static_cast<uint32>(out.size());
        tuft.LocalPosition = localPos;
        tuft.LocalRotation = AlignNormalWithYaw(localNormal, yaw);
        tuft.Scale = Vector3(s, s * (0.75f + 0.45f * masks.Moss), s);
        tuft.Tint = ColorLinear(Math::Clamp01(moss.ColorTint.r * tintScale),
                                Math::Clamp01(moss.ColorTint.g * tintScale),
                                Math::Clamp01(moss.ColorTint.b * tintScale), 1.0f);
        tuft.FadeDistanceMeters = moss.FadeDistanceMeters;

        placedWorld.push_back(worldPos);
        out.push_back(tuft);
    }

    return out;
}

std::vector<MossTuftInstance> GenerateTerrainMossTufts(
    const Terrain::HeightfieldData& heightfield,
    const TerrainHeightfieldFrame& frame,
    const Components::SurfaceAging& config,
    const Vector3& focusCenterWorld,
    float32 scatterRadiusMeters,
    const Components::SurfaceAgingBrushMask* brushMask)
{
    std::vector<MossTuftInstance> out;
    const auto& moss = config.Moss;
    if (!config.Enabled || !moss.Enabled || !moss.Spawn3DTufts || moss.Intensity <= 1.0e-4f ||
        moss.TuftDensity <= 1.0e-4f || moss.MaxTufts == 0u ||
        heightfield.IsEmpty() || scatterRadiusMeters <= 0.1f)
    {
        return out;
    }

    const uint32 maxTufts = std::min(moss.MaxTufts, 1000u);
    const uint32 candidates = std::clamp(maxTufts * 8u, 64u, 6000u);
    const float32 minSpacingSq = std::max(moss.TuftScale * 0.65f, 0.04f);
    const float32 spacingSq = minSpacingSq * minSpacingSq;
    std::vector<Vector3> placedWorld;
    placedWorld.reserve(maxTufts);
    out.reserve(maxTufts);

    for (uint32 idx = 0u; idx < candidates && out.size() < maxTufts; ++idx)
    {
        const float32 r = std::sqrt(Hashing::UnitDraw(config.Seed, 1901u, idx, 0u)) * scatterRadiusMeters;
        const float32 theta = Hashing::UnitDraw(config.Seed, 1901u, idx, 1u) * 2.0f * std::numbers::pi_v<float32>;
        const float32 wx = std::clamp(focusCenterWorld.x + r * std::cos(theta), frame.Origin.x, frame.Origin.x + frame.SizeX);
        const float32 wz = std::clamp(focusCenterWorld.z + r * std::sin(theta), frame.Origin.z, frame.Origin.z + frame.SizeZ);

        const TerrainCurvatureSample tc =
            SampleHeightfieldCurvature(heightfield, frame, wx, wz, config.Curvature.RadiusMeters);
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
        if (masks.Moss < 0.20f)
            continue;
        if (Hashing::UnitDraw(config.Seed, 1901u, idx, 2u) > masks.Moss * moss.TuftDensity * 1.4f)
            continue;

        bool tooClose = false;
        for (const Vector3& existing : placedWorld)
        {
            if ((existing - worldPos).LengthSquared() < spacingSq)
            {
                tooClose = true;
                break;
            }
        }
        if (tooClose)
            continue;

        const float32 s = moss.TuftScale * (0.7f + 0.65f * Hashing::UnitDraw(config.Seed, 1901u, idx, 3u));
        const float32 yaw = Hashing::UnitDraw(config.Seed, 1901u, idx, 4u) * 2.0f * std::numbers::pi_v<float32>;

        MossTuftInstance tuft{};
        tuft.Species = ResolveSpecies(moss.Species, static_cast<uint32>(out.size()), config.Seed);
        tuft.VariantIndex = static_cast<uint32>(out.size());
        tuft.LocalPosition = localPos;
        tuft.LocalRotation = AlignNormalWithYaw(tc.WorldNormal, yaw);
        tuft.Scale = Vector3(s, s * 0.9f, s);
        tuft.Tint = moss.ColorTint;
        tuft.FadeDistanceMeters = moss.FadeDistanceMeters;

        placedWorld.push_back(worldPos);
        out.push_back(tuft);
    }

    return out;
}

} // namespace GameEngine::SurfaceAging
