#include "BotanicalGrowthMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine::BotanicalGrowth
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;

std::uint64_t HashFloatBits(std::uint64_t seed, float value) noexcept
{
    const float safe = std::isfinite(value) ? value : 0.0f;
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &safe, sizeof(bits));
    return Hashing::HashCombine(seed, bits);
}

void FinalizeMesh(Mesh& mesh, BotanicalGrowthMeshOutput& out)
{
    Engine::Renderer::ProceduralMeshInstanceService::RecomputeSmoothNormals(mesh);

    for (Vertex& v : mesh.Vertices)
    {
        const Mathematics::Vector3 n(v.Normal[0], v.Normal[1], v.Normal[2]);
        const Mathematics::Vector3 refUp = (std::fabs(n.y) < 0.9f)
            ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
            : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
        const Mathematics::Vector3 tangent =
            Mathematics::Vector3::Cross(refUp, n).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        v.Tangent[0] = tangent.x;
        v.Tangent[1] = tangent.y;
        v.Tangent[2] = tangent.z;
        v.Tangent[3] = 1.0f;
    }

    out.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(mesh);
    mesh.MinBounds[0] = out.LocalBounds.center.x - out.LocalBounds.halfExtents.x;
    mesh.MinBounds[1] = out.LocalBounds.center.y - out.LocalBounds.halfExtents.y;
    mesh.MinBounds[2] = out.LocalBounds.center.z - out.LocalBounds.halfExtents.z;
    mesh.MaxBounds[0] = out.LocalBounds.center.x + out.LocalBounds.halfExtents.x;
    mesh.MaxBounds[1] = out.LocalBounds.center.y + out.LocalBounds.halfExtents.y;
    mesh.MaxBounds[2] = out.LocalBounds.center.z + out.LocalBounds.halfExtents.z;
}

void ConvertBotanicalMesh(const BotanicalMesh& src, Mesh& dst)
{
    const std::size_t vertCount = src.Positions.size();
    dst.Vertices.clear();
    dst.Indices.clear();
    dst.Vertices.reserve(vertCount);
    dst.Indices.reserve(src.Indices.size());

    for (std::size_t i = 0; i < vertCount; ++i)
    {
        Vertex v{};
        v.Position[0] = src.Positions[i].x;
        v.Position[1] = src.Positions[i].y;
        v.Position[2] = src.Positions[i].z;
        if (i < src.UVs.size())
        {
            v.TexCoords[0] = src.UVs[i].x;
            v.TexCoords[1] = src.UVs[i].y;
        }
        dst.Vertices.push_back(v);
    }

    const std::uint32_t maxIndex = static_cast<std::uint32_t>(vertCount);
    const std::size_t triCount = src.Indices.size() / 3u;
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t i0 = src.Indices[t * 3u + 0u];
        const std::uint32_t i1 = src.Indices[t * 3u + 1u];
        const std::uint32_t i2 = src.Indices[t * 3u + 2u];
        if (i0 < maxIndex && i1 < maxIndex && i2 < maxIndex)
        {
            dst.Indices.push_back(i0);
            dst.Indices.push_back(i1);
            dst.Indices.push_back(i2);
        }
    }
}

void AppendTaperedTube(Mesh& mesh,
                       const Mathematics::Vector3& basePos,
                       const Mathematics::Vector3& tipPos,
                       float baseRadius,
                       float tipRadius,
                       std::uint32_t radialSegments,
                       std::uint32_t heightSegments)
{
    const Mathematics::Vector3 delta = tipPos - basePos;
    if (delta.LengthSquared() < 1e-8f)
        return;

    const std::uint32_t rSeg = std::max(4u, radialSegments);
    const std::uint32_t hSeg = std::max(1u, heightSegments);
    const Mathematics::Vector3 axis = delta.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 refUp = (std::fabs(axis.y) < 0.9f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 right =
        Mathematics::Vector3::Cross(refUp, axis).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 forward =
        Mathematics::Vector3::Cross(axis, right).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
    for (std::uint32_t h = 0u; h <= hSeg; ++h)
    {
        const float vt = static_cast<float>(h) / static_cast<float>(hSeg);
        const Mathematics::Vector3 center = basePos + delta * vt;
        const float radius = std::max(0.004f, baseRadius + (tipRadius - baseRadius) * vt);
        for (std::uint32_t r = 0u; r < rSeg; ++r)
        {
            const float ut = static_cast<float>(r) / static_cast<float>(rSeg);
            const float theta = ut * kTwoPi;
            const Mathematics::Vector3 radial = right * std::cos(theta) + forward * std::sin(theta);
            const Mathematics::Vector3 pos = center + radial * radius;
            Vertex v{};
            v.Position[0] = pos.x;
            v.Position[1] = pos.y;
            v.Position[2] = pos.z;
            v.TexCoords[0] = ut;
            v.TexCoords[1] = vt;
            mesh.Vertices.push_back(v);
        }
    }

    for (std::uint32_t h = 0u; h < hSeg; ++h)
    {
        for (std::uint32_t r = 0u; r < rSeg; ++r)
        {
            const std::uint32_t rNext = (r + 1u) % rSeg;
            const std::uint32_t v00 = baseVertex + h * rSeg + r;
            const std::uint32_t v10 = baseVertex + h * rSeg + rNext;
            const std::uint32_t v01 = baseVertex + (h + 1u) * rSeg + r;
            const std::uint32_t v11 = baseVertex + (h + 1u) * rSeg + rNext;
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v11);
            mesh.Indices.push_back(v01);
            mesh.Indices.push_back(v00);
            mesh.Indices.push_back(v10);
            mesh.Indices.push_back(v11);
        }
    }
}

