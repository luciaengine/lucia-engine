#ifndef GE_WATER_WEATHER_GLSL
#define GE_WATER_WEATHER_GLSL
#include "weather_wind_resolve.glsl"
#include "integer_hash.glsl"

bool GE_RainSurfaceHeight(vec2 position, out float surfaceHeight)
{
    surfaceHeight = 0.0;
    vec4 domain = GE_WEATHER_LIGHT.uRainFootprint;
    if (any(lessThan(position, domain.xy)) || any(greaterThanEqual(position, domain.zw)))
        return false;
    uint x = 0u, z = 0u;
    for (uint stride = 32u; stride > 0u; stride >>= 1u)
    {
        uint nextX = min(x + stride, 55u), nextZ = min(z + stride, 55u);
        if (GE_WEATHER_LIGHT.uRainColumns[nextX / 4u][nextX % 4u] <= position.x) x = nextX;
        if (GE_WEATHER_LIGHT.uRainRows[nextZ / 4u][nextZ % 4u] <= position.y) z = nextZ;
    }
    uint cell = z * 56u + x;
    uint packed = GE_WEATHER_LIGHT.uRainHeights[cell / 8u][(cell / 2u) % 4u];
    uint height = (packed >> (16u * (cell % 2u))) & 65535u;
    vec2 elevation = GE_WEATHER_LIGHT.uRainElevation.xy;
    if (height == 0u)
        return false;
    surfaceHeight = elevation.x + float(height - 1u) * elevation.y;
    return true;
}

bool GE_RainSheltered(vec3 world)
{
    float surfaceHeight;
    return GE_RainSurfaceHeight(world.xz, surfaceHeight) && surfaceHeight > world.y + 0.001;
}

float GE_WaterDropScale(float globalSize, float offset)
{
    return clamp(globalSize + offset, 0.25, 2.0);
}

// Sample at the surface/drop world position; the camera never selects the wind.
// xyz = wind velocity with gusts, w = local rain density multiplier.
vec4 GE_WaterWeather(vec3 world, float seconds, float exposure)
{
    GE_ResolvedWind wind = GE_ResolveWeatherWind(world, GE_DefaultWind());
    float phase = seconds * wind.frequency * 6.2831853 + dot(world, vec3(0.73, 0.19, 0.51)) / wind.gustScale;
    float gust = sin(phase) * 0.65 + sin(phase * 1.73 + 2.1) * 0.35;
    vec3 velocity = wind.velocity * max(0.0, 1.0 + min(wind.turbulence, 2.0) * gust * 0.45);
    return vec4(velocity * min(1.0, 25.0 / max(length(velocity), 0.001)), (exposure * wind.rainAmount) * mix(1.0, GE_WEATHER_LIGHT.uClimate.x, GE_WEATHER_LIGHT.uClimate.w));
}

vec4 GE_WaterWeather(vec3 world, float seconds)
{
    return GE_WaterWeather(world, seconds, float(!GE_RainSheltered(world)));
}

#ifndef GE_WATER_WEATHER_VERTEX
float GE_SurfaceRainTap(vec2 xz, float y, float spacing)
{
    float top;
    if (!GE_RainSurfaceHeight(xz, top))
        return 1.0;
    return smoothstep(-0.25 * spacing, 0.0, y - top + 0.001);
}

// Filter exposure on a world-space lattice so wet films feather across roof edges.
float GE_SurfaceRainExposure(vec3 world, float spacing)
{
    vec2 grid = world.xz / spacing;
    vec2 base = floor(grid) * spacing;
    vec2 f = smoothstep(vec2(0.0), vec2(1.0), fract(grid));
    float a = GE_SurfaceRainTap(vec2(base.x, base.y), world.y, spacing);
    float b = GE_SurfaceRainTap(vec2(base.x + spacing, base.y), world.y, spacing);
    float c = GE_SurfaceRainTap(vec2(base.x, base.y + spacing), world.y, spacing);
    float d = GE_SurfaceRainTap(vec2(base.x + spacing, base.y + spacing), world.y, spacing);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Travelling waves perturb only the water normal. Pixel filtering prevents
// distant, narrow water films from sparkling as the phase moves.
vec2 GE_WaterRippleNormal(vec2 surface, vec2 wind, float seconds, float wavelength)
{
    vec2 p = surface / max(wavelength, 0.025);
    vec2 direction = wind / max(length(wind), 0.001);
    vec2 drift = direction * smoothstep(0.0, 0.5, length(wind));
    vec2 a = vec2(1.73, 2.41) + drift * 2.0;
    vec2 b = vec2(-2.19, 1.37) + drift;
    vec2 phase = vec2(dot(p, a), dot(p, b)) + seconds * vec2(-2.4, 1.7);
    vec2 footprint = max(abs(dFdx(phase)), abs(dFdy(phase)));
    vec2 wave = sin(phase) * (1.0 - smoothstep(vec2(1.0), vec2(3.14), footprint));
    return (normalize(a) * wave.x + normalize(b) * wave.y * 0.65) *
           (1.0 + min(length(wind) * 0.12, 1.0));
}

// Integer-hashed smooth value noise for low-slope puddles and ground grain; avoids
// float fract(sin/mul) precision banding far from the world origin.
float GE_PuddleHash(ivec2 cell)
{
    return GE_HashUnit(GE_HashU32(uint(cell.x)) ^ (uint(cell.y) * 0x9E3779B9u));
}

float GE_PuddleNoise(vec2 p)
{
    vec2 cellF = floor(p);
    ivec2 cell = ivec2(cellF);
    vec2 f = p - cellF;
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(GE_PuddleHash(cell), GE_PuddleHash(cell + ivec2(1, 0)), f.x),
               mix(GE_PuddleHash(cell + ivec2(0, 1)), GE_PuddleHash(cell + ivec2(1, 1)), f.x), f.y);
}
#endif
#endif
