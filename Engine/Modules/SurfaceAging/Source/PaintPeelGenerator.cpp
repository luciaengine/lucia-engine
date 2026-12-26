#include "SurfaceAging/PaintPeelGenerator.h"

#include "Mathematics/Interpolation.h"
#include "SurfaceAging/SurfaceMaskEvaluator.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <unordered_map>

namespace GameEngine::SurfaceAging
{
namespace
{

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

void AppendCurledFlakePatch(Mesh& outMesh, const PaintPeelAnchor& anchor, uint32 flakeIndex, uint32 seed)
{
    // Build a 5x4 subdivided curled paint chip:
    //   u in [0, 1]: 0 = attached edge flush with surface, 1 = lifted & curled free tip
    //   v in [-1, 1]: across flake width with organic jagged edge modulation
    constexpr uint32 kSegU = 5u;
    constexpr uint32 kSegV = 4u;
    constexpr uint32 kVertsU = kSegU + 1u;
    constexpr uint32 kVertsV = kSegV + 1u;

    const Vector3 normal = SafeUnit(anchor.LocalNormal, Vector3(0.0f, 1.0f, 0.0f));
    Vector3 forward = anchor.LocalPeelDir - normal * Vector3::Dot(anchor.LocalPeelDir, normal);
    if (forward.LengthSquared() < 1.0e-8f)
    {
        const Vector3 ref = std::fabs(normal.y) < 0.9f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
        forward = Vector3::Cross(ref, normal);
    }
    forward = SafeUnit(forward, Vector3(1.0f, 0.0f, 0.0f));
    const Vector3 right = SafeUnit(Vector3::Cross(normal, forward), Vector3(0.0f, 0.0f, 1.0f));

    // Keep the attached root 2-4 mm above the host surface so flakes never Z-fight when dollying.
    const float32 baseOffset = std::max(0.002f, std::min(0.004f, anchor.LiftMeters * 0.15f));
    const float32 curlAngle = std::clamp(anchor.CurlAngleRad, 0.15f, 2.95f);
    const float32 cupStrength = (0.12f + 0.18f * Hashing::UnitDraw(seed, flakeIndex, 7u, 1u)) * anchor.LiftMeters;
    const float32 twistAngle = (Hashing::UnitDraw(seed, flakeIndex, 7u, 2u) - 0.5f) * 0.45f;
    const float32 tintJitter = Hashing::UnitDraw(seed, flakeIndex, 7u, 3u);

    // Precompute smooth organic edge profile per u-ring so the chip silhouette looks torn/ragged.
    float32 widthScale[kVertsU]{};
    float32 asymOffset[kVertsU]{};
    for (uint32 iu = 0u; iu < kVertsU; ++iu)
    {
        const float32 u = static_cast<float32>(iu) / static_cast<float32>(kSegU);
        const float32 taper = 0.85f + 0.25f * std::sin(u * std::numbers::pi_v<float32>) - 0.30f * u * u;
        const float32 jag = 0.82f + 0.36f * Hashing::UnitDraw(seed, flakeIndex, 11u, iu);
        widthScale[iu] = std::max(0.25f, taper * jag);
        asymOffset[iu] = (Hashing::UnitDraw(seed, flakeIndex, 13u, iu) - 0.5f) * 0.22f * u;
    }

    const uint32 baseVertex = static_cast<uint32>(outMesh.Vertices.size());
    outMesh.Vertices.reserve(baseVertex + kVertsU * kVertsV);
    outMesh.Color0.reserve((baseVertex + kVertsU * kVertsV) * 4u);

    // Integrate the curled centerline curve:
    // tangent angle theta(u) = curlAngle * u^1.35 bends smoothly upward from the surface normal plane.
    Vector3 spinePos[kVertsU]{};
    Vector3 spineTan[kVertsU]{};
    Vector3 spineNorm[kVertsU]{};
    spinePos[0] = anchor.LocalPosition + normal * baseOffset;
    spineTan[0] = forward;
    spineNorm[0] = normal;

    const float32 stepLen = anchor.LengthMeters / static_cast<float32>(kSegU);
    for (uint32 iu = 1u; iu < kVertsU; ++iu)
    {
        const float32 u = static_cast<float32>(iu) / static_cast<float32>(kSegU);
        const float32 uMid = (static_cast<float32>(iu) - 0.5f) / static_cast<float32>(kSegU);
        const float32 theta = curlAngle * std::pow(u, 1.35f);
        const float32 thetaMid = curlAngle * std::pow(uMid, 1.35f);

        const Vector3 midDir = SafeUnit(forward * std::cos(thetaMid) + normal * std::sin(thetaMid), forward);
        const float32 extraLift = anchor.LiftMeters * u * u * 0.35f;
        spinePos[iu] = spinePos[iu - 1u] + midDir * stepLen + normal * (extraLift / static_cast<float32>(kSegU));
        spineTan[iu] = SafeUnit(forward * std::cos(theta) + normal * std::sin(theta), forward);
        spineNorm[iu] = SafeUnit(normal * std::cos(theta) - forward * std::sin(theta), normal);
    }

    for (uint32 iu = 0u; iu < kVertsU; ++iu)
    {
        const float32 u = static_cast<float32>(iu) / static_cast<float32>(kSegU);
        const float32 twist = twistAngle * u;
        const Vector3 twistedRight =
            SafeUnit(right * std::cos(twist) + spineNorm[iu] * std::sin(twist), right);
        const Vector3 twistedNorm =
            SafeUnit(Vector3::Cross(spineTan[iu], twistedRight), spineNorm[iu]);

        for (uint32 iv = 0u; iv < kVertsV; ++iv)
        {
            const float32 v01 = static_cast<float32>(iv) / static_cast<float32>(kSegV);
            const float32 vSigned = (v01 * 2.0f - 1.0f);
            const float32 lateral = (vSigned * 0.5f * widthScale[iu] + asymOffset[iu]) * anchor.WidthMeters;
            // Subtle concave cupping across width as the paint dries and shrinks.
            const float32 cup = (vSigned * vSigned) * cupStrength * u;
            const Vector3 pos = spinePos[iu] + twistedRight * lateral + twistedNorm * cup;

            // Tilt vertex normal slightly across the cupped width for crisp grazing highlights.
            const float32 cupSlope = 2.0f * vSigned * cupStrength * u / std::max(anchor.WidthMeters * 0.5f, 1.0e-3f);
            const Vector3 vNorm = SafeUnit(twistedNorm - twistedRight * cupSlope, twistedNorm);
            const Vector3 vTan = SafeUnit(spineTan[iu] - vNorm * Vector3::Dot(spineTan[iu], vNorm), twistedRight);

            Vertex v{};
            v.Position[0] = pos.x;
            v.Position[1] = pos.y;
            v.Position[2] = pos.z;
            v.Normal[0] = vNorm.x;
            v.Normal[1] = vNorm.y;
            v.Normal[2] = vNorm.z;
            v.TexCoords[0] = u;
            v.TexCoords[1] = v01;
            v.Tangent[0] = vTan.x;
            v.Tangent[1] = vTan.y;
            v.Tangent[2] = vTan.z;
            v.Tangent[3] = 1.0f;
            outMesh.Vertices.push_back(v);

            // Color0: R = curl progress (0 root -> 1 curled tip), G = per-flake random, B = lift factor, A = 1.
            outMesh.Color0.push_back(u);
            outMesh.Color0.push_back(tintJitter);
            outMesh.Color0.push_back(Math::Clamp01(u * (1.0f - 0.35f * std::fabs(vSigned))));
            outMesh.Color0.push_back(1.0f);
        }
    }

    // Emit front-facing triangles (the flake material is double-sided so gl_FrontFacing distinguishes
    // painted outer surface from matte chalky primer underside).
    outMesh.Indices.reserve(outMesh.Indices.size() + kSegU * kSegV * 6u);
    for (uint32 iu = 0u; iu < kSegU; ++iu)
    {
        for (uint32 iv = 0u; iv < kSegV; ++iv)
        {
            const uint32 a = baseVertex + iu * kVertsV + iv;
            const uint32 b = baseVertex + (iu + 1u) * kVertsV + iv;
            const uint32 c = baseVertex + (iu + 1u) * kVertsV + (iv + 1u);
            const uint32 d = baseVertex + iu * kVertsV + (iv + 1u);
            outMesh.Indices.push_back(a);
            outMesh.Indices.push_back(b);
            outMesh.Indices.push_back(c);
            outMesh.Indices.push_back(a);
            outMesh.Indices.push_back(c);
            outMesh.Indices.push_back(d);
        }
    }
}

void UpdateMeshBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
        return;
    Vector3 lo(std::numeric_limits<float32>::max(),
               std::numeric_limits<float32>::max(),
               std::numeric_limits<float32>::max());
    Vector3 hi(std::numeric_limits<float32>::lowest(),
               std::numeric_limits<float32>::lowest(),
               std::numeric_limits<float32>::lowest());
    for (const Vertex& v : mesh.Vertices)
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

} // namespace

GeneratedPaintPeels GeneratePaintPeelGeometry(
    const Mesh& sourceMesh,
    const AnalyzedMeshAttributes& attributes,
    const Components::SurfaceAging& config,
    const Mathematics::Matrix4x4& localToWorld,
    float32 groundHeight,
    const Components::SurfaceAgingBrushMask* brushMask)
{
    GeneratedPaintPeels out;
    out.FlakeMesh.Name = "SurfaceAgingPaintPeels";

    const float32 gi01 = Math::Clamp01(config.GlobalIntensity);
    const float32 peelRamp = [](float32 e0, float32 e1, float32 x)
    {
        const float32 t = Math::Clamp01((x - e0) / (e1 - e0));
        return t * t * (3.0f - 2.0f * t);
    }(0.40f, 0.85f, gi01);

    if (!config.Enabled || !config.DecayingPaint.Enabled || !config.DecayingPaint.Generate3DPeels ||
        config.DecayingPaint.Coverage <= 1.0e-4f || config.DecayingPaint.DecayAmount <= 1.0e-4f ||
        config.DecayingPaint.PeelDensity <= 1.0e-4f || config.DecayingPaint.PeelMaxFlakes == 0u ||
        peelRamp <= 1.0e-3f ||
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

    const glm::mat3 invLinear = glm::inverse(glm::mat3(localToWorld.GetGLM()));
    const glm::mat4 invWorld = glm::inverse(localToWorld.GetGLM());
    const float32 scale = std::clamp(config.DecayingPaint.PeelScale, 0.005f, 0.5f);
    const float32 minSpacing = std::max(scale * 0.85f, 0.008f);
    const float32 minSpacingSq = minSpacing * minSpacing;
    const uint32 targetMax = std::min(config.DecayingPaint.PeelMaxFlakes, 2000u);
    const uint32 candidateBudget =
        std::clamp(static_cast<uint32>(totalArea * 180.0f * config.DecayingPaint.PeelDensity + 256.0f),
                   128u, std::min(targetMax * 40u, 20000u));

    const float32 curlBaseRad =
        std::clamp(config.DecayingPaint.PeelCurlAngleDeg, 10.0f, 165.0f) *
        (0.28f + 0.72f * peelRamp) * std::numbers::pi_v<float32> / 180.0f;

    out.Anchors.reserve(targetMax);

    // O(1) spatial hash grid for minSpacing rejection (replaces O(N^2) linear scan over anchors).
    struct CellKey
    {
        int32 x = 0;
        int32 y = 0;
        int32 z = 0;
        bool operator==(const CellKey& o) const = default;
    };
    struct CellKeyHash
    {
        size_t operator()(const CellKey& k) const noexcept
        {
            const uint64 hx = static_cast<uint64>(static_cast<uint32>(k.x)) * 0x9E3779B185EBCA87ull;
            const uint64 hy = static_cast<uint64>(static_cast<uint32>(k.y)) * 0xC2B2AE3D27D4EB4Full;
            const uint64 hz = static_cast<uint64>(static_cast<uint32>(k.z)) * 0x165667B19E3779F9ull;
            return static_cast<size_t>(hx ^ hy ^ hz);
        }
    };
    const float32 invCellSize = 1.0f / minSpacing;
    auto cellOf = [invCellSize](const Vector3& p) -> CellKey {
        return {static_cast<int32>(std::floor(p.x * invCellSize)),
                static_cast<int32>(std::floor(p.y * invCellSize)),
                static_cast<int32>(std::floor(p.z * invCellSize))};
    };
    std::unordered_map<CellKey, std::vector<uint32>, CellKeyHash> spatialGrid;
    spatialGrid.reserve(targetMax);

    for (uint32 sampleIdx = 0u; sampleIdx < candidateBudget && out.Anchors.size() < targetMax; ++sampleIdx)
    {
        const float32 rTri = Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 0u) * totalArea;
        const auto it = std::lower_bound(cdf.begin(), cdf.end(), rTri);
        const uint32 t = static_cast<uint32>(std::min<size_t>(static_cast<size_t>(it - cdf.begin()), triCount - 1u));

        const uint32 i0 = sourceMesh.Indices[t * 3u + 0u];
        const uint32 i1 = sourceMesh.Indices[t * 3u + 1u];
        const uint32 i2 = sourceMesh.Indices[t * 3u + 2u];
        if (i0 >= sourceMesh.Vertices.size() || i1 >= sourceMesh.Vertices.size() || i2 >= sourceMesh.Vertices.size())
            continue;

        // Uniform barycentric sample inside triangle.
        float32 b0 = Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 1u);
        float32 b1 = Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 2u);
        if (b0 + b1 > 1.0f)
        {
            b0 = 1.0f - b0;
            b1 = 1.0f - b1;
        }
        float32 b2 = 1.0f - b0 - b1;

