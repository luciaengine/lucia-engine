#include "Rendering/Materials/LtcAreaLight.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::Rendering
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kMinGgxAlpha = 0.0025f;
constexpr float kMinLobeScale = 0.01f;
constexpr float kMinPolygonArea = 1e-6f;
constexpr float kMinVectorLengthSq = 1e-12f;
constexpr float kEdgeSinEpsilon = 1e-5f;
constexpr std::uint32_t kVndfSampleCount = 256u;

float RadicalInverseVanDerCorput(std::uint32_t bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f; // 1 / 2^32
}

float SmithGgxLambda(float nDotX, float alpha)
{
    const float clamped = std::max(nDotX, 1e-5f);
    const float a2 = alpha * alpha;
    const float oneMinusCosSq = std::max(1.0f - clamped * clamped, 0.0f);
    const float tanSq = oneMinusCosSq / (clamped * clamped);
    return 0.5f * (-1.0f + std::sqrt(1.0f + a2 * tanSq));
}

Mathematics::Vector3 SampleGgxVndfHalfVector(const Mathematics::Vector3& viewDir,
                                             float alpha,
                                             float u1,
                                             float u2)
{
    using Mathematics::Vector3;

    const Vector3 stretchedView =
        Vector3(alpha * viewDir.x, alpha * viewDir.y, viewDir.z).NormalizeOr(Vector3(0.0f, 0.0f, 1.0f));

    const float lenSq = stretchedView.x * stretchedView.x + stretchedView.y * stretchedView.y;
    const Vector3 tangent1 = lenSq > 1e-12f
        ? Vector3(-stretchedView.y, stretchedView.x, 0.0f) * (1.0f / std::sqrt(lenSq))
        : Vector3(1.0f, 0.0f, 0.0f);
    const Vector3 tangent2 = Vector3::Cross(stretchedView, tangent1);

    const float radius = std::sqrt(Math::Clamp01(u1));
    const float phi = kTwoPi * u2;
    const float diskX = radius * std::cos(phi);
    float diskY = radius * std::sin(phi);
    const float blend = 0.5f * (1.0f + stretchedView.z);
    diskY = (1.0f - blend) * std::sqrt(std::max(1.0f - diskX * diskX, 0.0f)) + blend * diskY;

    const float diskZ = std::sqrt(std::max(1.0f - diskX * diskX - diskY * diskY, 0.0f));
    const Vector3 nh = tangent1 * diskX + tangent2 * diskY + stretchedView * diskZ;

    return Vector3(alpha * nh.x, alpha * nh.y, std::max(nh.z, 0.0f)).NormalizeOr(Vector3(0.0f, 0.0f, 1.0f));
}