void AppendLeafCard(Mesh& mesh,
                    const Mathematics::Vector3& basePos,
                    const Mathematics::Vector3& dir,
                    float length,
                    float width)
{
    const Mathematics::Vector3 forward = dir.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 refUp = (std::fabs(forward.y) < 0.9f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 side =
        Mathematics::Vector3::Cross(refUp, forward).NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const Mathematics::Vector3 arch =
        Mathematics::Vector3::Cross(forward, side).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    const float halfW = std::max(0.01f, width * 0.5f);
    const float len = std::max(0.02f, length);
    const Mathematics::Vector3 p0 = basePos;
    const Mathematics::Vector3 p1 = basePos + forward * (len * 0.48f) - side * halfW + arch * (len * 0.08f);
    const Mathematics::Vector3 p2 = basePos + forward * (len * 0.48f) + side * halfW + arch * (len * 0.08f);
    const Mathematics::Vector3 p3 = basePos + forward * len - arch * (len * 0.06f);

    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());
    const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
    const float uvs[4][2] = {{0.5f, 0.0f}, {0.0f, 0.5f}, {1.0f, 0.5f}, {0.5f, 1.0f}};
    for (int i = 0; i < 4; ++i)
    {
        Vertex v{};
        v.Position[0] = pts[i].x;
        v.Position[1] = pts[i].y;
        v.Position[2] = pts[i].z;
        v.TexCoords[0] = uvs[i][0];
        v.TexCoords[1] = uvs[i][1];
        mesh.Vertices.push_back(v);
    }

    mesh.Indices.push_back(baseVertex + 0u);
    mesh.Indices.push_back(baseVertex + 2u);
    mesh.Indices.push_back(baseVertex + 1u);
    mesh.Indices.push_back(baseVertex + 1u);
    mesh.Indices.push_back(baseVertex + 2u);
    mesh.Indices.push_back(baseVertex + 3u);
}

void AppendPolylineTube(Mesh& mesh,
                        const std::vector<Mathematics::Vector3>& points,
                        float baseRadius,
                        float tipRadius,
                        std::uint32_t radialSegments)
{
    if (points.size() < 2u)
        return;

    const std::uint32_t rSeg = std::max(4u, radialSegments);
    const std::size_t count = points.size();
    const std::uint32_t baseVertex = static_cast<std::uint32_t>(mesh.Vertices.size());

    Mathematics::Vector3 prevRight(1.0f, 0.0f, 0.0f);
    for (std::size_t i = 0; i < count; ++i)
    {
        const float vt = static_cast<float>(i) / static_cast<float>(count - 1u);
        Mathematics::Vector3 tangent;
        if (i == 0u)
            tangent = points[1] - points[0];
        else if (i + 1u == count)
            tangent = points[i] - points[i - 1u];
        else
            tangent = points[i + 1u] - points[i - 1u];
        tangent = tangent.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

        Mathematics::Vector3 right = prevRight - tangent * Mathematics::Vector3::Dot(prevRight, tangent);
        if (right.LengthSquared() < 1e-6f)
        {
            const Mathematics::Vector3 refUp = (std::fabs(tangent.y) < 0.9f)
                ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
                : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
            right = Mathematics::Vector3::Cross(refUp, tangent);
        }
        right = right.NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
        prevRight = right;
        const Mathematics::Vector3 forward =
            Mathematics::Vector3::Cross(tangent, right).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));

        const float radius = std::max(0.005f, baseRadius + (tipRadius - baseRadius) * vt);
        for (std::uint32_t r = 0u; r < rSeg; ++r)
        {
            const float ut = static_cast<float>(r) / static_cast<float>(rSeg);
            const float theta = ut * kTwoPi;
            const Mathematics::Vector3 radial = right * std::cos(theta) + forward * std::sin(theta);
            const Mathematics::Vector3 pos = points[i] + radial * radius;
            Vertex v{};
            v.Position[0] = pos.x;
            v.Position[1] = pos.y;
            v.Position[2] = pos.z;
            v.TexCoords[0] = ut;
            v.TexCoords[1] = vt * 4.0f;
            mesh.Vertices.push_back(v);
        }
    }

    for (std::size_t i = 0; i + 1u < count; ++i)
    {
        const std::uint32_t ring0 = baseVertex + static_cast<std::uint32_t>(i) * rSeg;
        const std::uint32_t ring1 = baseVertex + static_cast<std::uint32_t>(i + 1u) * rSeg;
        for (std::uint32_t r = 0u; r < rSeg; ++r)
        {
            const std::uint32_t rNext = (r + 1u) % rSeg;
            mesh.Indices.push_back(ring0 + r);
            mesh.Indices.push_back(ring0 + rNext);
            mesh.Indices.push_back(ring1 + rNext);
            mesh.Indices.push_back(ring0 + r);
            mesh.Indices.push_back(ring1 + rNext);
            mesh.Indices.push_back(ring1 + r);
        }
    }
}

} // namespace

