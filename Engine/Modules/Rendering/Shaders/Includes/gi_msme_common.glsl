// Multi-Scale Mean Estimator (MSME) helper for temporal radiance caches.
// Tracks a fast short-term mean alongside prior local variance to react rapidly
// to persistent lighting changes while suppressing single-frame firefly spikes.
#ifndef GE_GI_MSME_COMMON_GLSL
#define GE_GI_MSME_COMMON_GLSL

float GE_MsmeUpdate(
    vec3 y,
    float baseAlpha,
    uint sampleCount,
    inout vec3 mean,
    inout vec3 shortMean,
    inout float variance,
    inout float inconsistency,
    inout float vbbr)
{
    if (sampleCount == 0u)
    {
        mean = y;
        shortMean = y;
        variance = 0.0;
        inconsistency = 0.0;
        vbbr = 0.0;
        return 0.0;
    }

    float clampedBase = clamp(baseAlpha, 0.01, 0.65);
    float shortAlpha = clamp(max(clampedBase * 3.0, 0.45), 0.20, 0.65);
    float prevStdDev = sqrt(max(variance, 0.0));
    float prevInconsistency = inconsistency;

    // Protect mean, shortMean, and variance against 1-frame fireflies when settled;
    // once inconsistency persists past one frame, allow full step convergence.
    vec3 blendedY = y;
    if (prevInconsistency < 0.35 && sampleCount >= 8u)
    {
        float maxStep = max(3.5 * prevStdDev, 0.25 * max(length(mean), 0.2));
        vec3 dMean = y - mean;
        float dLen = length(dMean);
        if (dLen > maxStep && dLen > 1e-5)
        {
            blendedY = mean + dMean * (maxStep / dLen);
        }
    }

    vec3 prevShortMean = shortMean;
    shortMean = mix(shortMean, blendedY, shortAlpha);

    float noiseFloor = max(prevStdDev, 0.04 * max(length(mean), 0.05));
    float zScore = length(shortMean - mean) / max(noiseFloor, 1e-4);
    float instantInc = clamp((zScore - 0.75) / 2.0, 0.0, 1.0);
    inconsistency = mix(inconsistency, instantInc, 0.50);
    vbbr = mix(vbbr, inconsistency, 0.50);

    vec3 deltaShort = blendedY - prevShortMean;
    variance = mix(variance, dot(deltaShort, deltaShort), 0.10);

    float effectiveAlpha = clamp(mix(clampedBase, 0.75, vbbr), clampedBase, 0.85);
    mean = mix(mean, blendedY, effectiveAlpha);
    return vbbr;
}

#endif // GE_GI_MSME_COMMON_GLSL