void BuildLtcEntry(float roughness,
                   float vAxis,
                   Mathematics::Vector4& outMatrix,
                   Mathematics::Vector4& outMagFresnel)
{
    using Mathematics::Vector3;
    using Mathematics::Vector4;

    const float clampedRoughness = Math::Clamp01(roughness);
    const float alpha = std::max(clampedRoughness * clampedRoughness, kMinGgxAlpha);
    const float cosTheta = std::max(1.0f - vAxis * vAxis, 1e-4f);
    const float sinTheta = std::sqrt(std::max(1.0f - cosTheta * cosTheta, 0.0f));
    const Vector3 viewDir(sinTheta, 0.0f, cosTheta);

    const float lambdaV = SmithGgxLambda(cosTheta, alpha);

    std::array<Vector3, kVndfSampleCount> lightDirs {};
    std::array<float, kVndfSampleCount> weights {};

    float sumWeight = 0.0f;
    float sumFresnel = 0.0f;
    Vector3 sumLight(0.0f, 0.0f, 0.0f);

    constexpr float kInvSampleCount = 1.0f / static_cast<float>(kVndfSampleCount);
    for (std::uint32_t sampleIdx = 0u; sampleIdx < kVndfSampleCount; ++sampleIdx)
    {
        const float u1 = (static_cast<float>(sampleIdx) + 0.5f) * kInvSampleCount;
        const float u2 = RadicalInverseVanDerCorput(sampleIdx);

        const Vector3 halfVec = SampleGgxVndfHalfVector(viewDir, alpha, u1, u2);
        const float vDotH = Math::Clamp01(Vector3::Dot(viewDir, halfVec));
        const Vector3 lightDir = (halfVec * (2.0f * vDotH) - viewDir).NormalizeOrZero();

        if (lightDir.z <= 1e-6f)
            continue;

        const float lambdaL = SmithGgxLambda(lightDir.z, alpha);
        const float weight = (1.0f + lambdaV) / std::max(1.0f + lambdaV + lambdaL, 1e-5f);
        const float oneMinusVdotH = 1.0f - vDotH;
        const float oneMinusPow2 = oneMinusVdotH * oneMinusVdotH;
        const float fresnelTerm = oneMinusPow2 * oneMinusPow2 * oneMinusVdotH;

        lightDirs[sampleIdx] = lightDir;
        weights[sampleIdx] = weight;
        sumWeight += weight;
        sumFresnel += weight * fresnelTerm;
        sumLight = sumLight + lightDir * weight;
    }

    const float norm = Math::Clamp01(sumWeight * kInvSampleCount);
    const float fresnel = std::clamp(sumFresnel * kInvSampleCount, 0.0f, norm);

    Vector3 meanDir = Vector3(sumLight.x, 0.0f, std::max(sumLight.z, 1e-5f)).NormalizeOr(Vector3(0.0f, 0.0f, 1.0f));
    const float sinPhi = meanDir.x;
    const float cosPhi = meanDir.z;

    const Vector3 basisX(cosPhi, 0.0f, -sinPhi);
    const Vector3 basisY(0.0f, 1.0f, 0.0f);
    const Vector3 basisZ = meanDir;

    float muXX = 0.0f;
    float muYY = 0.0f;
    float muZZ = 0.0f;
    float momentWeight = 0.0f;

    for (std::uint32_t sampleIdx = 0u; sampleIdx < kVndfSampleCount; ++sampleIdx)
    {
        const float w = weights[sampleIdx];
        if (w <= 0.0f)
            continue;

        const Vector3& lightDir = lightDirs[sampleIdx];
        const float zLocal = Vector3::Dot(lightDir, basisZ);
        if (zLocal <= 0.0f)
            continue;

        const float xLocal = Vector3::Dot(lightDir, basisX);
        const float yLocal = Vector3::Dot(lightDir, basisY);
        muXX += w * xLocal * xLocal;
        muYY += w * yLocal * yLocal;
        muZZ += w * zLocal * zLocal;
        momentWeight += w;
    }

    float scaleX = 1.0f;
    float scaleY = 1.0f;
    if (momentWeight > 1e-6f && muZZ > 1e-6f)
    {
        scaleX = std::clamp(std::sqrt(2.0f * muXX / muZZ), kMinLobeScale, 1.0f);
        scaleY = std::clamp(std::sqrt(2.0f * muYY / muZZ), kMinLobeScale, 1.0f);
        // Enforce exact azimuthal symmetry at normal incidence where GGX is isotropic.
        if (sinTheta < 1e-4f)
        {
            const float isotropicScale = 0.5f * (scaleX + scaleY);
            scaleX = isotropicScale;
            scaleY = isotropicScale;
        }
    }

    const float ratio = scaleY / scaleX;
    outMatrix = Vector4(
        ratio * cosPhi,
        -ratio * sinPhi,
        scaleY * sinPhi,
        scaleY * cosPhi);

    outMagFresnel = Vector4(norm, fresnel, 1.0f, alpha);
}

Mathematics::Vector3 EvaluateEdgeVector(const Mathematics::Vector3& p1,
                                        const Mathematics::Vector3& p2)
{
    using Mathematics::Vector3;

    const float cosTheta = std::clamp(Vector3::Dot(p1, p2), -1.0f, 1.0f);
    const Vector3 crossVec = Vector3::Cross(p1, p2);
    const float sinTheta = crossVec.Length();

    if (sinTheta < kEdgeSinEpsilon)
    {
        if (cosTheta >= 0.0f)
            return crossVec;
        return Vector3(0.0f, 0.0f, 0.0f);
    }

    const float theta = std::acos(cosTheta);
    return crossVec * (theta / sinTheta);
}

float SanitizeUnitValue(float value)
{
    if (!std::isfinite(value))
        return 0.0f;
    return Math::Clamp01(value);
}

