#ifndef GE_SNOW_SURFACE
#define GE_SNOW_SURFACE
// Triplanar crust grain with distance retention, multi-bounce azure hollow occlusion,
// chromatic subsurface scatter, forward-scatter sun phase, 5-facet prismatic glints,
// and wind-driven spindrift ribbons adapted from dxu/wobble-fx (snow/docs/snow/{ground,light,
// sparkle,stream}.mjs and snow/docs/world/look.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.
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

// Wind-driven blowing snow ribbons over exposed ground (0..1).
float GE_SnowSpindriftRibbon(vec2 p, vec2 windDir, float travel)
{
    vec2 q = GE_SnowWindward(p, windDir);
    float gone = travel * 1.5;
    float bend = 0.55 * GE_SnowWave(vec2((q.x - gone) * 0.22, q.y * 0.3))
               + 0.34 * GE_SnowWave(vec2((q.x - gone * 0.9) * 0.55, q.y * 0.5 + 30.0))
               + 0.15 * GE_SnowWave(vec2((q.x - gone * 1.1) * 1.3, q.y * 0.9 + 9.0));
    float lanes = GE_SnowWave(vec2((q.x - gone) * 0.15, (q.y + bend) * 2.1))
                + 0.55 * GE_SnowWave(vec2((q.x - gone * 1.15) * 0.42, (q.y + bend) * 5.6 + 20.0));
    return smoothstep(0.0, 0.66, lanes);
}

// Procedural clumps and fine crystal tilt/pit estimate with distance retention.
vec3 GE_SnowCrust(vec2 p, float rough, float keep)
{
    const mat2 turn = mat2(0.8, 0.6, -0.6, 0.8);
    vec2 pLumpA = p * 2.4;
    vec2 pLumpB = (turn * p) * 5.9;
    float epsLump = 0.06;
    float baseLump = GE_SnowWave(pLumpA) * (0.085 + 0.42 * rough)
                   + GE_SnowWave(pLumpB) * (0.05 + 0.28 * rough);
    vec2 lumpSlope = vec2(
        GE_SnowWave(pLumpA + vec2(epsLump, 0.0)) * (0.085 + 0.42 * rough)
            + GE_SnowWave(pLumpB + vec2(epsLump, 0.0)) * (0.05 + 0.28 * rough),
        GE_SnowWave(pLumpA + vec2(0.0, epsLump)) * (0.085 + 0.42 * rough)
            + GE_SnowWave(pLumpB + vec2(0.0, epsLump)) * (0.05 + 0.28 * rough)
    ) - baseLump;

    vec2 pIce = p * 18.0;
    vec2 pMore = (turn * p) * 7.2;
    float epsIce = 0.18;
    float hIce = GE_SnowLayered(pIce, 2);
    float hMore = GE_SnowWave(pMore);
    vec2 iceSlope = vec2(GE_SnowLayered(pIce + vec2(epsIce, 0.0), 2), GE_SnowLayered(pIce + vec2(0.0, epsIce), 2)) - hIce;
    vec2 moreSlope = vec2(GE_SnowWave(pMore + vec2(epsIce, 0.0)), GE_SnowWave(pMore + vec2(0.0, epsIce))) - hMore;
    vec2 tilt = lumpSlope * 1.4 - iceSlope * (0.46 * keep) - moreSlope * ((0.10 + 0.30 * rough) * keep);
    float pits = clamp(0.5 + 0.5 * mix(hIce, hMore, 0.15 + 0.30 * rough), 0.0, 1.0);
    return vec3(tilt, pits);
}