std::uint64_t HashBotanicalGrowthMesh(const Components::BotanicalGrowth& comp)
{
    const BotanicalSettings s = comp.ToSettings();
    std::uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(s.Stage));

    // GrowthAnimationParams
    h = HashFloatBits(h, s.Growth.RevealWindow);
    h = HashFloatBits(h, s.Growth.HierarchyWeight);
    h = HashFloatBits(h, s.Growth.DistanceWeight);
    h = HashFloatBits(h, s.Growth.CurvePower);
    h = HashFloatBits(h, s.Growth.PreviewAge);
    h = Hashing::HashCombine(h, s.Growth.SmoothStep ? 1ull : 0ull);

    // MorphRigParams
    h = HashFloatBits(h, s.Morph.WoodDuration);
    h = HashFloatBits(h, s.Morph.TwigDuration);
    h = HashFloatBits(h, s.Morph.TubeDuration);
    h = HashFloatBits(h, s.Morph.PopDuration);
    h = HashFloatBits(h, s.Morph.PreviewAge);

    // TrellisGrowthParams
    h = Hashing::HashCombine(h, s.Trellis.Steps);
    h = HashFloatBits(h, s.Trellis.SegmentLength);
    h = HashFloatBits(h, s.Trellis.AttractionWeight);
    h = HashFloatBits(h, s.Trellis.TangentAlignWeight);
    h = HashFloatBits(h, s.Trellis.ClimbStiffness);
    h = HashFloatBits(h, s.Trellis.UpwardBias);
    h = HashFloatBits(h, s.Trellis.TrellisOffset);
    h = HashFloatBits(h, s.Trellis.AttractionRadius);

    // BranchCollarParams
    h = HashFloatBits(h, s.Collar.TrunkRadius);
    h = HashFloatBits(h, s.Collar.TrunkHeight);
    h = Hashing::HashCombine(h, s.Collar.TrunkRadialSegments);
    h = Hashing::HashCombine(h, s.Collar.TrunkHeightSegments);
    h = HashFloatBits(h, s.Collar.BranchRadius);
    h = HashFloatBits(h, s.Collar.BranchLength);
    h = HashFloatBits(h, s.Collar.BranchHeightRatio);
    h = HashFloatBits(h, s.Collar.BranchAzimuthRadians);
    h = HashFloatBits(h, s.Collar.BranchPitchRadians);
    h = Hashing::HashCombine(h, s.Collar.CollarRings);
    h = HashFloatBits(h, s.Collar.CollarFlare);
    h = HashFloatBits(h, s.Collar.HermiteTangentScale);

    // BarkSculptParams
    h = Hashing::HashCombine(h, s.Bark.Seed);
    h = HashFloatBits(h, s.Bark.BaseRadius);
    h = HashFloatBits(h, s.Bark.Height);
    h = Hashing::HashCombine(h, s.Bark.ButtressCount);
    h = HashFloatBits(h, s.Bark.ButtressAmplitude);
    h = HashFloatBits(h, s.Bark.ButtressHeight);
    h = HashFloatBits(h, s.Bark.ButtressSharpness);
    h = Hashing::HashCombine(h, s.Bark.RibCount);
    h = HashFloatBits(h, s.Bark.RibAmplitude);
    h = HashFloatBits(h, s.Bark.RibTwist);
    h = HashFloatBits(h, s.Bark.FurrowDepth);

    // DifferentialGrowthParams
    h = Hashing::HashCombine(h, s.Differential.Iterations);
    h = HashFloatBits(h, s.Differential.TimeStep);
    h = HashFloatBits(h, s.Differential.GrowthRate);
    h = HashFloatBits(h, s.Differential.EdgeBias);
    h = HashFloatBits(h, s.Differential.SpringStiffness);
    h = HashFloatBits(h, s.Differential.RepulsionRadius);
    h = HashFloatBits(h, s.Differential.RepulsionStrength);
    h = HashFloatBits(h, s.Differential.SmoothingStrength);
    h = HashFloatBits(h, s.Differential.MaxDisplacementPerStep);
    h = HashFloatBits(h, s.Differential.MaxRestLengthFactor);

    return h == 0u ? 1ull : h;
}

