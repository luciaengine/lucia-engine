// Clean-room analytic polygonal and rectangular area light shading using
// Linearly Transformed Cosines (LTC), horizon clipping, and Baum/Heitz edge integration.
// Inspired by Heitz et al. 2016 ("Real-Time Polygonal-Light Shading with Linearly Transformed Cosines").
//
// Descriptor-free include library: callers pass their bound LTC LUT samplers:
//   - ltcMatrixLut: RGBA32F table packing normalized inverse-M entries (m00, m02, m20, m22) with m11 = 1
//   - ltcMagFresnelLut: RGBA32F table packing (norm, fresnel, diffuseNorm, ggxAlpha)
// Matches Engine/Modules/Rendering/Include/Rendering/Materials/LtcAreaLight.h.

#ifndef GE_LTC_AREA_LIGHT_GLSL
#define GE_LTC_AREA_LIGHT_GLSL

const float GE_LTC_PI = 3.14159265359;
const float GE_LTC_TWO_PI = 6.28318530718;
const float GE_LTC_REFERENCE_WHITE_NITS = 203.0;
const float GE_LTC_MIN_POLYGON_AREA = 1e-6;
const float GE_LTC_MIN_VECTOR_LENGTH_SQ = 1e-12;
const float GE_LTC_EDGE_SIN_EPSILON = 1e-5;

const uint GE_LTC_UNIT_RADIANCE = 0u;
const uint GE_LTC_UNIT_CANDELA = 1u;
const uint GE_LTC_UNIT_LUMEN = 2u;

struct GE_LtcAreaLightResult
{
    vec3 diffuse;
    vec3 specular;
    float diffuseFormFactor;
    float specularFormFactor;
};

// Computes texel-center LUT UV coordinates matching LtcLutTable::Sample().
vec2 GE_LtcLutCoords(float roughness, float nDotV, float lutSize)
{
    if (lutSize <= 1.0)
        return vec2(0.5);

    float u = clamp(roughness, 0.0, 1.0);
    float v = sqrt(clamp(1.0 - clamp(nDotV, 0.0, 1.0), 0.0, 1.0));
    float scale = (lutSize - 1.0) / lutSize;
    float bias = 0.5 / lutSize;
    return vec2(u * scale + bias, v * scale + bias);
}

// Unpacks (m00, m02, m20, m22) with m11 = 1 into a column-major GLSL mat3 matching
// UnpackLtcInverseMatrix() in LtcAreaLight.cpp.
mat3 GE_LtcUnpackInverseMatrix(vec4 packed)
{
    return mat3(
        vec3(packed.x, 0.0, packed.z),
        vec3(0.0, 1.0, 0.0),
        vec3(packed.y, 0.0, packed.w));
}

// Converts authored area-light intensity into scene-linear uniform radiance.
float GE_LtcResolveAreaLightRadiance(float intensity, uint intensityUnit, float surfaceArea, bool twoSided)
{
    if (intensity <= 0.0)
        return 0.0;

    float safeArea = max(surfaceArea, GE_LTC_MIN_POLYGON_AREA);
    float invRefWhite = 1.0 / GE_LTC_REFERENCE_WHITE_NITS;
    if (intensityUnit == GE_LTC_UNIT_CANDELA)
        return (intensity / safeArea) * invRefWhite;
    if (intensityUnit == GE_LTC_UNIT_LUMEN)
        return (intensity / ((twoSided ? GE_LTC_TWO_PI : GE_LTC_PI) * safeArea)) * invRefWhite;
    return intensity;
}

