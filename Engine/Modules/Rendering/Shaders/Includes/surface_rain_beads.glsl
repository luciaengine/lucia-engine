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
GE_SurfaceBeadField GE_EvalSurfaceBeadTier(vec2 p, float footprint, bool pinned,
                                            float salt, float intensity, float dropSize,
                                            vec2 downDir2D, float tiltFactor,
                                            float minR, float maxR, float weight, float seconds)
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
    float tilt = clamp(tiltFactor, 0.0, 1.0);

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
        // Full-cell jitter allows clusters and empty patches across cell boundaries.
        vec2 center = pinned ? vec2(h0, h1) : 0.22 + 0.56 * vec2(h0, h1);
        float baseR = mix(minR, maxR, pinned ? h2 * h2 : h2) * dropSize;
        // Most beads cling to the substrate. Larger ones slowly collect water,
        // then slip a short distance and disperse before the next cycle.
        if (pinned && seconds >= 0.0 && tilt > 0.0 && h2 > 0.50)
        {
            float age = fract(seconds * mix(0.055, 0.17, h1) + fract(7.7 * h0 + 3.2 * h2));
            float release = smoothstep(0.85, 1.0, age);
            float growth = smoothstep(0.0, 0.46, age) * (1.0 - release);
            baseR *= sqrt(growth);
            if (baseR < 0.0001)
                continue;
            center += down * (tilt * (0.055 * growth + 0.51 * release * release));
        }
        float filteredR = max(baseR, footprint * 0.45);
        float conservation = clamp((baseR * baseR) / max(filteredR * filteredR, 1e-5), 0.0, 1.0);

        vec2 delta = p - id - center;
        // Small drops stay round. Gravity gathers water at the bottom of larger
        // pinned drops, leaving a narrower, slightly skewed neck above.
        float sag = pinned ? tilt * smoothstep(0.25, 1.0, h2 * h2) : 0.0;
        float stretch = pinned ? 1.0 + sag * (0.25 + 0.56 * h1) : 1.0 + 0.26 * tilt;
        vec2 local = vec2(dot(delta, perp), dot(delta, down) / stretch);
        float taper = 1.0 + sag * 0.30 * clamp(local.y / filteredR, -1.0, 1.0);
        local.x = (local.x + sag * (h0 - 0.5) * 0.5 * local.y) / taper;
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
        vec2 slope = (perp * (slopeLocal.x / taper) + down * (slopeLocal.y / stretch)) * cov;

        // Outer contact shadow / dark meniscus ring right around d = 1.0.
        float rim = smoothstep(0.76, 0.98, d) * (1.0 - smoothstep(0.98, 1.22, d)) * fade * conservation * weight;
        // Focused internal refractive caustic crescent on the lower/far side of the dome.
        float focusBias = clamp(dot(local / max(filteredR, 1e-4), vec2(-0.35, 0.85)), 0.0, 1.0);
        float caustic = pow(focusBias, 2.0) * smoothstep(0.25, 0.85, d) * cov;

        tier.normalSlope += slope * 0.68;
        tier.coverage = max(tier.coverage, cov);
        // A uniform dark outline makes a bead read as a hole in the surface.
        if (pinned)
            rim *= 0.12 + 0.52 * smoothstep(-0.65, 0.95, local.y / filteredR);
        tier.contactShadow = max(tier.contactShadow, rim);
        tier.internalCaustic = max(tier.internalCaustic, caustic);
    }
    return tier;
}

// Multi-tier spherical-cap droplets with contact meniscus depth and internal caustic focus.
// `relSurfaceCoord` MUST be derived from render-origin-relative coordinates (or local UV)
// so screen-space derivatives remain smooth far from world origin.
GE_SurfaceBeadField GE_SurfaceRainBeadsRich(vec2 surfaceCoord, vec2 relSurfaceCoord, vec2 downDir2D,
                                            float tiltFactor, float intensity, float dropSize, float seconds)
{
    // Compute pixel footprint in uniform control flow for WGSL / Tint conformance.
    float pixel = max(length(dFdx(relSurfaceCoord)), length(dFdy(relSurfaceCoord)));
    GE_SurfaceBeadField outField;
    outField.normalSlope = vec2(0.0);
    outField.coverage = 0.0;
    outField.contactShadow = 0.0;
    outField.internalCaustic = 0.0;
    if (intensity <= 0.001)
        return outField;

    // Radii are in cell units. At unit scale the three diameter ranges are
    // 1.6–6 mm, 0.6–2.6 mm and 0.25–1.2 mm. Favor small drops in each band.
    float scale = clamp(dropSize, 0.35, 1.55);
    GE_SurfaceBeadField t1 = GE_EvalSurfaceBeadTier(surfaceCoord * 53.0, pixel * 53.0, true,
        19.0, intensity * 0.39, scale, downDir2D, tiltFactor, 0.0424, 0.159, 1.0, seconds);
    GE_SurfaceBeadField t2 = GE_EvalSurfaceBeadTier(surfaceCoord * 127.0, pixel * 127.0, true,
        53.0, intensity * 0.68, scale, downDir2D, tiltFactor * 0.32, 0.0381, 0.1651, 0.85, seconds);
    GE_SurfaceBeadField t3 = GE_EvalSurfaceBeadTier(surfaceCoord * 269.0, pixel * 269.0, true,
        107.0, intensity * 0.87, scale, downDir2D, 0.0, 0.033625, 0.1614, 0.65, seconds);

    outField.normalSlope = t1.normalSlope + t2.normalSlope * 0.78 + t3.normalSlope * 0.55;
    outField.coverage = clamp(max(t1.coverage, max(t2.coverage, t3.coverage)), 0.0, 1.0);
    outField.contactShadow = clamp(max(t1.contactShadow, max(t2.contactShadow * 0.8, t3.contactShadow * 0.45)), 0.0, 1.0);
    outField.internalCaustic = clamp(max(t1.internalCaustic, max(t2.internalCaustic * 0.75, t3.internalCaustic * 0.4)), 0.0, 1.0);
    return outField;
}

// Surfaces without a runoff clock retain the static bead pattern.
GE_SurfaceBeadField GE_SurfaceRainBeadsRich(vec2 surfaceCoord, vec2 relSurfaceCoord, vec2 downDir2D,
                                            float tiltFactor, float intensity, float dropSize)
{
    return GE_SurfaceRainBeadsRich(surfaceCoord, relSurfaceCoord, downDir2D,
                                  tiltFactor, intensity, dropSize, -1.0);
}

// Legacy 3-component helper (upgraded to crisp spherical-cap meniscus; preserves call signature).
vec3 GE_SurfaceRainBeads(vec2 worldSurface, vec2 cellsPerMeter, float salt, float intensity, float dropSize)
{
    vec2 p = worldSurface * cellsPerMeter;
    float footprint = max(length(dFdx(p)), length(dFdy(p)));
    GE_SurfaceBeadField tier = GE_EvalSurfaceBeadTier(
        p, footprint, false, salt, intensity, dropSize, vec2(0.0, -1.0), 0.2, 0.13, 0.24, 1.0, 0.0);
    return vec3(tier.normalSlope, tier.coverage);
}
#endif