        const Vertex& v0 = sourceMesh.Vertices[i0];
        const Vertex& v1 = sourceMesh.Vertices[i1];
        const Vertex& v2 = sourceMesh.Vertices[i2];
        const Vector3 lp0(v0.Position[0], v0.Position[1], v0.Position[2]);
        const Vector3 lp1(v1.Position[0], v1.Position[1], v1.Position[2]);
        const Vector3 lp2(v2.Position[0], v2.Position[1], v2.Position[2]);
        const Vector3 e01 = lp1 - lp0;
        const Vector3 e02 = lp2 - lp0;
        const float32 d00 = Vector3::Dot(e01, e01);
        const float32 d01 = Vector3::Dot(e01, e02);
        const float32 d11 = Vector3::Dot(e02, e02);
        const float32 denom = d00 * d11 - d01 * d01;
        if (std::fabs(denom) <= 1.0e-12f)
            continue;

        const auto evalAtBary = [&](float32 w0, float32 w1, float32 w2,
                                    Vector3& outLocalPos, Vector3& outWorldPos,
                                    Vector3& outLocalN, Vector3& outWorldN,
                                    float32& outSignedCurv, float32& outTopW, float32& outSideW,
                                    float32& outHeightMask, float32& outBrush,
                                    Vector3& outGradToIntactWS) -> float32
        {
            outLocalPos = lp0 * w0 + lp1 * w1 + lp2 * w2;
            outWorldPos = TransformPoint(localToWorld, outLocalPos);
            outLocalN = SafeUnit(
                Vector3(v0.Normal[0] * w0 + v1.Normal[0] * w1 + v2.Normal[0] * w2,
                        v0.Normal[1] * w0 + v1.Normal[1] * w1 + v2.Normal[1] * w2,
                        v0.Normal[2] * w0 + v1.Normal[2] * w1 + v2.Normal[2] * w2),
                Vector3(0.0f, 1.0f, 0.0f));
            outWorldN = TransformDirection(localToWorld, outLocalN);

            float32 localHeight01 = 0.5f;
            outSignedCurv = 0.0f;
            if (attributes.VertexCount == sourceMesh.Vertices.size())
            {
                outSignedCurv = attributes.SignedCurvature[i0] * w0 + attributes.SignedCurvature[i1] * w1 +
                                attributes.SignedCurvature[i2] * w2;
                localHeight01 = attributes.LocalHeight[i0] * w0 + attributes.LocalHeight[i1] * w1 +
                                attributes.LocalHeight[i2] * w2;
            }

            const OrientationMaskWeights orient = EvaluateOrientationWeights(
                outWorldN, outLocalN, outWorldPos, config.Orientation, config.Seed);
            outTopW = orient.Top;
            outSideW = orient.Side;
            Components::SurfaceHeightMaskSettings heightCfg = config.Height;
            heightCfg.GroundHeight = groundHeight;
            outHeightMask = EvaluateHeightMask(localHeight01, outWorldPos.y, outWorldPos, heightCfg, config.Seed);
            outBrush = EvaluateLocalBrushDelta(outLocalPos, brushMask, Components::SurfaceAgingMaskLayer::DecayingPaint);

            return EvaluateSharedPaintDecayFieldAndGradient(
                config, outWorldPos, outWorldN, outSignedCurv, outTopW, outSideW,
                outHeightMask, outBrush, outGradToIntactWS);
        };

