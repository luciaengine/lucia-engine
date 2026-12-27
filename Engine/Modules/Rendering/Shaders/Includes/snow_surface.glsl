#ifndef GE_SNOW_SURFACE
#define GE_SNOW_SURFACE
#include "snow_relief.glsl"
#include "snow_crystal.glsl"
#include "water_weather.glsl"

// Each seed grows a curved blade with paired ribs and finer needles.
// Jitter seeds across cell boundaries and vary their size independently.
float GE_FrostFern(vec2 p)
{
    vec2 cell = floor(p);
    float fern = 0.0;
    for (int j = 0; j < 2; ++j)
    for (int i = 0; i < 2; ++i)
    {
        vec2 id = cell + vec2(i, j);
        vec2 seed = vec2(GE_SnowHash(id), GE_SnowHash(id + 19.0));
        vec2 d = p - id - (seed - 0.5) * 0.54;
        float radius = 0.14 + 0.53 * GE_SnowHash(id + 37.0);
        if (dot(d,d) >= radius * radius)
            continue;

        float angle = seed.x * 6.2831853;
        vec2 axis = vec2(cos(angle), sin(angle));
        vec2 q = vec2(dot(d, axis), dot(d, vec2(-axis.y, axis.x))) / radius;
        float t = q.x * 0.5 + 0.5;
        float bend = (seed.y - 0.5) * 0.87;
        float side = q.y - bend * (q.x * q.x - 0.33);
        float width = (0.25 + 0.23 * seed.x) * (1.0 - q.x * q.x);
        float y = abs(side);
        float along = q.x - y * (0.55 + t * 0.94) - 0.33 * y * y;
        float rib = along * (9.0 + 8.0 * seed.y) + 0.37 * sign(side);
        float lengthScale = 0.56 + 0.55 * GE_SnowHash(id + vec2(floor(rib + 0.5), 71.0));
        float fray = abs(fract(rib + 0.5) - 0.5);
        float quill = exp(-y * 55.0);
        float needles = exp(-7.0 * abs(fract(y * 33.0 - fray * 1.6) - 0.5));
        float ribs = exp(-8.0 * fray) + 0.44 * needles;
        float tip = width * lengthScale;
        float taper = 1.0 - smoothstep(tip * 0.55, tip + 0.015, y);
        float shape = (1.0 - smoothstep(0.73, 1.0, length(q))) * smoothstep(0.0, 0.15, t);
        fern = max(fern, shape * (quill + ribs * taper));
    }
    return fern;
}

float GE_SnowFrost(vec2 uv, float growth)
{
    vec2 p = min(fract(uv), 1.0 - fract(uv));
    float edge = min(p.x, p.y);
    vec2 warp = vec2(GE_SnowNoise(uv * 5.3), GE_SnowNoise(uv * 6.1 + 29.0));
    float mist = warp.x * 0.48 + GE_SnowNoise(uv * 24.0) * 0.32 + GE_SnowNoise(uv * 105.0) * 0.2;
    vec2 q = mat2(2.9, 1.4, -1.05, 2.18) * uv + 0.19 * warp + 5.8;
    float crystal = GE_FrostFern(q) + 0.74 * GE_FrostFern(mat2(1.7,-1.2,1.2,1.7) * q + 0.4);
    // Sparse independent nuclei leave pockets of clear glass between clusters.
    vec2 lattice = mat2(8.7, 3.5, -2.6, 6.5) * uv + 0.28 * warp;
    vec2 cell = floor(lattice);
    float seed = GE_SnowHash(cell + 48.0);
    vec2 jitter = vec2(GE_SnowHash(cell), GE_SnowHash(cell + 17.0)) - 0.5;
    float radius = 0.09 + 0.32 * seed * seed;
    vec2 offset = (fract(lattice) - 0.5 - jitter * (0.96 - radius * 2.0)) / radius;
    float star = GE_SnowCrystal(offset, seed * 5.0, seed, 0.038);
    crystal += star * smoothstep(0.23, 0.57, mist);
    float front = growth * 0.53 + 0.29 * (mist - 0.5) + 0.075 * crystal;
    float layer = 1.0 - smoothstep(front - 0.10, front + 0.025, edge);
    float grain = GE_SnowNoise(uv * 430.0);
    return smoothstep(0.0, 0.09, growth) * layer
         * clamp(0.13 + 0.67 * mist + 0.94 * crystal + 0.2 * grain, 0.0, 1.0);
}

