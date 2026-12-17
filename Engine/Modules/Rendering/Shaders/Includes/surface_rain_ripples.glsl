#ifndef GE_SURFACE_RAIN_RIPPLES_GLSL
#define GE_SURFACE_RAIN_RIPPLES_GLSL
#include "rain_impacts.glsl"

// Clean-room multi-ring concentric raindrop impact ripples for upward-facing wet surfaces.
// `relXZ` MUST be render-origin-relative so derivative footprint filtering stays smooth
// at arbitrary distance from the world origin.
vec2 GE_EvalRippleLayer(vec2 worldXZ, float footprint, float seconds, float rainIntensity,
                        float cellsPerMeter, float salt, float speedScale)
{
    vec2 p = worldXZ * cellsPerMeter;
    float aaFade = 1.0 - smoothstep(0.32, 0.95, footprint);
    if (aaFade <= 0.001)
        return vec2(0.0);

    vec2 cell = floor(p);
    vec2 slope = vec2(0.0);
    for (int z = -1; z <= 1; ++z)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, z);
        GE_RainImpact imp = GE_SampleRainImpact(id + salt, seconds, speedScale);
        float enabled = GE_RainActive(id + salt, imp.cycle, rainIntensity);
        if (enabled <= 0.0)
            continue;

        vec2 center = 0.2 + 0.6 * vec2(GE_RainHash(id + imp.cycle + salt + 3.1),
                                       GE_RainHash(id + imp.cycle + salt + 11.7));
        vec2 delta = p - id - center;
        float dist = length(delta);
        float age = imp.phase;

        // Expanding multi-crest harmonic ring train inside a damped wave packet.
        float waveRadius = age * 0.56;
        float packetWidth = mix(0.06, 0.14, age);
        float distFromFront = dist - waveRadius;
        if (abs(distFromFront) > packetWidth * 2.6 || dist < 1e-4)
            continue;

        float envelope = exp(-(distFromFront * distFromFront) / max(packetWidth * packetWidth, 1e-4));
        float life = smoothstep(0.0, 0.07, age) * (1.0 - smoothstep(0.42, 1.0, age));
        // Band-limit high spatial frequencies against pixel footprint to prevent shimmering.
        float freq = 34.0 * (1.0 - smoothstep(0.18, 0.70, footprint) * 0.55);
        float harmonic = sin(distFromFront * freq);
        slope += (delta / dist) * (harmonic * envelope * life * aaFade * enabled);
    }
    return slope;
}

vec2 GE_SurfaceRainRipples(vec2 worldXZ, vec2 relXZ, float seconds, float rainIntensity, float cellsPerMeter)
{
    float cpm = clamp(cellsPerMeter, 1.5, 24.0);
    // Compute derivatives in uniform control flow for WGSL / Tint conformance.
    vec2 relP = relXZ * cpm;
    float footprint0 = max(length(dFdx(relP)), length(dFdy(relP)));
    if (rainIntensity <= 0.001)
        return vec2(0.0);
    vec2 r0 = GE_EvalRippleLayer(worldXZ, footprint0, seconds, rainIntensity, cpm, 17.0, 1.15);
    vec2 r1 = GE_EvalRippleLayer(worldXZ, footprint0 * 1.47, seconds, rainIntensity * 0.85, cpm * 1.47, 79.0, 1.45);
    return r0 + r1 * 0.75;
}
#endif