        Vector3 localPos{}, worldPos{}, localNormal{}, worldNormal{}, gradToIntactWS{};
        float32 signedCurv = 0.0f, topW = 0.0f, sideW = 0.0f, heightMask = 1.0f, brushDelta = 0.0f;
        float32 fC = evalAtBary(b0, b1, b2, localPos, worldPos, localNormal, worldNormal,
                                signedCurv, topW, sideW, heightMask, brushDelta, gradToIntactWS);

        // Quick reject samples far from the fC == 0 torn-paint contour.
        if (std::fabs(fC) > 0.24f)
            continue;

        // Newton-Raphson projection along tangent grad(fC) to snap strictly onto the fC == 0 torn-paint contour.
        bool insideTri = true;
        for (uint32 iter = 0u; iter < 4u; ++iter)
        {
            if (std::fabs(fC) < 0.003f)
                break;
            const float32 gLenSq = gradToIntactWS.LengthSquared();
            if (gLenSq < 1.0e-5f)
            {
                insideTri = false;
                break;
            }
            const float32 gLen = std::sqrt(gLenSq);
            const Vector3 gDirWS = gradToIntactWS / gLen;
            const float32 stepDist = std::clamp(-fC / std::max(gLen, 0.35f), -0.07f, 0.07f);
            const Vector3 nextWS = worldPos + gDirWS * stepDist;
            const glm::vec4 nextLocalGlm = invWorld * glm::vec4(nextWS.x, nextWS.y, nextWS.z, 1.0f);
            const Vector3 nextLocal(nextLocalGlm.x, nextLocalGlm.y, nextLocalGlm.z);

            const Vector3 rel = nextLocal - lp0;
            const float32 d20 = Vector3::Dot(rel, e01);
            const float32 d21 = Vector3::Dot(rel, e02);
            const float32 nb1 = (d11 * d20 - d01 * d21) / denom;
            const float32 nb2 = (d00 * d21 - d01 * d20) / denom;
            const float32 nb0 = 1.0f - nb1 - nb2;
            if (nb0 < 0.01f || nb1 < 0.01f || nb2 < 0.01f)
            {
                insideTri = false;
                break;
            }
            b0 = nb0;
            b1 = nb1;
            b2 = nb2;
            fC = evalAtBary(b0, b1, b2, localPos, worldPos, localNormal, worldNormal,
                            signedCurv, topW, sideW, heightMask, brushDelta, gradToIntactWS);
        }