Mathematics::Vector3 IntersectHorizonEdge(const Mathematics::Vector3& a,
                                          const Mathematics::Vector3& b)
{
    const float denom = a.z - b.z;
    if (std::abs(denom) < 1e-12f)
        return Mathematics::Vector3(a.x, a.y, 0.0f);

    const float t = Math::Clamp01(a.z / denom);
    return Mathematics::Vector3(
        Math::Lerp(a.x, b.x, t),
        Math::Lerp(a.y, b.y, t),
        0.0f);
}

} // namespace

LtcLutTable::LtcLutTable(std::uint32_t resolution,
                         std::vector<Mathematics::Vector4> matrixData,
                         std::vector<Mathematics::Vector4> magFresnelData)
    : m_Resolution(resolution)
    , m_MatrixData(std::move(matrixData))
    , m_MagFresnelData(std::move(magFresnelData))
{
}

LtcSample LtcLutTable::Sample(float roughness, float nDotV) const
{
    LtcSample result;
    if (!IsValid())
        return result;

    const Mathematics::Vector2 uv = ComputeLtcLutCoords(roughness, nDotV, m_Resolution);
    const float maxIndex = static_cast<float>(m_Resolution - 1u);
    const float fx = std::clamp(uv.x * static_cast<float>(m_Resolution) - 0.5f, 0.0f, maxIndex);
    const float fy = std::clamp(uv.y * static_cast<float>(m_Resolution) - 0.5f, 0.0f, maxIndex);

    const std::uint32_t x0 = static_cast<std::uint32_t>(std::floor(fx));
    const std::uint32_t y0 = static_cast<std::uint32_t>(std::floor(fy));
    const std::uint32_t x1 = std::min(x0 + 1u, m_Resolution - 1u);
    const std::uint32_t y1 = std::min(y0 + 1u, m_Resolution - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const auto fetch = [&](const std::vector<Mathematics::Vector4>& data,
                           std::uint32_t x,
                           std::uint32_t y) -> const Mathematics::Vector4&
    {
        return data[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_Resolution) + static_cast<std::size_t>(x)];
    };

    const auto bilerp = [&](const std::vector<Mathematics::Vector4>& data) -> Mathematics::Vector4
    {
        const Mathematics::Vector4 row0 = fetch(data, x0, y0) * (1.0f - tx) + fetch(data, x1, y0) * tx;
        const Mathematics::Vector4 row1 = fetch(data, x0, y1) * (1.0f - tx) + fetch(data, x1, y1) * tx;
        return row0 * (1.0f - ty) + row1 * ty;
    };

    const Mathematics::Vector4 packedMatrix = bilerp(m_MatrixData);
    const Mathematics::Vector4 packedMag = bilerp(m_MagFresnelData);

    result.InverseMatrix = UnpackLtcInverseMatrix(packedMatrix);
    result.Norm = Math::Clamp01(packedMag.x);
    result.Fresnel = std::clamp(packedMag.y, 0.0f, result.Norm);
    result.DiffuseNorm = Math::Clamp01(packedMag.z);
    return result;
}

Mathematics::Vector2 ComputeLtcLutCoords(float roughness, float nDotV, std::uint32_t resolution)
{
    if (resolution <= 1u)
        return Mathematics::Vector2(0.5f, 0.5f);

    const float u = Math::Clamp01(roughness);
    const float v = std::sqrt(Math::Clamp01(1.0f - Math::Clamp01(nDotV)));
    const float resF = static_cast<float>(resolution);
    const float scale = (resF - 1.0f) / resF;
    const float bias = 0.5f / resF;
    return Mathematics::Vector2(u * scale + bias, v * scale + bias);
}

Mathematics::Matrix3x3 UnpackLtcInverseMatrix(const Mathematics::Vector4& packed)
{
    using Mathematics::Matrix3x3;
    using Mathematics::Vector3;

    return Matrix3x3::FromRows(
        Vector3(packed.x, 0.0f, packed.y),
        Vector3(0.0f, 1.0f, 0.0f),
        Vector3(packed.z, 0.0f, packed.w));
}

