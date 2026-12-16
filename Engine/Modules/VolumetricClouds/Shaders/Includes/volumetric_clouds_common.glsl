#ifndef GE_VOLUMETRIC_CLOUDS_COMMON_GLSL
#define GE_VOLUMETRIC_CLOUDS_COMMON_GLSL

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Shared curved-planet cloud shell intersection, three-octave multiple scattering,
// and shape/detail density math for volumetric_clouds_march, volumetric_clouds_shadow,
// and volumetric_clouds_panorama.

const float GE_CLOUD_PI = 3.14159265359;
const float GE_CLOUD_TAU = 6.28318530718;
const float GE_CLOUD_PLANET_RADIUS = 6360000.0;
// Fixed-point scale the compat min/max compute bake uses for atomic min/max.
const int GE_CLOUD_MINMAX_ACCURACY = 1 << 22;

float GE_CloudRemap(float v, float minOld, float maxOld, float minNew, float maxNew)
{
    float denom = maxOld - minOld;
    return minNew + (v - minOld) * (maxNew - minNew) / (abs(denom) > 1e-6 ? denom : 1e-6);
}

float GE_CloudRescaleNoise(float value, int packedMax, int packedMin)
{
    float maxVal = float(packedMax) / float(GE_CLOUD_MINMAX_ACCURACY);
    float minVal = 1.0 - float(packedMin) / float(GE_CLOUD_MINMAX_ACCURACY);
    float range = maxVal - minVal;
    return range > 1e-5 ? (value - minVal) / range : value;
}

float GE_CloudHenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 1e-4);
    return (1.0 - g2) / (4.0 * GE_CLOUD_PI * denom * sqrt(denom));
}

float GE_CloudPhaseSingle(float cosTheta, float phaseForward, float phaseBack, float phaseBase, float phaseFactor)
{
    float blend = 0.5;
    float hgBlend = GE_CloudHenyeyGreenstein(cosTheta, phaseForward) * (1.0 - blend) +
                    GE_CloudHenyeyGreenstein(cosTheta, -phaseBack) * blend;
    return phaseBase + hgBlend * phaseFactor;
}

// Planet-shell altitude of a relative-origin position `rayPos`, matching `floorRel` directly above `centerXZ`
// while curving downward toward the horizon over Earth radius GE_CLOUD_PLANET_RADIUS.
float GE_CloudHeightPercent(vec3 rayPos, vec2 centerXZ, float floorRel, float thickness, float radius)
{
    vec2 relXZ = rayPos.xz - centerXZ;
    float rFloor = GE_CLOUD_PLANET_RADIUS + floorRel;
    vec3 relFromCenter = vec3(relXZ.x, rayPos.y + GE_CLOUD_PLANET_RADIUS, relXZ.y);
    float distFromCenter = length(relFromCenter);
    float heightAboveFloor = distFromCenter - rFloor;
    return heightAboveFloor / max(thickness, 1.0);
}