        // Strict contour & straddle check:
        // 1) Root must lie on fC == 0 contour (|fC| <= 0.020).
        // 2) Must straddle solid intact paint (fC > +0.015) behind the root and torn exposed substrate (fC < -0.015)
        //    under the lifted flake tip along -grad(fC).
        const float32 gradLen = gradToIntactWS.Length();
        if (!insideTri || std::fabs(fC) > 0.020f || gradLen < 0.12f)
            continue;

        const Vector3 intactDirWS = gradToIntactWS / gradLen;
        const Vector3 peelDirWS = intactDirWS * -1.0f; // Points FROM intact paint OUT OVER exposed torn substrate.
        const float32 probeDist = std::clamp(scale * 0.40f, 0.014f, 0.045f);

        const float32 fIntact = EvaluateSharedPaintDecayField(
            config, worldPos + intactDirWS * probeDist, signedCurv, topW, sideW, heightMask, brushDelta);
        const float32 fTorn = EvaluateSharedPaintDecayField(
            config, worldPos + peelDirWS * probeDist, signedCurv, topW, sideW, heightMask, brushDelta);
        if (fIntact <= 0.015f || fTorn >= -0.015f)
            continue;

        const float32 acceptProb = Math::Clamp01(config.DecayingPaint.PeelDensity * peelRamp * 1.15f);
        if (Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 3u) > acceptProb)
            continue;

        bool tooClose = false;
        const CellKey ck = cellOf(worldPos);
        for (int32 dz = -1; dz <= 1 && !tooClose; ++dz)
        {
            for (int32 dy = -1; dy <= 1 && !tooClose; ++dy)
            {
                for (int32 dx = -1; dx <= 1 && !tooClose; ++dx)
                {
                    const auto git = spatialGrid.find({ck.x + dx, ck.y + dy, ck.z + dz});
                    if (git == spatialGrid.end())
                        continue;
                    for (uint32 idx : git->second)
                    {
                        if ((out.Anchors[idx].WorldPosition - worldPos).LengthSquared() < minSpacingSq)
                        {
                            tooClose = true;
                            break;
                        }
                    }
                }
            }
        }
        if (tooClose)
            continue;

        const glm::vec3 peelLocalGlm = invLinear * glm::vec3(peelDirWS.x, peelDirWS.y, peelDirWS.z);
        const Vector3 localPeelDir = SafeUnit(Vector3(peelLocalGlm.x, peelLocalGlm.y, peelLocalGlm.z),
                                              Vector3(1.0f, 0.0f, 0.0f));

        const float32 sizeJitter = 0.65f + 0.70f * Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 4u);
        const float32 aspectJitter = 0.75f + 0.60f * Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 5u);
        const float32 curlJitter = 0.75f + 0.50f * Hashing::UnitDraw(config.Seed, 901u, sampleIdx, 6u);

        // Tuck the attached root 2mm onto the intact paint rim so it merges seamlessly into the paint lip.
        const glm::vec3 rootShiftLocalGlm = invLinear * glm::vec3(intactDirWS.x, intactDirWS.y, intactDirWS.z) * 0.002f;
        const Vector3 rootLocalPos = localPos + Vector3(rootShiftLocalGlm.x, rootShiftLocalGlm.y, rootShiftLocalGlm.z);

        PaintPeelAnchor anchor{};
        anchor.LocalPosition = rootLocalPos;
        anchor.WorldPosition = worldPos;
        anchor.LocalNormal = localNormal;
        anchor.LocalPeelDir = localPeelDir;
        anchor.WidthMeters = scale * sizeJitter * (0.65f + 0.35f * peelRamp);
        anchor.LengthMeters = scale * sizeJitter * aspectJitter * (0.55f + 0.45f * peelRamp);
        anchor.CurlAngleRad = curlBaseRad * curlJitter;
        anchor.LiftMeters = std::clamp(config.DecayingPaint.PeelLiftMeters, 0.001f, 0.15f) *
                            sizeJitter * (0.25f + 0.75f * peelRamp);

        AppendCurledFlakePatch(out.FlakeMesh, anchor, static_cast<uint32>(out.Anchors.size()), config.Seed);
        spatialGrid[ck].push_back(static_cast<uint32>(out.Anchors.size()));
        out.Anchors.push_back(anchor);
    }

    out.FlakeCount = static_cast<uint32>(out.Anchors.size());
    UpdateMeshBounds(out.FlakeMesh);
    return out;
}

} // namespace GameEngine::SurfaceAging