BotanicalGrowthMeshOutput BuildBotanicalGrowthMesh(const Components::BotanicalGrowth& comp)
{
    const BotanicalSettings settings = comp.ToSettings();

    BotanicalGrowthMeshOutput out{};
    out.Hash = HashBotanicalGrowthMesh(comp);
    out.CpuMesh = std::make_shared<Mesh>();
    Mesh& mesh = *out.CpuMesh;
    mesh.Name = "BotanicalGrowth_" + std::string(BotanicalStageLabel(settings.Stage));
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;

    switch (settings.Stage)
    {
    case BotanicalStage::GrowthAnimation:
    {
        BotanicalMesh sample = MakeHierarchySampleMesh(8u, 4u);
        const std::vector<std::uint32_t> roots = {0u};
        std::vector<std::uint32_t> depths(sample.VertexCount(), 0u);
        for (std::uint32_t i = 0u; i < sample.VertexCount(); ++i)
            depths[i] = (sample.Positions[i].y > 1.2f) ? 1u : 0u;

        const VertexGrowthData growth = ComputeVertexBirthTimes(sample, roots, depths, settings.Growth);
        const std::vector<float> reveal = EvaluateGrowthRevealField(growth, settings.Growth.PreviewAge, settings.Growth);
        for (std::size_t i = 0; i < sample.Positions.size(); ++i)
        {
            const float scale = 0.18f + 0.82f * reveal[i];
            sample.Positions[i].x *= scale;
            sample.Positions[i].z *= scale;
            sample.Positions[i].y *= (0.25f + 0.75f * scale);
        }
        ConvertBotanicalMesh(sample, mesh);
        out.BaseColor = Mathematics::Vector4(0.38f, 0.30f, 0.20f, 1.0f);
        out.Roughness = 0.80f;
        out.DoubleSided = false;
        out.IsTreeOrFoliage = true;
        break;
    }
    case BotanicalStage::MorphRig:
    {
        const std::vector<MorphNodeInput> skeleton = MakeSampleMorphSkeleton();
        const MorphRig rig = CompilePlantMorphRig(skeleton, settings.Morph);
        const std::vector<MorphNodePose> poses = EvaluateMorphRig(rig, settings.Morph.PreviewAge);

        bool emittedAny = false;
        for (std::size_t i = 0; i < rig.Bindings.size(); ++i)
        {
            const MorphBinding& binding = rig.Bindings[i];
            const MorphNodePose& pose = poses[i];
            if (!pose.Active && pose.GrowthProgress <= 0.01f)
                continue;
            emittedAny = true;
            if (binding.Kind == MorphPartKind::Pop)
            {
                const float scale = std::max(0.15f, pose.PopScale);
                const Mathematics::Vector3 dir = pose.EvaluatedTip - pose.EvaluatedBase;
                AppendLeafCard(mesh, pose.EvaluatedBase, dir, 0.42f * scale, 0.26f * scale);
            }
            else
            {
                const float baseR = std::max(0.012f, binding.Radius);
                const float tipR = std::max(0.008f, binding.Radius * 0.62f);
                AppendTaperedTube(mesh, pose.EvaluatedBase, pose.EvaluatedTip, baseR, tipR, 8u, 3u);
            }
        }

        if (!emittedAny && !rig.Bindings.empty())
        {
            const MorphBinding& root = rig.Bindings.front();
            AppendTaperedTube(mesh, root.BasePosition,
                              root.BasePosition + Mathematics::Vector3(0.0f, 0.25f, 0.0f),
                              root.Radius, root.Radius * 0.6f, 8u, 2u);
        }

        out.BaseColor = Mathematics::Vector4(0.32f, 0.44f, 0.22f, 1.0f);
        out.Roughness = 0.68f;
        out.DoubleSided = true;
        out.IsTreeOrFoliage = true;
        break;
    }
    case BotanicalStage::TrellisGrowth:
    {
        TrellisGrid trellis{};
        trellis.Origin = Mathematics::Vector3(-1.0f, 0.0f, 0.8f);
        const TrellisBranchPath path = GrowBranchTowardTrellis(
            trellis,
            Mathematics::Vector3(0.0f, 0.0f, -0.8f),
            Mathematics::Vector3(0.0f, 1.0f, 0.2f),
            settings.Trellis);

        AppendPolylineTube(mesh, path.Points, 0.065f, 0.018f, 8u);

        // Add subtle vine leaf cards along the climbed path.
        for (std::size_t i = 2u; i < path.Points.size(); i += 2u)
        {
            const Mathematics::Vector3 tangent = path.Tangents[i];
            const float sign = ((i / 2u) % 2u == 0u) ? 1.0f : -1.0f;
            const Mathematics::Vector3 side =
                Mathematics::Vector3::Cross(tangent, Mathematics::Vector3(0.0f, 0.0f, 1.0f))
                    .NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
            const Mathematics::Vector3 leafDir =
                (tangent * 0.55f + side * (0.75f * sign) + Mathematics::Vector3(0.0f, 0.15f, -0.25f))
                    .NormalizeOr(side);
            AppendLeafCard(mesh, path.Points[i], leafDir, 0.28f, 0.18f);
        }

        // Light trellis frame rails behind the climbing vine for spatial readability.
        const Mathematics::Vector3 pBL = trellis.Origin;
        const Mathematics::Vector3 pBR = trellis.Origin + trellis.AxisU * trellis.Width;
        const Mathematics::Vector3 pTL = trellis.Origin + trellis.AxisV * trellis.Height;
        const Mathematics::Vector3 pTR = pBR + trellis.AxisV * trellis.Height;
        AppendTaperedTube(mesh, pBL, pTL, 0.025f, 0.025f, 6u, 1u);
        AppendTaperedTube(mesh, pBR, pTR, 0.025f, 0.025f, 6u, 1u);
        for (int r = 1; r <= 4; ++r)
        {
            const float t = static_cast<float>(r) * 0.25f;
            const Mathematics::Vector3 left = pBL + trellis.AxisV * (trellis.Height * t);
            const Mathematics::Vector3 right = pBR + trellis.AxisV * (trellis.Height * t);
            AppendTaperedTube(mesh, left, right, 0.014f, 0.014f, 5u, 1u);
        }

        out.BaseColor = Mathematics::Vector4(0.26f, 0.48f, 0.21f, 1.0f);
        out.Roughness = 0.62f;
        out.DoubleSided = true;
        out.IsTreeOrFoliage = true;
        break;
    }
    case BotanicalStage::BranchCollar:
    {
        const CollarWeldResult weld = BuildWeldedBranchCollar(settings.Collar);
        ConvertBotanicalMesh(weld.Mesh, mesh);
        out.BaseColor = Mathematics::Vector4(0.40f, 0.29f, 0.20f, 1.0f);
        out.Roughness = 0.85f;
        out.DoubleSided = false;
        out.IsTreeOrFoliage = true;
        break;
    }
    case BotanicalStage::BarkSculpt:
    {
        const BarkProfile profile = CreateBarkProfile(settings.Bark);
        const BotanicalMesh bark = BuildSculptedBarkMesh(profile, 32u, 24u);
        ConvertBotanicalMesh(bark, mesh);
        out.BaseColor = Mathematics::Vector4(0.35f, 0.25f, 0.17f, 1.0f);
        out.Roughness = 0.90f;
        out.DoubleSided = false;
        out.IsTreeOrFoliage = true;
        break;
    }
    case BotanicalStage::DifferentialGrowth:
    {
        DifferentialGrowthSheet sheet = MakeRadialLeafSheet(4u, 16u, 1.0f, true);
        StepDifferentialGrowth(sheet, settings.Differential, settings.Differential.Iterations);
        ConvertBotanicalMesh(sheet.Mesh, mesh);
        out.BaseColor = Mathematics::Vector4(0.24f, 0.50f, 0.20f, 1.0f);
        out.Roughness = 0.55f;
        out.DoubleSided = true;
        out.IsTreeOrFoliage = true;
        break;
    }
    }

    FinalizeMesh(mesh, out);
    return out;
}

} // namespace GameEngine::BotanicalGrowth
