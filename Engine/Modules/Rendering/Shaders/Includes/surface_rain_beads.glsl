#ifndef GE_SURFACE_RAIN_BEADS_GLSL
#define GE_SURFACE_RAIN_BEADS_GLSL
#include "rain_impacts.glsl"
// Return the lens slope and wet footprint; stationary droplets do not slide.
vec3 GE_SurfaceRainBeads(vec2 worldSurface, vec2 cellsPerMeter, float salt, float intensity, float dropSize)
{
    vec2 p = worldSurface * cellsPerMeter;
    float footprint = max(length(dFdx(p)), length(dFdy(p)));
    vec3 result = vec3(0.0);
    // Enlarging a bead must not clip it at its original cell boundary.
    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = floor(p) + vec2(x, y);
        vec2 center = 0.24 + 0.52 * vec2(GE_RainHash(id + salt), GE_RainHash(id + salt + 17.0));
        float enabled = GE_RainActive(id + salt, 0.0, intensity);
        float radius = mix(0.13, 0.23, GE_RainHash(id + salt + 31.0)) * dropSize;
        float filteredRadius = max(radius, footprint * 0.6);
        float visibility = pow(radius / filteredRadius, 2.0) *
                           (1.0 - smoothstep(0.55, 1.5, footprint));
        vec2 shape = (p - id - center) / (filteredRadius * vec2(0.85, 1.15));
        float r2 = dot(shape, shape);
        if (r2 >= 1.45 || enabled == 0.0) continue;
        float bead = exp(-r2 * 1.8) * (1.0 - smoothstep(1.0, 1.45, r2)) * enabled * visibility;
        result += vec3(shape * bead, bead);
    }
    return result;
}
#endif