void GE_SnowSurface(inout SurfaceOutput o, vec3 world, vec2 uv, vec3 eye, float dist, out vec3 sparkle)
{
    // Measure projected footprints before any fragment can return so derivatives stay uniform.
    vec2 grid = world.xz * 196.0;
    vec2 dx = dFdx(grid);
    vec2 dy = dFdy(grid);
    vec3 worldDx = dFdx(world);
    vec3 worldDy = dFdy(world);
    sparkle = vec3(0.0);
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
    float weight = Light.uSnowOptics.w;
    float depth = cover.x * weight * GE_SnowDrift(world.xz);
    vec3 rawPrint = GE_SnowPrintEx(world);
    float impression = weight * rawPrint.x;
    float compaction = clamp(rawPrint.y * weight, 0.0, 1.0);
    float looseRim = clamp(rawPrint.z * weight, 0.0, 1.0);
    float compressed = max(compaction, clamp(-impression / max(depth, 0.001), 0.0, 1.0));
    float thickness = max(0.0, depth + 0.86 * impression);
    float amount = smoothstep(0.0, 0.027, thickness) * facing * exposure;
    if (amount <= 0.0)
        return;

    // Triplanar crust grain with distance retention so far snow stays subtly granular.
    float shrunk = max(length(worldDx.xz), length(worldDy.xz)) / 0.30 * 1024.0;
    float keep = clamp(sqrt(max(shrunk, 0.0)), 1.0, 2.6);
    float detail = 1.0 - smoothstep(6.0, 24.0, dist);
    vec3 sides = pow(abs(o.normalWS), vec3(5.0)) * vec3(1.0, 1.6, 1.0);
    sides /= max(sides.x + sides.y + sides.z, 1e-5);
    float roughGrain = clamp(looseRim * 0.9 + (1.0 - compressed) * 0.25, 0.0, 1.0);
    vec3 tip = vec3(0.0);
    float rawPits = 0.0;
    if (sides.y > 0.03)
    {
        vec3 c = GE_SnowCrust(world.xz, roughGrain, keep);
        tip += sides.y * vec3(c.x, 0.0, c.y);
        rawPits += sides.y * c.z;
    }
    if (sides.x > 0.03)
    {
        vec3 c = GE_SnowCrust(world.zy, roughGrain, keep);
        tip += sides.x * vec3(0.0, c.y, c.x);
        rawPits += sides.x * c.z;
    }
    if (sides.z > 0.03)
    {
        vec3 c = GE_SnowCrust(world.xy, roughGrain, keep);
        tip += sides.z * vec3(c.x, c.y, 0.0);
        rawPits += sides.z * c.z;
    }
    float patchy = 0.62 + 0.55 * smoothstep(-0.5, 0.6, GE_SnowLayered(world.xz * 0.9 + 11.0, 2));
    float close = smoothstep(0.95, 0.35, dist);
    float pits = mix(1.0, mix(0.50 + 0.84 * rawPits, 0.40 + 1.02 * rawPits, close), 0.85 * patchy * (1.0 - 0.65 * compressed));
    vec3 printTilt = vec3(0.0);
    bool hasTrackSource = Light.uSnowOptics.z > 0.0;
#ifdef GE_SNOW_FIELD_SAMPLE
    hasTrackSource = hasTrackSource || (SnowField.uMeta.x >= 1.0 && SnowField.uTrackDomain.z > 0.0);
#endif
    if (hasTrackSource && dist < 22.0)
    {
        float eps = 0.035;
        float hx = impression - weight * GE_SnowPrintEx(world + vec3(eps, 0.0, 0.0)).x;
        float hz = impression - weight * GE_SnowPrintEx(world + vec3(0.0, 0.0, eps)).x;
        printTilt = vec3(hx, 0.0, hz) * (0.144 / eps);
    }
    vec3 n = normalize(o.normalWS - tip * (0.28 * patchy * (1.0 + 0.35 * close) * (0.35 + 0.65 * detail)) + printTilt);

    // Multi-bounce azure hollow occlusion: red attenuates fastest between snow walls.
    float snowAo = clamp(mix(o.ao, o.ao * (1.0 - 0.45 * compressed) * mix(1.0, pits, 0.35), amount), 0.08, 1.0);
    vec3 azureOpen = snowAo / (1.0 - vec3(0.68, 0.80, 0.91) * (1.0 - snowAo));
    vec3 azureTint = mix(vec3(1.0), azureOpen / max(snowAo, 0.08), 0.72 * amount);
    vec3 freshAlbedo = vec3(0.91, 0.94, 0.97) * (0.94 + 0.06 * (0.5 + 0.5 * GE_SnowWave(world.xz * 2.4)));
    vec3 packedAlbedo = vec3(0.39, 0.52, 0.65);
    vec3 powder = mix(freshAlbedo, packedAlbedo, compressed) * clamp(pits, 0.55, 1.25) * azureTint;

    o.baseColor = mix(o.baseColor, powder, amount);
    o.normalWS = normalize(mix(o.normalWS, n, amount));
    o.ao = snowAo;
    o.metallic *= 1.0 - amount;
    o.roughness = mix(o.roughness, mix(0.78, 0.38, compressed), amount);

    // Chromatic subsurface blue-cyan scatter: red drops first through centimeters of snow.
    vec3 sssAtten = exp(-thickness * vec3(9.0, 4.0, 0.0));
    o.subsurfaceColor = mix(o.subsurfaceColor, vec3(0.91, 0.94, 0.97) * sssAtten, amount);
    o.thickness = mix(o.thickness, max(0.0028, thickness), amount);

    vec3 sun = dot(Light.uLightDirWorld.xyz, Light.uLightDirWorld.xyz) > 1e-6
             ? -normalize(Light.uLightDirWorld.xyz)
             : vec3(0.0, 1.0, 0.0);
    float ndotl = dot(n, sun);
    float towardSun = max(0.0, dot(-eye, sun));
    // Snow scatters light forward toward the viewer when looking into the sun.
    float forwardPhase = 0.90 + 1.25 * pow(towardSun, 4.0);
    vec3 forwardLift = vec3(0.91, 0.94, 0.97) * ((forwardPhase - 1.0) * 0.14 * max(0.0, ndotl));
    vec3 sssRim = vec3(0.60, 0.78, 1.38) * sssAtten * (0.045 * smoothstep(0.35, -0.35, ndotl) * (0.25 + 0.75 * pow(towardSun, 3.0)));
    sparkle += (forwardLift + sssRim) * amount * (1.0 - 0.5 * compressed);

    // Wind-driven spindrift veil across exposed snow.
    GE_ResolvedWind snowWind = GE_ResolveWeatherWind(world, GE_DefaultWind());
    float windSpeed = length(snowWind.velocity.xz);
    if (windSpeed > 0.5)
    {
        float travel = Light.uTimeParams.x * min(windSpeed, 12.0) * 0.35;
        float veil = GE_SnowSpindriftRibbon(world.xz, snowWind.velocity.xz, travel)
                   * smoothstep(0.5, 3.0, windSpeed)
                   * min(1.0, 0.11 / (max(0.0, eye.y) + 0.06)) * 0.36 * amount;
        float veilBlend = min(0.65, veil);
        vec3 blownColor = vec3(0.91, 0.94, 0.97) * (0.95 + 0.30 * pow(towardSun, 5.0));
        o.baseColor = mix(o.baseColor, blownColor, veilBlend);
        o.roughness = mix(o.roughness, 0.92, veilBlend);
        sparkle += vec3(0.09 + 0.30 * pow(towardSun, 5.0)) * veilBlend * 0.30;
    }

    // 5-facet prismatic ice-crystal glints aligned to the key-light half-vector.
    if (Light.uSnowOptics.y <= 0.0 || detail <= 0.0)
        return;
    vec3 h = eye + sun;
    h *= inversesqrt(max(dot(h, h), 0.00001));
    ivec2 tile = ivec2(floor(grid));
    uint seed = GE_SnowCellSeed(tile);
    float lined = 0.0;
    for (int f = 0; f < 5; ++f)
    {
        float around = 6.2831853 * GE_SnowRand(seed);
        float upward = GE_SnowRand(seed) * 2.0 - 1.0;
        vec2 side = sqrt(max(0.0, 1.0 - upward * upward)) * vec2(cos(around), sin(around));
        vec3 facetN = normalize(n * 1.35 + vec3(side.x, upward, side.y));
        lined = max(lined, dot(facetN, h));
    }
    const float kExact = 0.985;
    float flash = smoothstep(kExact, 1.0, lined);
    if (flash <= 0.0)
        return;
    float luck = GE_SnowRand(seed);
    float strength = 0.04 + 0.12 * luck + 0.9 * pow(luck, 6.0) + 3.5 * pow(luck, 18.0);
    vec2 center = 0.5 + 0.22 * (vec2(GE_SnowRand(seed), GE_SnowRand(seed)) - 0.5);
    float footprint = abs(dx.x * dy.y - dx.y * dy.x) / max(max(length(dx), length(dy)), 0.00001);
    float radius = length(fract(grid) - center);
    float edge = min(0.19, 0.11 + 0.5 * footprint);
    float spot = 1.0 - smoothstep(0.20 - edge, 0.20 + edge, radius);
    flash *= mix(spot, 1.0, smoothstep(0.25, 1.0, footprint));
    vec3 glintColor = vec3(0.215, 0.275, 0.36) * 4.2;
    if (GE_SnowRand(seed) < 0.28)
        glintColor *= mix(vec3(1.0), 2.1 * GE_SnowRainbow(fract(GE_SnowRand(seed) + (1.0 - lined) / (1.0 - kExact))), 0.62);
    sparkle += glintColor * strength * flash * max(0.0, ndotl) * detail
             * Light.uSnowOptics.y * amount * (1.0 - compressed);
}
#endif
