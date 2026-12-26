#ifndef GE_SNOW_SURFACE
#define GE_SNOW_SURFACE
#include "snow_relief.glsl"
#include "water_weather.glsl"

// Interlocking sixfold crystals grow from irregular seeds as the freeze front advances.
float GE_FrostFern(vec2 p)
{
    vec2 id = floor(p);
    vec2 delta = fract(p) - 0.5;
    float seed = GE_SnowHash(id);
    delta -= 0.25 * (vec2(seed, GE_SnowHash(id + 19.0)) - 0.5);
    float r = length(delta);
    float angle = atan(delta.y, delta.x + 0.00001) + seed * 4.0;
    float sector = abs(mod(angle + 0.523599, 1.047198) - 0.523599);
    vec2 ray = r * vec2(cos(sector), sin(sector));
    float offset = ray.x - 0.58 * ray.y;
    float branch = abs(fract(offset * (15.0 + seed * 9.0)) - 0.5);
    float extent = (1.0 - smoothstep(0.0, 0.44, ray.x)) * 0.15;
    float trunk = exp(-96.0 * ray.y);
    float frond = exp(-8.0 * branch) * (1.0 - smoothstep(extent, extent + 0.025, ray.y));
    return (trunk + frond) * (1.0 - smoothstep(0.21, 0.37, r));
}

float GE_SnowFrost(vec2 uv, float growth)
{
    vec2 p = min(fract(uv), 1.0 - fract(uv));
    float edge = min(p.x, p.y);
    float mist = GE_SnowNoise(uv * 9.0) * 0.55 + GE_SnowNoise(uv * 34.0) * 0.3
               + GE_SnowNoise(uv * 126.0) * 0.15;
    vec2 q = uv * 6.0 + 0.16 * mist;
    float crystal = GE_FrostFern(q) + 0.72 * GE_FrostFern(mat2(1.7,-1.2,1.2,1.7) * q + 0.4);
    float front = growth * 0.54 + 0.22 * (mist - 0.5) + 0.055 * crystal;
    float layer = 1.0 - smoothstep(front - 0.095, front + 0.025, edge);
    return smoothstep(0.0, 0.09, growth) * layer
         * clamp(0.19 + 0.68 * mist + 0.59 * crystal + 0.17 * GE_SnowNoise(uv * 430.0), 0.0, 1.0);
}

void GE_SnowSurface(inout SurfaceOutput o, vec3 world, vec2 uv, vec3 eye, float dist, out float sparkle)
{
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
    float exposure = 1.0;
    if (Light.uRainFootprint.z > Light.uRainFootprint.x)
        exposure = GE_SurfaceRainExposure(world + vec3(0.0,0.07,0.0), 0.16);
    float depth = cover.x * Light.uSnowOptics.w * GE_SnowDrift(world.xz);
    float impression = GE_SnowPrint(world);
    float compressed = clamp(-impression / max(depth,0.001), 0.0, 1.0);
    float amount = smoothstep(0.0, 0.027, max(0.0, depth + 0.86 * impression)) * facing * exposure;
    if (amount <= 0.0)
        return;

    float detail = 1.0 - smoothstep(4.0, 18.0, dist);
    vec2 grain = vec2(GE_SnowNoise(world.xz * 120.0), GE_SnowNoise(world.zx * 143.0)) - 0.5;
    vec2 tilt = grain * (0.16 * detail);
    if (Light.uSnowOptics.z > 0.0 && dist < 22.0)
    {
        tilt += vec2(impression - GE_SnowPrint(world + vec3(0.012,0.0,0.0)),
                     impression - GE_SnowPrint(world + vec3(0.0,0.0,0.012))) * 12.0;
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
    vec2 tile = floor(world.xz * 196.0);
    vec2 facet = vec2(GE_SnowHash(tile), GE_SnowHash(tile + 53.0)) - 0.5;
    vec3 crystal = normalize(n + vec3(facet.x * 1.6,0.0,facet.y * 1.6));
    float glint = pow(max(dot(crystal,h),0.0), 750.0) * max(0.0,dot(n,sun)) * detail;
    sparkle = glint * Light.uSnowOptics.y * amount * (1.0 - compressed) * 0.65;
}
#endif
