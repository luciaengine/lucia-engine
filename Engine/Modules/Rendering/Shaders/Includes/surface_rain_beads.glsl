#ifndef GE_SURFACE_RAIN_BEADS_GLSL
#define GE_SURFACE_RAIN_BEADS_GLSL
#include "rain_impacts.glsl"

// Structured photoreal surface raindrop response:
// - steep spherical-cap normal slope for crisp clearcoat / sky glints
// - anti-aliased droplet coverage
// - outer contact meniscus shadow for visual depth against wet leaves/surfaces
// - internal refractive caustic crescent on the far side of the dome
struct GE_SurfaceBeadField
{
    vec2 normalSlope;
    float coverage;
    float contactShadow;
    float internalCaustic;
};

// Evaluate one spherical-cap bead layer with relative-frame footprint AA and organic wobble.
GE_SurfaceBeadField GE_EvalSurfaceBeadTier(vec2 p, float footprint, vec2 cellsPerMeter,
                                            float salt, float intensity, float dropSize,
                                            vec2 downDir2D, float tiltFactor,
                                            float minR, float maxR, float weight)
{
    GE_SurfaceBeadField tier;
    tier.normalSlope = vec2(0.0);
    tier.coverage = 0.0;
    tier.contactShadow = 0.0;
    tier.internalCaustic = 0.0;
    if (intensity <= 0.001)
        return tier;

    // Fade cleanly as cell footprint exceeds ~1 texel/cell so distant surfaces never sparkle.
    float fade = 1.0 - smoothstep(0.38, 1.15, footprint);
    if (fade <= 0.001)
        return tier;

    vec2 down = length(downDir2D) > 1e-4 ? normalize(downDir2D) : vec2(0.0, -1.0);
    vec2 perp = vec2(-down.y, down.x);
    float stretch = mix(1.0, 1.26, clamp(tiltFactor, 0.0, 1.0));

    vec2 cell = floor(p);
    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, y);
        float enabled = GE_RainActive(id + salt, 0.0, intensity);
        if (enabled <= 0.0)
            continue;

        float h0 = GE_RainHash(id + salt);
        float h1 = GE_RainHash(id + salt + 17.0);
        float h2 = GE_RainHash(id + salt + 31.0);
        vec2 center = 0.22 + 0.56 * vec2(h0, h1);
        float baseR = mix(minR, maxR, h2) * dropSize;
        float filteredR = max(baseR, footprint * 0.45);
        float conservation = clamp((baseR * baseR) / max(filteredR * filteredR, 1e-5), 0.0, 1.0);

        vec2 delta = p - id - center;
        // Project into (perp, down) frame for natural gravity elongation on sloped leaves/walls.
        vec2 local = vec2(dot(delta, perp), dot(delta, down) / stretch);
        float dRaw = length(local) / max(filteredR, 1e-4);
        if (dRaw >= 1.32)
            continue;

        // Subtle organic boundary irregularity so droplets look pooled rather than stamped circles.
        float ang = atan(local.y, local.x);
        float wobble = 1.0 + 0.065 * sin(2.0 * ang + h0 * 6.2831) + 0.035 * cos(3.0 * ang - h1 * 6.2831);
        float d = dRaw / wobble;
        if (d >= 1.24)
            continue;

        float aa = clamp(footprint / max(filteredR, 1e-4) * 0.85, 0.04, 0.35);
        float cov = (1.0 - smoothstep(1.0 - aa, 1.0 + aa, d)) * fade * conservation * weight;
        float r2 = min(d * d, 0.98);
        float domeZ = sqrt(max(1.0 - r2, 0.08));
        // Steep spherical-cap normal gradient in world surface coordinates.
        vec2 slopeLocal = (local / max(filteredR * wobble * domeZ, 1e-4));
        vec2 slope = (perp * slopeLocal.x + down * (slopeLocal.y / stretch)) * cov;

        // Outer contact shadow / dark meniscus ring right around d = 1.0.
        float rim = smoothstep(0.76, 0.98, d) * (1.0 - smoothstep(0.98, 1.22, d)) * fade * conservation * weight;
        // Focused internal refractive caustic crescent on the lower/far side of the dome.
        float focusBias = clamp(dot(local / max(filteredR, 1e-4), vec2(-0.35, 0.85)), 0.0, 1.0);
        float caustic = pow(focusBias, 2.0) * smoothstep(0.25, 0.85, d) * cov;

        tier.normalSlope += slope * 0.68;
        tier.coverage = max(tier.coverage, cov);
        tier.contactShadow = max(tier.contactShadow, rim);
        tier.internalCaustic = max(tier.internalCaustic, caustic);
    }
    return tier;
}

