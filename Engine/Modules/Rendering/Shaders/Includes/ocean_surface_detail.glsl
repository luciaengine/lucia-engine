// Ocean normal-variance roughness filtering and multi-sheet wind gust envelopes.
// Pure math mirror of Engine/Modules/Ocean/Include/Ocean/OceanSurfaceDetail.h.

#ifndef GE_OCEAN_SURFACE_DETAIL_GLSL
#define GE_OCEAN_SURFACE_DETAIL_GLSL

const float GE_OCEAN_TWO_PI = 6.28318530718;
const float GE_OCEAN_MIN_NORMAL_LENGTH = 0.01;

// Toksvig-style slope variance from the length of a mip-filtered average normal.
float GE_OceanNormalVariance(float averageNormalLength, float varianceScale)
{
    if (varianceScale <= 0.0)
        return 0.0;
    float clampedLength = clamp(averageNormalLength, GE_OCEAN_MIN_NORMAL_LENGTH, 1.0);
    return ((1.0 - clampedLength) / clampedLength) * varianceScale;
}

// Broadens baseRoughness in squared-roughness space and clamps to [base, max].
float GE_OceanApplyVarianceToRoughness(float baseRoughness, float normalVariance, float maxRoughness)
{
    float lowRoughness = clamp(baseRoughness, 0.0, 1.0);
    float highRoughness = max(clamp(maxRoughness, 0.0, 1.0), lowRoughness);
    if (normalVariance <= 0.0)
        return lowRoughness;
    float broadened = sqrt(max(lowRoughness * lowRoughness + normalVariance, 0.0));
    return clamp(broadened, lowRoughness, highRoughness);
}

// Combines normal filtering loss with distance and grazing-angle broadening.
float GE_OceanGrazingRoughness(float baseRoughness,
                               float averageNormalLength,
                               float distanceMeters,
                               float viewDotNormal,
                               float varianceScale,
                               float grazingDistanceMeters,
                               float grazingRoughnessBoost,
                               float maxRoughness)
{
    float normalVariance = GE_OceanNormalVariance(averageNormalLength, varianceScale);
    float distanceFactor = smoothstep(0.0, max(grazingDistanceMeters, 1.0), max(distanceMeters, 0.0));
    float grazingFactor = 1.0 - clamp(abs(viewDotNormal), 0.0, 1.0);
    float grazingRoughness = clamp(grazingRoughnessBoost, 0.0, 1.0) * distanceFactor *
                             (0.25 + 0.75 * grazingFactor * grazingFactor);
    return GE_OceanApplyVarianceToRoughness(baseRoughness,
                                            normalVariance + grazingRoughness * grazingRoughness,
                                            maxRoughness);
}

// Evaluates three advected gust envelope sheets in [0, 1]: broad, oblique, and squall.
vec3 GE_OceanGustSheets(vec2 worldXZ,
                        vec2 windDirection,
                        float timeSeconds,
                        float spatialFrequency,
                        float temporalSpeed)
{
    float dirLenSq = dot(windDirection, windDirection);
    vec2 unitWind = dirLenSq >= 1.0e-8 ? windDirection * inversesqrt(dirLenSq) : vec2(1.0, 0.0);
    vec2 crossWind = vec2(-unitWind.y, unitWind.x);

    float alongWind = dot(worldXZ, unitWind);
    float acrossWind = dot(worldXZ, crossWind);
    float safeFreq = max(spatialFrequency, 0.0);

    float obliqueProj = alongWind * 0.84804810 + acrossWind * 0.52991926;
    float squallProj = alongWind * 0.75470958 - acrossWind * 0.65605903;

    float phaseBroad = fract(alongWind * safeFreq - timeSeconds * temporalSpeed) * GE_OCEAN_TWO_PI;
    float phaseOblique = fract(obliqueProj * (safeFreq * 1.73) - timeSeconds * (temporalSpeed * 1.37)) *
                             GE_OCEAN_TWO_PI + 1.9;
    float phaseSquall = fract(squallProj * (safeFreq * 3.11) - timeSeconds * (temporalSpeed * 2.19)) *
                            GE_OCEAN_TWO_PI + 4.1;

    return clamp(vec3(0.5 + 0.5 * sin(phaseBroad),
                      0.5 + 0.5 * sin(phaseOblique),
                      0.5 + 0.5 * sin(phaseSquall)),
                 vec3(0.0),
                 vec3(1.0));
}

// Maps three gust sheet envelopes in [0, 1] onto [min(base, peak), max(base, peak)].
float GE_OceanGustMultiplier(vec3 sheetEnvelopes, float gustBaseGain, float gustPeakGain)
{
    float safeBase = max(gustBaseGain, 0.0);
    float safePeak = max(gustPeakGain, 0.0);
    float minGain = min(safeBase, safePeak);
    float maxGain = max(safeBase, safePeak);
    vec3 clamped = clamp(sheetEnvelopes, vec3(0.0), vec3(1.0));
    float blend = clamp(dot(clamped, vec3(0.52, 0.31, 0.17)), 0.0, 1.0);
    return mix(minGain, maxGain, blend);
}

// Scales detail normal slopes by the gust envelope while damping energy loss from mip filtering.
vec2 GE_OceanModulateDetailSlope(vec2 detailSlope, float gustMultiplier, float averageNormalLength)
{
    float retention = clamp(averageNormalLength, 0.0, 1.0);
    return detailSlope * (max(gustMultiplier, 0.0) * retention);
}

#endif // GE_OCEAN_SURFACE_DETAIL_GLSL