// Builds a right-handed tangent-space basis (t1, t2, n) where viewDir lies in the (t1, n) half-plane.
void GE_LtcBuildShadingBasis(vec3 normal, vec3 viewDir, out vec3 tangent1, out vec3 tangent2)
{
    float nLenSq = dot(normal, normal);
    vec3 unitNormal = nLenSq > GE_LTC_MIN_VECTOR_LENGTH_SQ ? normal * inversesqrt(nLenSq) : vec3(0.0, 0.0, 1.0);
    vec3 projected = viewDir - unitNormal * dot(viewDir, unitNormal);
    float pLenSq = dot(projected, projected);
    if (pLenSq < 1e-8)
    {
        vec3 fallback = abs(unitNormal.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
        tangent1 = normalize(cross(unitNormal, fallback));
    }
    else
    {
        tangent1 = projected * inversesqrt(pLenSq);
    }

    tangent2 = normalize(cross(unitNormal, tangent1));
}

// Computes world-space corners of a rectangular area light with CCW winding from the emitting side.
void GE_LtcBuildRectVertices(vec3 center,
                             vec3 lightNormal,
                             vec3 lightRight,
                             float width,
                             float height,
                             out vec3 corners[4])
{
    float nLenSq = dot(lightNormal, lightNormal);
    vec3 n = nLenSq > GE_LTC_MIN_VECTOR_LENGTH_SQ ? lightNormal * inversesqrt(nLenSq) : vec3(0.0, -1.0, 0.0);

    vec3 r = lightRight - n * dot(lightRight, n);
    float rLenSq = dot(r, r);
    if (rLenSq < 1e-8)
    {
        vec3 fallback = abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        r = normalize(cross(fallback, n));
    }
    else
    {
        r = r * inversesqrt(rLenSq);
    }

    vec3 u = normalize(cross(r, n));
    vec3 dx = r * (0.5 * width);
    vec3 dy = u * (0.5 * height);

    corners[0] = center - dx - dy;
    corners[1] = center + dx - dy;
    corners[2] = center + dx + dy;
    corners[3] = center - dx + dy;
}

vec3 GE_LtcIntersectHorizonEdge(vec3 a, vec3 b)
{
    float denom = a.z - b.z;
    if (abs(denom) < 1e-12)
        return vec3(a.x, a.y, 0.0);

    float t = clamp(a.z / denom, 0.0, 1.0);
    return vec3(mix(a.x, b.x, t), mix(a.y, b.y, t), 0.0);
}

// Sutherland-Hodgman clip of a convex polygon (up to 8 vertices) against the upper hemisphere z >= 0.
int GE_LtcClipPolygonAboveHorizon(vec3 polygon[8], int count, out vec3 clipped[16])
{
    for (int i = 0; i < 16; ++i)
        clipped[i] = vec3(0.0);

    int inputCount = min(count, 8);
    if (inputCount < 3)
        return 0;

    int outCount = 0;
    vec3 prev = polygon[inputCount - 1];
    bool prevAbove = prev.z >= 0.0;

    for (int i = 0; i < 8; ++i)
    {
        if (i >= inputCount)
            break;

        vec3 curr = polygon[i];
        bool currAbove = curr.z >= 0.0;

        if (currAbove)
        {
            if (!prevAbove && outCount < 16)
                clipped[outCount++] = GE_LtcIntersectHorizonEdge(prev, curr);
            if (outCount < 16)
                clipped[outCount++] = curr;
        }
        else if (prevAbove && outCount < 16)
        {
            clipped[outCount++] = GE_LtcIntersectHorizonEdge(prev, curr);
        }

        prev = curr;
        prevAbove = currAbove;
    }

    return outCount;
}

// Exact Baum/Heitz solid-angle vector edge integral for one normalized polygon edge.
vec3 GE_LtcEdgeVector(vec3 p1, vec3 p2)
{
    float cosTheta = clamp(dot(p1, p2), -1.0, 1.0);
    vec3 crossVec = cross(p1, p2);
    float sinTheta = length(crossVec);

    if (sinTheta < GE_LTC_EDGE_SIN_EPSILON)
        return cosTheta >= 0.0 ? crossVec : vec3(0.0);

    float theta = acos(cosTheta);
    return crossVec * (theta / sinTheta);
}

// Integrates a horizon-clipped convex polygon into a normalized cosine form factor in [0, 1].
float GE_LtcIntegrateClippedPolygon(vec3 clipped[16], int count, bool twoSided)
{
    if (count < 3)
        return 0.0;

    vec3 unitVerts[16];
    int validCount = 0;
    for (int i = 0; i < 16; ++i)
    {
        if (i >= count)
            break;
        float lenSq = dot(clipped[i], clipped[i]);
        if (lenSq <= GE_LTC_MIN_VECTOR_LENGTH_SQ)
            continue;
        unitVerts[validCount++] = clipped[i] * inversesqrt(lenSq);
    }

    if (validCount < 3)
        return 0.0;

    vec3 vectorSum = vec3(0.0);
    for (int i = 0; i < 16; ++i)
    {
        if (i >= validCount)
            break;
        int next = (i + 1 == validCount) ? 0 : (i + 1);
        vectorSum += GE_LtcEdgeVector(unitVerts[i], unitVerts[next]);
    }

    float rawFormFactor = twoSided ? abs(vectorSum.z) : max(vectorSum.z, 0.0);
    return clamp(rawFormFactor / GE_LTC_TWO_PI, 0.0, 1.0);
}

// Transforms a convex polygon by invM, clips against z = 0, and integrates its LTC form factor.
float GE_LtcEvaluatePolygonFormFactor(vec3 localPolygon[8], int count, mat3 invM, bool twoSided)
{
    vec3 transformed[8];
    int inputCount = min(count, 8);
    if (inputCount < 3)
        return 0.0;

    for (int i = 0; i < 8; ++i)
    {
        transformed[i] = (i < inputCount) ? (invM * localPolygon[i]) : vec3(0.0);
    }

    vec3 clipped[16];
    int clippedCount = GE_LtcClipPolygonAboveHorizon(transformed, inputCount, clipped);
    return GE_LtcIntegrateClippedPolygon(clipped, clippedCount, twoSided);
}

// Evaluates diffuse and GGX specular radiance from a rectangular area light using bound LTC LUT textures.
GE_LtcAreaLightResult GE_LtcEvaluateRectAreaLight(
    vec3 lightCenter,
    vec3 lightNormal,
    vec3 lightRight,
    float lightWidth,
    float lightHeight,
    vec3 lightColor,
    float lightIntensity,
    uint intensityUnit,
    bool twoSided,
    vec3 diffuseAlbedo,
    vec3 specularF0,
    float roughness,
    vec3 shadingPos,
    vec3 shadingNormal,
    vec3 viewDir,
    sampler2D ltcMatrixLut,
    sampler2D ltcMagFresnelLut,
    float lutSize)
{
    GE_LtcAreaLightResult result;
    result.diffuse = vec3(0.0);
    result.specular = vec3(0.0);
    result.diffuseFormFactor = 0.0;
    result.specularFormFactor = 0.0;

    if (lightWidth <= 0.0 || lightHeight <= 0.0 || lightIntensity <= 0.0)
        return result;

    float lnLenSq = dot(lightNormal, lightNormal);
    vec3 unitLightNormal = lnLenSq > GE_LTC_MIN_VECTOR_LENGTH_SQ
        ? lightNormal * inversesqrt(lnLenSq)
        : vec3(0.0, -1.0, 0.0);
    if (!twoSided && dot(shadingPos - lightCenter, unitLightNormal) <= 0.0)
        return result;

    vec3 worldCorners[4];
    GE_LtcBuildRectVertices(lightCenter, unitLightNormal, lightRight, lightWidth, lightHeight, worldCorners);

    float nLenSq = dot(shadingNormal, shadingNormal);
    vec3 unitNormal = nLenSq > GE_LTC_MIN_VECTOR_LENGTH_SQ
        ? shadingNormal * inversesqrt(nLenSq)
        : vec3(0.0, 1.0, 0.0);
    float vLenSq = dot(viewDir, viewDir);
    vec3 unitView = vLenSq > GE_LTC_MIN_VECTOR_LENGTH_SQ ? viewDir * inversesqrt(vLenSq) : unitNormal;
    float nDotV = clamp(dot(unitNormal, unitView), 0.0, 1.0);

    vec3 tangent1;
    vec3 tangent2;
    GE_LtcBuildShadingBasis(unitNormal, unitView, tangent1, tangent2);

    vec3 localPoly[8];
    for (int i = 0; i < 4; ++i)
    {
        vec3 rel = worldCorners[i] - shadingPos;
        localPoly[i] = vec3(dot(rel, tangent1), dot(rel, tangent2), dot(rel, unitNormal));
    }
    for (int i = 4; i < 8; ++i)
        localPoly[i] = vec3(0.0);

    vec2 uv = GE_LtcLutCoords(roughness, nDotV, lutSize);
    vec4 packedMatrix = texture(ltcMatrixLut, uv);
    vec4 packedMag = texture(ltcMagFresnelLut, uv);

    mat3 invM = GE_LtcUnpackInverseMatrix(packedMatrix);
    float norm = clamp(packedMag.x, 0.0, 1.0);
    float fresnel = clamp(packedMag.y, 0.0, norm);
    float diffuseNorm = clamp(packedMag.z, 0.0, 1.0);

    float radiance = GE_LtcResolveAreaLightRadiance(lightIntensity, intensityUnit, lightWidth * lightHeight, twoSided);
    vec3 emitted = max(lightColor, vec3(0.0)) * radiance;

    result.diffuseFormFactor = GE_LtcEvaluatePolygonFormFactor(localPoly, 4, mat3(1.0), twoSided);
    result.specularFormFactor = GE_LtcEvaluatePolygonFormFactor(localPoly, 4, invM, twoSided);

    result.diffuse = emitted * max(diffuseAlbedo, vec3(0.0)) * (result.diffuseFormFactor * diffuseNorm);

    vec3 f0 = clamp(specularF0, vec3(0.0), vec3(1.0));
    vec3 fresnelWeight = f0 * norm + (vec3(1.0) - f0) * fresnel;
    result.specular = emitted * fresnelWeight * result.specularFormFactor;
    return result;
}

// Per-light depth-validated temporal visibility filter clamping history to mean +/- gamma * stdDev.
float GE_LtcFilterAreaLightVisibility(
    float currentVisibility,
    float historyVisibility,
    float neighborhoodMean,
    float neighborhoodStdDev,
    float currentDepth,
    float historyDepth,
    bool historyValid,
    float blendFactor,
    float varianceGamma,
    float depthThreshold)
{
    float current = clamp(currentVisibility, 0.0, 1.0);
    if (!historyValid)
        return current;

    float depthDelta = abs(currentDepth - historyDepth);
    float depthLimit = max(depthThreshold, 0.0) * max(abs(currentDepth), 1e-4);
    if (depthDelta > depthLimit)
        return current;

    float safeMean = clamp(neighborhoodMean, 0.0, 1.0);
    float safeStdDev = max(neighborhoodStdDev, 0.0);
    float gamma = max(varianceGamma, 0.0);
    float minBound = clamp(safeMean - gamma * safeStdDev, 0.0, 1.0);
    float maxBound = clamp(safeMean + gamma * safeStdDev, 0.0, 1.0);

    float clampedHistory = clamp(clamp(historyVisibility, 0.0, 1.0), minBound, maxBound);
    return clamp(mix(clampedHistory, current, clamp(blendFactor, 0.0, 1.0)), 0.0, 1.0);
}

#endif // GE_LTC_AREA_LIGHT_GLSL
