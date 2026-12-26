#ifndef GE_SURFACE_RAIN_RIPPLES_GLSL
#define GE_SURFACE_RAIN_RIPPLES_GLSL
#include "rain_impacts.glsl"

// The same world cell, landing height, time and activation test as the
// primary rain streak. Material controls affect the wave after contact.
vec3 GE_SurfaceRainRipples(vec3 world, vec3 relative, vec3 toEye, float strength, float size,
                           float speed, vec4 fieldBounds)
{
    vec2 worldRel = relative.xz;
    float pixelWidth = max(length(dFdx(worldRel)), length(dFdy(worldRel)));
    float intensity = Light.uSecondaryCount.w;
    if (strength <= 0.0 || intensity <= 0.0 || pixelWidth > 0.45)
        return vec3(0.0);

    vec3 eye = world + toEye;
    vec2 eyeCell = floor(eye.xz / GE_RAIN_CELL_SIZE);
    vec2 cell = floor(world.xz / GE_RAIN_CELL_SIZE);
    vec3 result = vec3(0.0);
    // Each wave dies within one cell, so only these nine centers can reach us.
    for (int z = -1; z <= 1; ++z)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, z);
        if (any(greaterThan(abs(id - eyeCell), vec2(22.0))))
            continue;
        GE_RainImpact hit = GE_PrimaryRainImpact(id, Light.uTimeParams.x);
        if (any(lessThan(hit.center, fieldBounds.xy)) || any(greaterThanEqual(hit.center, fieldBounds.zw)))
            continue;
        float age = hit.secondsSinceImpact;
        float scale = clamp(size * GE_RainDiameterFactor(id, hit.cycle), 0.25, 2.6);
        float life = 0.52 * sqrt(scale);
        if (age >= life)
            continue;
        vec2 delta = world.xz - hit.center;
        float dist = length(delta);
        float radius = age * (0.32 + 0.08 * scale) * speed;
        float width = max(0.015 * scale, pixelWidth * 1.15);
        if (dist >= 0.55 || dist > radius + 3.0 * width || dist < radius - 5.0 * width)
            continue;

        float top;
        if (!GE_RainSurfaceHeight(hit.center, top) || abs(top - world.y) > 0.035 || top >= eye.y + 14.0)
            continue;
        vec3 landing = vec3(hit.center.x, top + 0.002, hit.center.y);
        float amount = GE_WaterWeather(landing, Light.uTimeParams.x).w;
        if (GE_RainActive(id, hit.cycle, intensity * amount) == 0.0)
            continue;

        float fade = strength * (1.0 - smoothstep(0.0, life, age)) *
                     (1.0 - smoothstep(0.40, 0.55, radius)) * min(1.0, 0.025 * scale / width);
        float q = (dist - radius) / width;
        float trailing = q + 2.1;
        float wave = -q * exp(-q * q) - 0.42 * trailing * exp(-trailing * trailing);
        result.xy += delta / max(dist, 0.001) * wave * fade * smoothstep(0.0, 0.022, age);
        result.z += exp(-q * q) * fade * (1.0 - smoothstep(0.0, 0.10, age));
    }
    return result;
}
#endif