LtcLutTable GenerateLtcLutTable(std::uint32_t resolution)
{
    if (resolution == 0u)
        return LtcLutTable();

    const std::size_t count = static_cast<std::size_t>(resolution) * static_cast<std::size_t>(resolution);
    std::vector<Mathematics::Vector4> matrixData(count);
    std::vector<Mathematics::Vector4> magFresnelData(count);

    const float invMax = resolution > 1u ? (1.0f / static_cast<float>(resolution - 1u)) : 0.0f;

    for (std::uint32_t y = 0u; y < resolution; ++y)
    {
        const float vAxis = static_cast<float>(y) * invMax;
        for (std::uint32_t x = 0u; x < resolution; ++x)
        {
            const float roughness = static_cast<float>(x) * invMax;
            const std::size_t idx =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(resolution) + static_cast<std::size_t>(x);
            BuildLtcEntry(roughness, vAxis, matrixData[idx], magFresnelData[idx]);
        }
    }

    return LtcLutTable(resolution, std::move(matrixData), std::move(magFresnelData));
}

const LtcLutTable& GetSharedLtcLutTable()
{
    static const LtcLutTable s_Table = GenerateLtcLutTable(kLtcLutSize);
    return s_Table;
}

void BuildLtcShadingBasis(const Mathematics::Vector3& normal,
                          const Mathematics::Vector3& viewDirection,
                          Mathematics::Vector3& outTangent1,
                          Mathematics::Vector3& outTangent2)
{
    using Mathematics::Vector3;

    const Vector3 unitNormal = normal.NormalizeOr(Vector3(0.0f, 0.0f, 1.0f));
    const Vector3 projected = viewDirection - unitNormal * Vector3::Dot(viewDirection, unitNormal);
    if (projected.LengthSquared() < 1e-8f)
    {
        const Vector3 fallback = std::abs(unitNormal.z) < 0.9f
            ? Vector3(0.0f, 0.0f, 1.0f)
            : Vector3(1.0f, 0.0f, 0.0f);
        outTangent1 = Vector3::Cross(unitNormal, fallback).NormalizeOr(Vector3(1.0f, 0.0f, 0.0f));
    }
    else
    {
        outTangent1 = projected.Normalize();
    }

    outTangent2 = Vector3::Cross(unitNormal, outTangent1).NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
}

std::size_t ClipPolygonAboveHorizon(std::span<const Mathematics::Vector3> polygon,
                                    std::span<Mathematics::Vector3, kLtcMaxClippedVertices> outClipped)
{
    const std::size_t inputCount = std::min(polygon.size(), kLtcMaxPolygonVertices);
    if (inputCount < 3u)
        return 0u;

    std::size_t outCount = 0u;
    Mathematics::Vector3 prev = polygon[inputCount - 1u];
    bool prevAbove = prev.z >= 0.0f;

    for (std::size_t i = 0u; i < inputCount; ++i)
    {
        const Mathematics::Vector3& curr = polygon[i];
        const bool currAbove = curr.z >= 0.0f;

        if (currAbove)
        {
            if (!prevAbove && outCount < kLtcMaxClippedVertices)
                outClipped[outCount++] = IntersectHorizonEdge(prev, curr);
            if (outCount < kLtcMaxClippedVertices)
                outClipped[outCount++] = curr;
        }
        else if (prevAbove && outCount < kLtcMaxClippedVertices)
        {
            outClipped[outCount++] = IntersectHorizonEdge(prev, curr);
        }

        prev = curr;
        prevAbove = currAbove;
    }

    return outCount;
}

float IntegrateClippedPolygon(std::span<const Mathematics::Vector3> clippedPolygon, bool twoSided)
{
    using Mathematics::Vector3;

    const std::size_t count = clippedPolygon.size();
    if (count < 3u)
        return 0.0f;

    std::array<Vector3, kLtcMaxClippedVertices> unitVerts {};
    std::size_t validCount = 0u;
    for (std::size_t i = 0u; i < count && validCount < kLtcMaxClippedVertices; ++i)
    {
        const float lenSq = clippedPolygon[i].LengthSquared();
        if (lenSq <= kMinVectorLengthSq)
            continue;
        unitVerts[validCount++] = clippedPolygon[i] * (1.0f / std::sqrt(lenSq));
    }

    if (validCount < 3u)
        return 0.0f;

    Vector3 vectorSum(0.0f, 0.0f, 0.0f);
    for (std::size_t i = 0u; i < validCount; ++i)
    {
        const std::size_t next = (i + 1u) % validCount;
        vectorSum = vectorSum + EvaluateEdgeVector(unitVerts[i], unitVerts[next]);
    }

    const float rawFormFactor = twoSided ? std::abs(vectorSum.z) : std::max(vectorSum.z, 0.0f);
    return Math::Clamp01(rawFormFactor / kTwoPi);
}