void GE_SnowSurface(inout SurfaceOutput o, vec3 world, vec2 uv, vec3 eye, float dist, out float sparkle)
{
    // Measure the projected crystal grid before neighboring fragments can return.
    vec2 grid = world.xz * 196.0;
    vec2 dx = dFdx(grid);
    vec2 dy = dFdy(grid);
    sparkle = 0.0;
    vec4 cover = Light.uSnowCover;
    if (o.transmissionWeight > 0.05)
    {
        if (cover.z > 0.0)
        {
            float frost = GE_SnowFrost(uv, cover.z) * o.transmissionWeight;
            o.transmissionBlur = max(o.transmissionBlur, frost * 9.0);
            o.transmissionWeight *= 1.0 - 0.76 * frost;
            o.baseColor = mix(o.baseColor, vec3(0.67,0.82,0.92), frost);
            o.roughness = mix(o.roughness, 0.73, frost);
            o.opacity = mix(o.opacity, 1.0, frost);
        }
        return;
    }
    if (cover.x <= 0.0)
        return;

    float facing = smoothstep(0.26, 0.81, o.normalWS.y);
#ifdef GE_SURFACE_ALPHA_TO_COVERAGE
    facing = max(facing, 0.62);
#endif
#ifdef GE_SNOW_FOLIAGE
    facing *= smoothstep(0.47, 0.91, GE_SnowNoise(world.xz * 4.3 + world.y)) * 0.52;
#endif
    float exposure = 1.0;
    if (Light.uRainFootprint.z > Light.uRainFootprint.x)
        exposure = GE_SurfaceRainExposure(world + vec3(0.0,0.07,0.0), 0.16);
    float depth = cover.x * Light.uSnowOptics.w * GE_SnowDrift(world.xz);
    float impression = Light.uSnowOptics.w * GE_SnowPrint(world);
    float compressed = clamp(-impression / max(depth,0.001), 0.0, 1.0);
    float amount = smoothstep(0.0, 0.027, max(0.0, depth + 0.86 * impression)) * facing * exposure;
    if (amount <= 0.0)
        return;

    float detail = 1.0 - smoothstep(4.0, 18.0, dist);
    vec2 grain = vec2(GE_SnowNoise(world.xz * 120.0), GE_SnowNoise(world.zx * 143.0)) - 0.5;
    vec2 tilt = grain * (0.16 * detail);
    if (Light.uSnowOptics.z > 0.0 && dist < 22.0)
    {
        tilt += vec2(impression - Light.uSnowOptics.w * GE_SnowPrint(world + vec3(0.012,0.0,0.0)),
                     impression - Light.uSnowOptics.w * GE_SnowPrint(world + vec3(0.0,0.0,0.012))) * 12.0;
    }
    vec3 n = normalize(o.normalWS + vec3(tilt.x, 0.0, tilt.y));
    vec3 powder = mix(vec3(0.83,0.89,0.96), vec3(0.39,0.52,0.65), compressed);
    o.baseColor = mix(o.baseColor, powder * (0.94 + 0.06 * GE_SnowNoise(world.xz * 2.4)), amount);
    o.normalWS = normalize(mix(o.normalWS, n, amount));
    o.metallic *= 1.0 - amount;
    o.roughness = mix(o.roughness, mix(0.78, 0.38, compressed), amount);
    // A sparse crystal normal reflects the key light only near its half-vector.
    vec3 sun = -Light.uLightDirWorld.xyz;
    vec3 h = eye + sun;
    h *= inversesqrt(max(dot(h,h), 0.00001));
    if (Light.uSnowOptics.y <= 0.0 || detail <= 0.0)
        return;
    vec2 tile = floor(grid);
    vec2 facet = vec2(GE_SnowHash(tile), GE_SnowHash(tile + 53.0)) - 0.5;
    vec3 crystal = normalize(n + vec3(facet.x * 1.6,0.0,facet.y * 1.6));
    float glint = pow(max(dot(crystal,h),0.0), 750.0) * max(0.0,dot(n,sun)) * detail;
    // Keep the soft edge inside its cell. When the cell is smaller than a
    // pixel on both axes, retain the original distant sparkle.
    vec2 center = 0.5 + 0.22 * (vec2(GE_SnowHash(tile + 17.0), GE_SnowHash(tile + 91.0)) - 0.5);
    float footprint = abs(dx.x * dy.y - dx.y * dy.x) / max(max(length(dx), length(dy)), 0.00001);
    float radius = length(fract(grid) - center);
    float edge = min(0.19, 0.11 + 0.5 * footprint);
    float spot = 1.0 - smoothstep(0.20 - edge, 0.20 + edge, radius);
    glint *= mix(spot, 1.0, smoothstep(0.25, 1.0, footprint));
    sparkle = glint * Light.uSnowOptics.y * amount * (1.0 - compressed) * 0.65;
}
#endif