// Multi-tier spherical-cap droplets with contact meniscus depth and internal caustic focus.
// `relSurfaceCoord` MUST be derived from render-origin-relative coordinates (or local UV)
// so screen-space derivatives remain smooth far from world origin.
GE_SurfaceBeadField GE_SurfaceRainBeadsRich(vec2 surfaceCoord, vec2 relSurfaceCoord, vec2 downDir2D,
                                            float tiltFactor, float intensity, float dropSize)
{
    // Compute pixel footprint in uniform control flow for WGSL / Tint conformance.
    float fp1 = max(length(dFdx(relSurfaceCoord * 14.0)), length(dFdy(relSurfaceCoord * 14.0)));
    GE_SurfaceBeadField outField;
    outField.normalSlope = vec2(0.0);
    outField.coverage = 0.0;
    outField.contactShadow = 0.0;
    outField.internalCaustic = 0.0;
    if (intensity <= 0.001)
        return outField;

    // Tier 1: Hero pooled domes (~14 cells/m)
    vec2 p1 = surfaceCoord * 14.0;
    GE_SurfaceBeadField t1 = GE_EvalSurfaceBeadTier(p1, fp1, vec2(14.0), 19.0, intensity * 0.85, dropSize,
                                                    downDir2D, tiltFactor, 0.14, 0.27, 1.0);

    // Tier 2: Medium crisp beads (~31 cells/m)
    vec2 p2 = surfaceCoord * 31.0;
    float fp2 = fp1 * (31.0 / 14.0);
    GE_SurfaceBeadField t2 = GE_EvalSurfaceBeadTier(p2, fp2, vec2(31.0), 53.0, intensity, dropSize,
                                                    downDir2D, tiltFactor * 0.6, 0.11, 0.22, 0.85);

    // Tier 3: Fine micro-mist beads (~64 cells/m)
    vec2 p3 = surfaceCoord * 64.0;
    float fp3 = fp1 * (64.0 / 14.0);
    GE_SurfaceBeadField t3 = GE_EvalSurfaceBeadTier(p3, fp3, vec2(64.0), 107.0, clamp(intensity * 1.15, 0.0, 1.0), dropSize,
                                                    downDir2D, 0.0, 0.09, 0.18, 0.65);

    outField.normalSlope = t1.normalSlope + t2.normalSlope * 0.78 + t3.normalSlope * 0.55;
    outField.coverage = clamp(max(t1.coverage, max(t2.coverage, t3.coverage)), 0.0, 1.0);
    outField.contactShadow = clamp(max(t1.contactShadow, max(t2.contactShadow * 0.8, t3.contactShadow * 0.45)), 0.0, 1.0);
    outField.internalCaustic = clamp(max(t1.internalCaustic, max(t2.internalCaustic * 0.75, t3.internalCaustic * 0.4)), 0.0, 1.0);
    return outField;
}

// Legacy 3-component helper (upgraded to crisp spherical-cap meniscus; preserves call signature).
vec3 GE_SurfaceRainBeads(vec2 worldSurface, vec2 cellsPerMeter, float salt, float intensity, float dropSize)
{
    vec2 p = worldSurface * cellsPerMeter;
    float footprint = max(length(dFdx(p)), length(dFdy(p)));
    GE_SurfaceBeadField tier = GE_EvalSurfaceBeadTier(
        p, footprint, cellsPerMeter, salt, intensity, dropSize, vec2(0.0, -1.0), 0.2, 0.13, 0.24, 1.0);
    return vec3(tier.normalSlope, tier.coverage);
}
#endif