float EvaluatePolygonFormFactor(std::span<const Mathematics::Vector3> localPolygon,
                                const Mathematics::Matrix3x3& inverseMatrix,
                                bool twoSided)
{
    const std::size_t inputCount = std::min(localPolygon.size(), kLtcMaxPolygonVertices);
    if (inputCount < 3u)
        return 0.0f;

    std::array<Mathematics::Vector3, kLtcMaxPolygonVertices> transformed {};
    for (std::size_t i = 0u; i < inputCount; ++i)
        transformed[i] = inverseMatrix.Transform(localPolygon[i]);

    std::array<Mathematics::Vector3, kLtcMaxClippedVertices> clipped {};
    const std::size_t clippedCount = ClipPolygonAboveHorizon(
        std::span<const Mathematics::Vector3>(transformed.data(), inputCount), clipped);
    if (clippedCount < 3u)
        return 0.0f;

    return IntegrateClippedPolygon(
        std::span<const Mathematics::Vector3>(clipped.data(), clippedCount), twoSided);
}

float ResolveAreaLightRadiance(float intensity,
                               AreaLightIntensityUnit unit,
                               float surfaceArea,
                               bool twoSided)
{
    if (!std::isfinite(intensity) || intensity <= 0.0f)
        return 0.0f;

    const float safeArea = std::max(surfaceArea, kMinPolygonArea);
    constexpr float kInvRefWhite = 1.0f / kLtcReferenceWhiteNits;

    switch (unit)
    {
    case AreaLightIntensityUnit::Candela:
        return (intensity / safeArea) * kInvRefWhite;
    case AreaLightIntensityUnit::Lumen:
        return (intensity / ((twoSided ? kTwoPi : kPi) * safeArea)) * kInvRefWhite;
    case AreaLightIntensityUnit::Radiance:
    default:
        return intensity;
    }
}