// Intersects a spherical cloud shell [GE_CLOUD_PLANET_RADIUS + yMin, GE_CLOUD_PLANET_RADIUS + yMax] centered
// directly beneath `centerXZ`, bounded by a vertical cylinder of horizontal `radius`.
// Returns (dstToVolume, dstInsideVolume); y == 0 when the ray misses.
vec2 GE_RayCloudShellDst(vec3 rayOrigin, vec3 rayDir, vec2 centerXZ, float radius, float yMin, float yMax)
{
    const float kFar = 1e9;

    // Horizontal cylinder bound centered on the viewer XZ.
    float tCylMin = 0.0;
    float tCylMax = kFar;
    vec2 ocXZ = rayOrigin.xz - centerXZ;
    float aXZ = dot(rayDir.xz, rayDir.xz);
    float cXZ = dot(ocXZ, ocXZ) - radius * radius;
    if (aXZ < 1e-8)
    {
        if (cXZ > 0.0)
            return vec2(0.0);
    }
    else
    {
        float bXZ = 2.0 * dot(ocXZ, rayDir.xz);
        float discXZ = bXZ * bXZ - 4.0 * aXZ * cXZ;
        if (discXZ < 0.0)
            return vec2(0.0);
        float sqXZ = sqrt(discXZ);
        tCylMin = (-bXZ - sqXZ) / (2.0 * aXZ);
        tCylMax = (-bXZ + sqXZ) / (2.0 * aXZ);
    }

    // Concentric planet spheres in the relative frame: center at (centerXZ.x, -GE_CLOUD_PLANET_RADIUS, centerXZ.y).
    // Compute (|oc|^2 - r^2) via dXZ^2 + (y0 - yTarget) * (2*R + y0 + yTarget) to avoid fp32 R^2 cancellation.
    vec3 oc = vec3(rayOrigin.x - centerXZ.x, rayOrigin.y + GE_CLOUD_PLANET_RADIUS, rayOrigin.z - centerXZ.y);
    float dXZ2 = dot(oc.xz, oc.xz);
    float cInner = dXZ2 + (rayOrigin.y - yMin) * (2.0 * GE_CLOUD_PLANET_RADIUS + rayOrigin.y + yMin);
    float cOuter = dXZ2 + (rayOrigin.y - yMax) * (2.0 * GE_CLOUD_PLANET_RADIUS + rayOrigin.y + yMax);
    float b = dot(oc, rayDir);
    float discInner = b * b - cInner;
    float discOuter = b * b - cOuter;

    if (discOuter < 0.0)
        return vec2(0.0);

    float sqOuter = sqrt(discOuter);
    float tOuterNear = -b - sqOuter;
    float tOuterFar = -b + sqOuter;
    if (tOuterFar <= 0.0)
        return vec2(0.0);

    float tShellMin = 0.0;
    float tShellMax = 0.0;
    if (cInner < 0.0)
    {
        // Strictly below inner shell boundary (rOrigin < rInner).
        if (discInner >= 0.0)
        {
            float sqInner = sqrt(discInner);
            float tInnerFar = -b + sqInner;
            tShellMin = max(tInnerFar, 0.0);
            tShellMax = tOuterFar;
        }
        else
        {
            tShellMin = max(tOuterNear, 0.0);
            tShellMax = tOuterFar;
        }
    }
    else if (cOuter > 0.0)
    {
        // Strictly above outer shell boundary (rOrigin > rOuter).
        tShellMin = max(tOuterNear, 0.0);
        if (discInner >= 0.0)
        {
            float sqInner = sqrt(discInner);
            float tInnerNear = -b - sqInner;
            tShellMax = (tInnerNear > 0.0) ? min(tOuterFar, tInnerNear) : tOuterFar;
        }
        else
        {
            tShellMax = tOuterFar;
        }
    }
    else
    {
        // Inside cloud shell (rInner <= rOrigin <= rOuter).
        tShellMin = 0.0;
        if (discInner >= 0.0)
        {
            float sqInner = sqrt(discInner);
            float tInnerNear = -b - sqInner;
            tShellMax = (tInnerNear > 0.0) ? min(tOuterFar, tInnerNear) : tOuterFar;
        }
        else
        {
            tShellMax = tOuterFar;
        }
    }

    float tEnter = max(max(tShellMin, tCylMin), 0.0);
    float tExit = min(tShellMax, tCylMax);
    return vec2(tEnter, max(0.0, tExit - tEnter));
}

// 3-octave multiple-scattering Beer-Powder approximation (0.5^k attenuation & contribution).
float GE_CloudMultiScatterTransmittance(float opticalDepth, float absorptionTowardSun, float darknessThreshold)
{
    float multiScatter = 0.0;
    float attenuation = 1.0;
    float contribution = 0.57;
    for (int octave = 0; octave < 3; ++octave)
    {
        multiScatter += exp(-opticalDepth * absorptionTowardSun * attenuation) * contribution;
        attenuation *= 0.5;
        contribution *= 0.5;
    }
    return darknessThreshold + clamp(multiScatter, 0.0, 1.0) * (1.0 - darknessThreshold);
}

// Height/edge envelope shared between the raymarch, cloud shadow, and upper-hemisphere panorama.
float GE_CloudHeightEdgeWeight(vec3 rayPos, vec2 centerXZ, float floorRel, float thickness, float radius)
{
    float distXZ = length(rayPos.xz - centerXZ);
    float edgeWeight = clamp((radius - distXZ) / max(radius * 0.2, 1.0), 0.0, 1.0);
    float heightPercent = GE_CloudHeightPercent(rayPos, centerXZ, floorRel, thickness, radius);
    float heightGradient = clamp(GE_CloudRemap(heightPercent, 0.0, 0.2, 0.0, 1.0), 0.0, 1.0) *
                           clamp(GE_CloudRemap(heightPercent, 1.0, 0.7, 0.0, 1.0), 0.0, 1.0);
    return heightGradient * edgeWeight;
}

float GE_CloudBaseShapeDensity(vec4 shapeNoise, vec4 shapeWeights, float heightEdgeWeight, float densityOffset)
{
    vec4 normalizedShapeWeights = shapeWeights / max(dot(shapeWeights, vec4(1.0)), 1e-4);
    float shapeFBM = dot(shapeNoise, normalizedShapeWeights) * heightEdgeWeight;
    return shapeFBM + densityOffset * 0.1;
}

float GE_CloudErodedDensity(float baseShapeDensity, vec3 detailNoise, vec3 detailWeights,
                            float heightEdgeWeight, float densityOffset,
                            float detailNoiseWeight, float densityMultiplier)
{
    float shapeFBM = baseShapeDensity - densityOffset * 0.1;
    vec3 normalizedDetailWeights = detailWeights / max(dot(detailWeights, vec3(1.0)), 1e-4);
    float detailFBM = dot(detailNoise, normalizedDetailWeights);
    float oneMinusShape = 1.0 - shapeFBM;
    float detailErodeWeight = oneMinusShape * oneMinusShape * oneMinusShape;
    float cloudDensity = baseShapeDensity - (1.0 - detailFBM) * detailErodeWeight * detailNoiseWeight;
    return max(0.0, cloudDensity) * densityMultiplier * 0.1;
}

#endif