LtcAreaLightResult EvaluateRectAreaLight(const RectAreaLightDesc& light,
                                         const LtcSurfaceParams& surface,
                                         const Mathematics::Vector3& shadingPosition,
                                         const Mathematics::Vector3& shadingNormal,
                                         const Mathematics::Vector3& viewDirection,
                                         const LtcLutTable& lut)
{
    using Mathematics::Vector3;

    LtcAreaLightResult result;
    if (light.Width <= 0.0f || light.Height <= 0.0f || light.Intensity <= 0.0f)
        return result;

    const Vector3 lightNormal = light.Normal.NormalizeOr(Vector3(0.0f, -1.0f, 0.0f));
    if (!light.TwoSided && Vector3::Dot(shadingPosition - light.Center, lightNormal) <= 0.0f)
        return result;

    Vector3 lightRight = light.Right - lightNormal * Vector3::Dot(light.Right, lightNormal);
    if (lightRight.LengthSquared() < 1e-8f)
    {
        const Vector3 fallback = std::abs(lightNormal.y) < 0.9f
            ? Vector3(0.0f, 1.0f, 0.0f)
            : Vector3(1.0f, 0.0f, 0.0f);
        lightRight = Vector3::Cross(fallback, lightNormal).NormalizeOr(Vector3(1.0f, 0.0f, 0.0f));
    }
    else
    {
        lightRight = lightRight.Normalize();
    }

    // Cross(right, lightNormal) produces CCW winding when viewed from the emitting side,
    // ensuring a positive z component from the Baum/Heitz edge integral for front faces.
    const Vector3 lightUp = Vector3::Cross(lightRight, lightNormal).NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));

    const float halfWidth = 0.5f * light.Width;
    const float halfHeight = 0.5f * light.Height;
    const Vector3 dx = lightRight * halfWidth;
    const Vector3 dy = lightUp * halfHeight;

    const std::array<Vector3, 4> worldCorners {
        light.Center - dx - dy,
        light.Center + dx - dy,
        light.Center + dx + dy,
        light.Center - dx + dy
    };

    const Vector3 unitNormal = shadingNormal.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 unitView = viewDirection.NormalizeOr(unitNormal);
    const float nDotV = Math::Clamp01(Vector3::Dot(unitNormal, unitView));

    Vector3 tangent1;
    Vector3 tangent2;
    BuildLtcShadingBasis(unitNormal, unitView, tangent1, tangent2);

    std::array<Vector3, 4> localCorners {};
    for (std::size_t i = 0u; i < 4u; ++i)
    {
        const Vector3 rel = worldCorners[i] - shadingPosition;
        localCorners[i] = Vector3(
            Vector3::Dot(rel, tangent1),
            Vector3::Dot(rel, tangent2),
            Vector3::Dot(rel, unitNormal));
    }

    const float surfaceArea = light.Width * light.Height;
    const float radiance = ResolveAreaLightRadiance(light.Intensity, light.IntensityUnit, surfaceArea, light.TwoSided);
    const float lightR = std::max(light.Color.r, 0.0f) * radiance;
    const float lightG = std::max(light.Color.g, 0.0f) * radiance;
    const float lightB = std::max(light.Color.b, 0.0f) * radiance;

    const LtcSample sample = lut.Sample(surface.Roughness, nDotV);

    result.DiffuseFormFactor = EvaluatePolygonFormFactor(
        localCorners, Mathematics::Matrix3x3::Identity(), light.TwoSided);
    result.SpecularFormFactor = EvaluatePolygonFormFactor(
        localCorners, sample.InverseMatrix, light.TwoSided);

    const float diffuseScale = result.DiffuseFormFactor * sample.DiffuseNorm;
    result.Diffuse = ColorLinear(
        lightR * std::max(surface.DiffuseAlbedo.r, 0.0f) * diffuseScale,
        lightG * std::max(surface.DiffuseAlbedo.g, 0.0f) * diffuseScale,
        lightB * std::max(surface.DiffuseAlbedo.b, 0.0f) * diffuseScale,
        1.0f);

    const float f0R = Math::Clamp01(surface.SpecularF0.r);
    const float f0G = Math::Clamp01(surface.SpecularF0.g);
    const float f0B = Math::Clamp01(surface.SpecularF0.b);
    const float specR = f0R * sample.Norm + (1.0f - f0R) * sample.Fresnel;
    const float specG = f0G * sample.Norm + (1.0f - f0G) * sample.Fresnel;
    const float specB = f0B * sample.Norm + (1.0f - f0B) * sample.Fresnel;

    result.Specular = ColorLinear(
        lightR * specR * result.SpecularFormFactor,
        lightG * specG * result.SpecularFormFactor,
        lightB * specB * result.SpecularFormFactor,
        1.0f);

    return result;
}

float FilterAreaLightVisibility(float currentVisibility,
                                float historyVisibility,
                                std::span<const float> neighborhoodSamples,
                                float currentDepth,
                                float historyDepth,
                                bool historyValid,
                                const AreaLightVisibilityFilterParams& params)
{
    const float current = SanitizeUnitValue(currentVisibility);

    if (!historyValid || !std::isfinite(historyVisibility))
        return current;

    if (!std::isfinite(currentDepth) || !std::isfinite(historyDepth))
        return current;

    const float depthDelta = std::abs(currentDepth - historyDepth);
    const float depthLimit = std::max(params.DepthThreshold, 0.0f) * std::max(std::abs(currentDepth), 1e-4f);
    if (depthDelta > depthLimit)
        return current;

    float sum = 0.0f;
    float sumSq = 0.0f;
    std::size_t validCount = 0u;
    for (float sample : neighborhoodSamples)
    {
        if (!std::isfinite(sample))
            continue;
        const float clamped = Math::Clamp01(sample);
        sum += clamped;
        sumSq += clamped * clamped;
        ++validCount;
    }

    float minBound = current;
    float maxBound = current;
    if (validCount > 0u)
    {
        const float invCount = 1.0f / static_cast<float>(validCount);
        const float mean = sum * invCount;
        const float variance = std::max(sumSq * invCount - mean * mean, 0.0f);
        const float stdDev = std::sqrt(variance);
        const float gamma = std::max(params.VarianceGamma, 0.0f);
        minBound = Math::Clamp01(mean - gamma * stdDev);
        maxBound = Math::Clamp01(mean + gamma * stdDev);
    }

    const float clampedHistory = std::clamp(SanitizeUnitValue(historyVisibility), minBound, maxBound);
    const float blend = Math::Clamp01(params.BlendFactor);
    return Math::Clamp01(Math::Lerp(clampedHistory, current, blend));
}

} // namespace GameEngine::Rendering
