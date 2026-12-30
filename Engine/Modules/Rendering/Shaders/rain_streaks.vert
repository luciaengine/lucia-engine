#version 450
// Rain streaks, multi-jet ground splashes, expanding splash rings, roof occlusion,
// and optical Depth-of-Field defocus (defocus math and ring/jet shapes adapted from
// maxliebscher/AllWeatherJS, MIT License, Copyright (c) 2026 Max Liebscher).
#include "Includes/rain_streak_params.glsl"
#include "Includes/rain_impacts.glsl"
#define GE_WEATHER_LIGHT RainLights
#define GE_WATER_WEATHER_VERTEX
#include "Includes/water_weather.glsl"
#include "Includes/snow_noise.glsl"
#include "Includes/view_origin.glsl"

layout(location = 0) noperspective out vec2 vCoord;
layout(location = 1) flat out vec4 vShape;  // x = radiusPx, y = streakPx, z = opacity, w = viewDist
layout(location = 2) flat out vec3 vPositionRel;
layout(location = 3) flat out vec4 vEffect; // x = blurPx, y = kind (0=streak, 1=jet, 2=ring), z = phase01, w = energyScale
layout(location = 4) noperspective out float vFragViewDist;
layout(set = 0, binding = 0) uniform sampler2D uSceneColor;

// RainWaterGrid::Contact, one entry per primary trajectory.
struct RainWaterContact
{
    float height;
    float shore;
    float size;
    float strength;
    float probability;
};
layout(set = 0, binding = 8, std430) readonly buffer RainWaterContacts
{
    RainWaterContact waterHits[];
};

// relative: a position relative to the render origin.
vec4 Project(vec3 relative)
{
    vec4 clip = ViewParams.ge_proj * (ViewParams.ge_viewRel * vec4(relative, 1.0));
    // Composited after TAA: use the resolved, unjittered camera.
    clip.xy -= ViewParams.ge_taaJitter.xy * clip.w;
    return clip;
}

float ComputeDefocusPx(float viewDepth, float focalPixels)
{
    if (pc.dofEnabled <= 0.5 || pc.dofApertureMeters <= 0.0 || pc.dofMaxRadiusPx <= 0.0)
        return 0.0;
    float limitWorld = 2.0 * pc.dofMaxRadiusPx * viewDepth / max(focalPixels, 1.0);
    float blurWorld = min(limitWorld, pc.dofApertureMeters * abs(1.0 - viewDepth / max(pc.dofFocusDistance, 0.1)));
    return blurWorld * focalPixels / max(viewDepth, 0.025);
}

void EmitPowder(vec3 point, float radius, float alpha, float phase, float seed, float age)
{
    vPositionRel = point - GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    float d = length(vPositionRel - ViewParams.ge_cameraPosRel.xyz);
    if (d >= 11.8 || GE_RainSheltered(point))
        return;
    vec4 clip = Project(vPositionRel);
    if (clip.w < 0.12)
        return;
    vec2 dims = vec2(textureSize(uSceneColor, 0));
    float focal = 0.5 * dims.y * abs(ViewParams.ge_proj[1][1]);
    float blur = ComputeDefocusPx(clip.w, focal);
    float px = radius * focal / clip.w;
    float size = clamp(px + blur, 0.75, 22.0);
    alpha *= smoothstep(0.12, 0.75, d)
           * (1.0 - smoothstep(8.0, 11.8, d)) * min(1.0, px * px / (size * size));
    const vec2 quad[6] = vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
    vCoord = quad[gl_VertexIndex % 6];
    vShape = vec4(size, 0.0, alpha, clip.w);
    vEffect = vec4(blur, 4.0, phase + age * 3.7, seed);
    vFragViewDist = clip.w;
    clip.xy += vCoord * (2.0 * size / dims) * clip.w;
    gl_Position = clip;
}

// Twelve instances of six grains per contact. Follow the boot heading and let gravity settle the spray.
void FootPowder(int subQuad)
{
    vec4 kick = RainLights.uSnowKicks[gl_InstanceIndex / 12];
    if (kick.x < 1.0)
        return;
    vec4 mark = RainLights.uSnowPrints[int(kick.x) - 1];
    vec2 key = vec2(gl_InstanceIndex, subQuad) + floor(mark.xz * 29.0);
    float age = kick.y - 0.045 * GE_RainHash(key);
    if (age < 0.0)
        return;
    float seed = GE_RainHash(key + 3.0);
    float phase = GE_RainHash(key + 17.0) * 6.2831853;
    float angle = floor(mark.w) * 0.09817477;
    vec2 forward = vec2(sin(angle), cos(angle));
    vec2 side = vec2(forward.y, -forward.x) * kick.w;
    float height = age * (kick.z * (0.32 + 0.68 * seed) - 4.905 * age);
    if (height < 0.0)
        return;
    vec3 point = mark.xyz;
    vec2 scatter = forward * (0.42 + 0.52 * cos(phase)) + side * (0.18 + 0.54 * sin(phase));
    vec2 wind = GE_ResolveWeatherWind(point, GE_DefaultWind()).velocity.xz;
    point.xz += forward * (0.09 + 0.06 * cos(phase)) + side * 0.055 * sin(phase)
              + kick.z * scatter * age + wind * (0.18 * age * age);
    point.y += 0.015 + height + max(0.0, RainLights.uSnowCover.x - fract(mark.w)) * RainLights.uSnowOptics.w;
    EmitPowder(point, 0.003 + 0.011 * GE_RainHash(key + 9.0), smoothstep(0.0, 0.018, height), phase, seed, age);
    vShape.y = pow(abs(sin(pc.shaderAnimationTime * (4.0 + 9.0 * seed) + seed * 60.0)), 24.0)
             * step(0.72, fract(seed * 13.7)) * 4.0;
}

// The first 128 instances carry up to four simultaneous branch releases.
// Remaining grid cells entrain loose grains on exposed, snow-covered surfaces.
void BlowingSnow(vec2 id, int subQuad)
{
    bool branch = gl_InstanceIndex < 128;
    vec2 key = id + float(subQuad) * vec2(37.1, 21.3);
    vec3 point;
    float age;
    float alpha;
    float radius;
    float t = pc.shaderAnimationTime;
    float depth = RainLights.uSnowCover.x * RainLights.uSnowOptics.w;
    if (branch)
    {
        vec4 event = RainLights.uSnowReleases[gl_InstanceIndex / 32];
        if (event.w < 1.0)
            return;
        point = event.xyz;
        // Anchor emission to the branch, independent of camera cell changes.
        key = vec2(gl_InstanceIndex, subQuad) + floor(point.xz * 11.0);
        age = event.w - 1.0 - 0.19 * GE_RainHash(key + 5.0);
    }
    else
    {
        vec2 xz = (id + vec2(GE_RainHash(key), GE_RainHash(key + 3.0))) * GE_RAIN_CELL_SIZE;
        float surface;
        if (!GE_RainSurfaceHeight(xz, surface))
            return;
        point = vec3(xz.x, surface + 0.035, xz.y);
        age = 1.55 * fract(t / 1.55 + GE_RainHash(key + 9.0));
    }
    if (age < 0.0 || age > 2.1)
        return;

    GE_ResolvedWind wind = GE_ResolveWeatherWind(point, GE_DefaultWind());
    float speed = length(wind.velocity.xz);
    vec2 along = wind.velocity.xz / max(speed, 0.001);
    vec2 side = vec2(-along.y, along.x);
    float phase = GE_RainHash(key + 17.0) * 6.2831853;
    float seed = GE_RainHash(key + 7.0);
    float gust = cos(6.2831853 * (wind.frequency * t - dot(along, point.xz) / max(wind.gustScale, 1.0)));
    float drift = min(speed, 12.0);
    if (branch)
    {
        bool clump = seed > 0.89;
        float scatter = 0.09 + age * (0.25 + 0.65 * seed);
        point.xz += vec2(cos(phase), sin(phase)) * scatter
                  + along * drift * (clump ? 0.11 : 0.34) * age * age;
        point.y += 0.13 * cos(phase * 2.0) - (clump ? 4.9 : 1.8 + seed) * age * age;
        radius = clump ? mix(0.022, 0.055, GE_RainHash(key + 16.0)) : 0.006 + 0.016 * seed;
        alpha = (clump ? 0.96 : 0.85) * smoothstep(0.0, 0.06, age) * (1.0 - smoothstep(0.75, 2.1, age));
    }
    else
    {
        float lift = smoothstep(1.2, 6.5, speed * (1.0 + wind.turbulence * gust));
        if (lift < 0.01)
            return;
        float arc = sin(2.02683 * age);
        point.xz += along * drift * (0.25 + 0.23 * seed) * (age - 0.78)
                  + side * (0.14 * sin(phase + age * 4.1) + 0.08 * wind.turbulence * arc);
        point.y += arc * (0.08 + 0.88 * seed * seed) * (0.55 + 0.45 * lift);
        radius = 0.003 + 0.008 * GE_RainHash(key + 2.1);
        alpha = 0.91 * lift * arc;
    }
    EmitPowder(point, radius, alpha * smoothstep(0.012, 0.065, depth), phase, seed, age);
    vShape.y = pow(abs(sin(t * (4.0 + 9.0 * seed) + seed * 60.0)), 24.0)
             * step(0.72, fract(seed * 13.7)) * 4.0;
}

// Spindrift ground-hugging hopping grains (mode -5) and low soft drifting veils (mode -6)
// adapted from dxu/wobble-fx (snow/docs/snow/stream.mjs, MIT License, Copyright (c) 2026 dxu).
// See THIRD_PARTY_NOTICES.md.
float SpindriftRibbon(vec2 p, vec2 windDir, float travel)
{
    vec2 w = dot(windDir, windDir) > 1e-6 ? normalize(windDir) : vec2(0.93, 0.37);
    vec2 q = vec2(dot(p, w), dot(p, vec2(-w.y, w.x)));
    float gone = travel * 1.5;
    float bend = 0.55 * GE_SnowWave(vec2((q.x - gone) * 0.22, q.y * 0.3))
               + 0.34 * GE_SnowWave(vec2((q.x - gone * 0.9) * 0.55, q.y * 0.5 + 30.0))
               + 0.15 * GE_SnowWave(vec2((q.x - gone * 1.1) * 1.3, q.y * 0.9 + 9.0));
    float lanes = GE_SnowWave(vec2((q.x - gone) * 0.15, (q.y + bend) * 2.1))
                + 0.55 * GE_SnowWave(vec2((q.x - gone * 1.15) * 0.42, (q.y + bend) * 5.6 + 20.0));
    return smoothstep(0.0, 0.66, lanes);
}

void EmitSpindriftGrain(int idx, int subQuad)
{
    float depth = RainLights.uSnowCover.x * RainLights.uSnowOptics.w;
    if (depth <= 0.012)
        return;
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 camWS = ViewParams.ge_cameraPosRel.xyz + origin;
    GE_ResolvedWind wind = GE_ResolveWeatherWind(camWS, GE_DefaultWind());
    float speed = length(wind.velocity.xz);
    float gustMost = smoothstep(0.5, 2.4, speed);
    if (gustMost <= 0.01)
        return;
    vec2 windDir = wind.velocity.xz / max(speed, 1e-4);
    const float kWide = 10.0;
    vec2 key = vec2(float(idx), float(subQuad) * 19.3 + 4242.0);
    vec2 home = vec2(GE_RainHash(key), GE_RainHash(key + 3.1)) * kWide;
    float luck = GE_RainHash(key + 7.7);
    float low = -log(max(0.06, 1.0 - 0.94 * GE_RainHash(key + 11.3)));
    float pace = 1.25 + 0.65 * luck;
    float t = pc.shaderAnimationTime;
    float travel = t * min(speed, 10.0) * 0.35;
    vec2 corner = camWS.xz - kWide * 0.5;
    vec2 pXZ = corner + mod(home + windDir * (travel * pace) - corner, kWide);
    float chance = GE_RainHash(key + 17.9);
    float ribbon = SpindriftRibbon(pXZ, windDir, travel);
    if (chance > ribbon * gustMost)
        return;

    float surfaceY;
    if (!GE_RainSurfaceHeight(pXZ, surfaceY))
        return;
    float hop = abs(sin(t * (5.0 + 7.0 * luck) + luck * 6.2831853));
    float height = 0.004 + low * (0.014 + 0.011 * min(speed, 10.0)) * (0.35 + hop);
    vec3 nowWS = vec3(pXZ.x, surfaceY + depth + height, pXZ.y);
    if (GE_RainSheltered(nowWS))
        return;
    vec3 nowRel = nowWS - origin;
    vec3 prevRel = nowRel - vec3(windDir.x, 0.0, windDir.y) * (min(speed, 10.0) * pace * clamp(pc.shutterSeconds, 0.005, 0.04));
    vec4 clipNow = Project(nowRel);
    vec4 clipPrev = Project(prevRel);
    if (clipNow.w < 0.15 || clipPrev.w < 0.15)
        return;
    vec2 dims = max(vec2(textureSize(uSceneColor, 0)), vec2(1.0));
    float focal = 0.5 * dims.y * abs(ViewParams.ge_proj[1][1]);
    float realPx = 0.0014 * focal / clipNow.w;
    float blur = ComputeDefocusPx(clipNow.w, focal);
    float discPx = max(realPx, 0.95) + blur * 0.5;
    vec2 deltaPx = ((clipNow.xy / clipNow.w) - (clipPrev.xy / clipPrev.w)) * dims * 0.5;
    float streakLen = min(length(deltaPx), 36.0);
    vec2 axis = streakLen > 0.01 ? deltaPx / max(length(deltaPx), 0.01) : vec2(1.0, 0.0);
    vec2 side = vec2(-axis.y, axis.x);
    const vec2 quad[6] = vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
    vec2 q = quad[gl_VertexIndex % 6];
    vec2 edge = abs(pXZ - camWS.xz) / (kWide * 0.5);
    float edgeFade = 1.0 - smoothstep(0.75, 1.0, max(edge.x, edge.y));
    float far = length(nowRel - ViewParams.ge_cameraPosRel.xyz);
    float nearBoost = 1.0 - smoothstep(1.2, 4.5, far);
    float alpha = min(1.0, (realPx * realPx) / max(discPx * discPx, 1e-4) * 3.0)
                * (0.08 + 0.18 * nearBoost + 0.74 * discPx / (discPx + streakLen))
                * edgeFade * (0.35 + 0.65 * nearBoost * pow(luck, 4.0))
                * smoothstep(0.012, 0.055, depth) * 0.78;
    vCoord = q;
    vPositionRel = nowRel;
    vShape = vec4(discPx, streakLen, alpha, clipNow.w);
    vEffect = vec4(blur, 6.0, luck * 6.2831853, luck);
    vFragViewDist = clipNow.w;
    clipNow.xy += (axis * q.x * (discPx * 0.6 + streakLen * 0.5) + side * q.y * (discPx * 0.65)) * (2.0 / dims) * clipNow.w;
    gl_Position = clipNow;
}

void EmitSpindriftVeil(int idx)
{
    float depth = RainLights.uSnowCover.x * RainLights.uSnowOptics.w;
    if (depth <= 0.012)
        return;
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 camWS = ViewParams.ge_cameraPosRel.xyz + origin;
    GE_ResolvedWind wind = GE_ResolveWeatherWind(camWS, GE_DefaultWind());
    float speed = length(wind.velocity.xz);
    if (speed <= 0.5)
        return;
    vec2 windDir = wind.velocity.xz / max(speed, 1e-4);
    const float kWide = 10.0;
    vec2 key = vec2(float(idx), 909.0);
    vec2 home = vec2(GE_RainHash(key), GE_RainHash(key + 5.7)) * kWide;
    float luck = GE_RainHash(key + 9.1);
    float pace = 1.2 + 0.3 * luck;
    float travel = pc.shaderAnimationTime * min(speed, 10.0) * 0.35;
    vec2 corner = camWS.xz - kWide * 0.5;
    vec2 pXZ = corner + mod(home + windDir * (travel * pace) - corner, kWide);
    float thick = SpindriftRibbon(pXZ, windDir, travel);
    if (thick < 0.06)
        return;
    float surfaceY;
    if (!GE_RainSurfaceHeight(pXZ, surfaceY))
        return;
    float tall = (0.018 + 0.032 * luck) * (0.7 + 0.20 * min(speed, 10.0));
    float wide = 0.35 + 0.65 * GE_RainHash(key + 13.3);
    vec3 nowWS = vec3(pXZ.x, surfaceY + depth + tall * 0.55, pXZ.y);
    if (GE_RainSheltered(nowWS))
        return;
    vec3 nowRel = nowWS - origin;
    vec4 centerView = ViewParams.ge_viewRel * vec4(nowRel, 1.0);
    if (centerView.z > -0.25)
        return;
    vec3 alongWS = vec3(windDir.x, 0.0, windDir.y);
    vec2 viewAlong = (mat3(ViewParams.ge_viewRel) * alongWS).xy;
    float acrossLen = length(viewAlong);
    vec2 way = acrossLen > 0.05 ? viewAlong / acrossLen : vec2(1.0, 0.0);
    const vec2 quad[6] = vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
    vec2 q = quad[gl_VertexIndex % 6];
    centerView.xy += way * (q.x * wide * max(0.25, acrossLen)) + vec2(-way.y, way.x) * (q.y * tall);
    vec2 edge = abs(pXZ - camWS.xz) / (kWide * 0.5);
    float fade = 0.14 * thick * (1.0 - smoothstep(0.7, 1.0, max(edge.x, edge.y)))
               * smoothstep(0.5, 3.0, speed) * smoothstep(0.3, 0.9, -centerView.z)
               * smoothstep(0.012, 0.055, depth);
    vec4 clip = ViewParams.ge_proj * centerView;
    clip.xy -= ViewParams.ge_taaJitter.xy * clip.w;
    vCoord = q;
    vPositionRel = nowRel;
    vShape = vec4(wide, tall, fade, clip.w);
    vEffect = vec4(0.0, 7.0, luck * 71.0, luck);
    vFragViewDist = clip.w;
    gl_Position = clip;
}

void main()
{
    vCoord = vec2(0.0);
    vShape = vec4(0.0);
    vPositionRel = vec3(0.0);
    vEffect = vec4(0.0);
    vFragViewDist = 0.0;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    if (pc.rainIntensity < -5.5)
    {
        EmitSpindriftVeil(gl_InstanceIndex);
        return;
    }
    if (pc.rainIntensity < -4.5)
    {
        EmitSpindriftGrain(gl_InstanceIndex, gl_VertexIndex / 6);
        return;
    }
    if (pc.rainIntensity < -3.5)
    {
        float start = gl_VertexIndex < 6 ? pc.lensLanding0 : pc.lensLanding1;
        vec3 camera = ViewParams.ge_cameraPosRel.xyz + GE_ViewOriginOf(ViewParams.ge_renderOrigin);
        if (start < 0.0 || GE_RainSheltered(camera))
            return;
        float age = (pc.shaderAnimationTime - start) / pc.lensLifetime;
        vec2 key = vec2(start, 37.0);
        float seed = GE_RainHash(key);
        vec2 center = (vec2(GE_RainHash(key + 5.0), GE_RainHash(key + 9.0)) - 0.5) * 1.84;
        vec2 dims = vec2(textureSize(uSceneColor, 0));
        float pixels = mix(0.012, 0.022, seed) * min(dims.x, dims.y);
        const vec2 quad[6] = vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
        vCoord = quad[gl_VertexIndex % 6];
        vShape.x = pixels;
        vEffect = vec4(age, 5.0, seed * 6.2831853, seed);
        gl_Position = vec4(center + vCoord * (2.0 * pixels / dims), 0.5, 1.0);
        return;
    }
    if (pc.rainIntensity < -2.5)
    {
        FootPowder(gl_VertexIndex / 6);
        return;
    }
    int columns = max(pc.cellCountX, 1);
    if (gl_InstanceIndex >= columns * max(pc.cellCountZ, 0))
        return;
    vec2 id = vec2(pc.cellMinX + gl_InstanceIndex % columns,
                   pc.cellMinZ + gl_InstanceIndex / columns);
    int subQuad = gl_VertexIndex / 6;
    if (pc.rainIntensity < -1.5)
    {
        BlowingSnow(id, subQuad);
        return;
    }
    if (pc.rainIntensity < 0.0)
    {
        // Six independent trajectories per layer and cell. Wrap vertically in world space, outside the visible band.
        vec2 key = id + float(subQuad) * vec2(53.3,17.7);
        float seed = GE_RainHash(key);
        float density = min(1.0, RainLights.uSnowCover.y - float(subQuad / 6));
        float coverage = smoothstep(seed, seed + 0.045, density);
        if (coverage <= 0.0)
            return;
        float t = pc.shaderAnimationTime;
        vec3 camera = ViewParams.ge_cameraPosRel.xyz + GE_ViewOriginOf(ViewParams.ge_renderOrigin);
        float phase = GE_RainHash(key + 11.0) * 6.2831853;
        float speed = mix(0.55,1.65, GE_RainHash(key + 19.0));
        float relativeY = mod(phase * 2.0 - t * speed - camera.y + 6.0, 12.0) - 6.0;
        vec2 xz = (id + vec2(GE_RainHash(key + 1.0), GE_RainHash(key + 3.0))) * GE_RAIN_CELL_SIZE;
        vec3 point = vec3(xz.x, camera.y + relativeY, xz.y);
        GE_ResolvedWind zone = GE_ResolveWeatherWind(point, GE_DefaultWind());
        vec2 along = zone.velocity.xz / max(length(zone.velocity.xz), 0.001);
        float omega = 6.2831853 * zone.frequency;
        float gustPhase = omega * t - 6.2831853 * dot(along, point.xz) / max(zone.gustScale, 1.0);
        // Integrate the gust over the flight instead of scaling the entire
        // displacement each frame, which can pull flakes back upwind.
        float driftPhase = fract(phase * 0.159155 + 0.32 * t);
        float travel = driftPhase - 0.5;
        float duration = travel / 0.32;
        float halfPhase = 0.5 * omega * duration;
        float averageGust = cos(gustPhase - halfPhase) * (abs(halfPhase) < 0.001 ? 1.0 : sin(halfPhase) / halfPhase);
        travel *= 1.0 + 0.65 * min(zone.turbulence, 1.0) * averageGust;
        float windMix = smoothstep(0.1, 1.5, length(zone.velocity));
        coverage *= mix(1.0, smoothstep(0.0, 0.09, min(driftPhase, 1.0 - driftPhase)), windMix);
        point.xz += 0.27 * vec2(sin(t * 1.1 + phase), cos(t * 1.31 + phase))
                  + 0.08 * vec2(cos(phase + t * 2.7),sin(phase + t * 2.1));
        point += clamp(zone.velocity, vec3(-6.0), vec3(6.0)) * travel * 1.45;
        point += vec3(GE_SnowWave(point.zy * 0.9 + vec2(t * 0.23, 7.0)),
                      0.6 * GE_SnowWave(point.xz * 0.8 + vec2(t * 0.19, 31.0)),
                      GE_SnowWave(point.xy * 0.9 + vec2(t * 0.21, 57.0))) * 0.12;
        float d = length(point - camera);
        if (d > 11.8 || GE_RainSheltered(point))
            return;
        vPositionRel = point - GE_ViewOriginOf(ViewParams.ge_renderOrigin);
        vec4 clip = Project(vPositionRel);
        if (clip.w < 0.12)
            return;
        vec2 dims = vec2(textureSize(uSceneColor, 0));
        float focal = 0.5 * dims.y * abs(ViewParams.ge_proj[1][1]);
        float blur = ComputeDefocusPx(clip.w, focal);
        float radius = RainLights.uSnowOptics.x * mix(0.38,0.95,GE_RainHash(key + 35.0)) * focal / clip.w;
        float pixels = clamp(radius + blur, 0.85, 30.0);
        float turned = abs(sin(t * (1.5 + 4.0 * seed) + phase));
        float flash = pow(turned, 30.0) * step(0.6, GE_RainHash(key + 23.0)) * 5.0;
        float fade = smoothstep(0.12,0.6,d) * (1.0 - smoothstep(7.5,11.8,d))
                   * (1.0 - smoothstep(4.6,6.0,abs(relativeY)));
        const vec2 quad[6] = vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
        vCoord = quad[gl_VertexIndex % 6];
        vShape = vec4(pixels, flash, coverage * fade * (0.45 + 0.55 * turned) * min(1.0, radius*radius/(pixels*pixels)), clip.w);
        vEffect = vec4(blur, 3.0, phase + t * (seed - 0.5), seed);
        vFragViewDist = clip.w;
        clip.xy += vCoord * (2.0 * pixels / dims) * clip.w;
        gl_Position = clip;
        return;
    }
    // Keep the first four trajectories stable as intensity changes. Extra
    // groups pair their first drop with a jet at the end of the same flight.
    // Insert the water ring beside the primary pair without renumbering
    // the seeds of any fine drops as water enters or leaves the view.
    bool ring = pc.waterRippleSpeed > 0.0 && subQuad == 5;
    if (ring)
        subQuad = 0;
    else if (pc.waterRippleSpeed > 0.0 && subQuad > 5)
        --subQuad;
    bool fine = subQuad >= 5;
    int groupIndex = max(subQuad - 5, 0) / 6;
    int slot = max(subQuad - 5, 0) % 6;
    bool splash = subQuad == 1 || (fine && slot == 5);
    int layer = fine ? 4 + groupIndex * 5 + (splash ? 0 : slot) : max(subQuad - 1, 0);
    vec2 layerSeed = id + vec2(float(layer) * 13.7, float(layer) * 29.3);
    GE_RainImpact impact = layer == 0 ? GE_PrimaryRainImpact(id, pc.shaderAnimationTime) :
                                        GE_SampleRainImpact(layerSeed, pc.shaderAnimationTime, pc.rainSpeed);
    // Finish the exposed part of the incoming streak on the contact frame.
    // The following flight starts high above the impact after this interval.
    float exposure = clamp(pc.shutterSeconds, 0.0, 0.05);
    bool contact = layer == 0 && !splash && impact.secondsSinceImpact < exposure;
    float cycle = impact.cycle + ((ring || splash || contact) ? 0.0 : 1.0);
    float density = clamp((pc.rainIntensity - 0.60) / 0.34, 0.0, 1.0);
    float weight = fine ? clamp(density * 6.0 - float(groupIndex), 0.0, 1.0) : 1.0;
    if (layer >= 1)
    {
        vec2 key = layerSeed + (fine ? cycle * vec2(5.3, 9.1) : vec2(0.0));
        vec2 subJitter = vec2(GE_RainHash(key + 3.1), GE_RainHash(key + 17.9));
        float margin = fine ? 0.0 : 0.10;
        impact.center = (id + margin + (1.0 - 2.0 * margin) * subJitter) * GE_RAIN_CELL_SIZE;
    }
    float height = max(pc.fallHeight, 0.01);
    float landingHeight;
    bool mesh = GE_RainSurfaceHeight(impact.center, landingHeight);
    RainWaterContact water = RainWaterContact(0.0, 0.0, 1.0, 1.0, 1.0);
    if (pc.waterRippleSpeed >= 0.0)
        water = waterHits[gl_InstanceIndex];
    bool wet = water.shore > 0.0 && (!mesh || water.height >= landingHeight - 0.001);
    if (wet)
    {
        landingHeight = water.height;
        if (ring || splash)
        {
            if (fine || water.size <= 0.0 || water.strength <= 0.0 ||
                GE_RainHash(id + cycle + 157.3) >= water.probability)
                return;
            weight *= water.strength;
        }
    }
    else if (ring)
        return;
    else if (!mesh)
        landingHeight = pc.groundHeight;
    vec3 landing = vec3(impact.center.x, landingHeight + 0.002, impact.center.y);
    float fallDistance = pc.groundHeight + height - landing.y;
    if (fallDistance <= 0.0)
        return;
    vec4 weather = GE_WaterWeather(landing, pc.shaderAnimationTime);
    if (GE_RainActive(layerSeed, cycle, pc.rainIntensity * weather.w) == 0.0)
        return;

    vec2 screen = max(vec2(textureSize(uSceneColor, 0)), vec2(1.0));
    float focalPixels = 0.5 * screen.y * abs(ViewParams.ge_proj[1][1]);
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    float dropScale = GE_WaterDropScale(pc.waterDropSize, pc.fallingRainSizeOffset);
    float lengthScale = mix(0.65, 1.35, clamp((dropScale - 0.25) / 1.75, 0.0, 1.0));
    const vec2 corners[6] = vec2[6](vec2(-1, 0), vec2(1, 0), vec2(1, 1),
                                    vec2(-1, 0), vec2(1, 1), vec2(-1, 1));
    vec2 corner = corners[gl_VertexIndex % 6];

    // Small drops have shorter trails, drift farther in the wind and
    // throw up less water. Keep their size constant throughout the flight.
    float caliber = fine ? mix(0.24, 0.65, GE_RainHash(layerSeed + cycle + 9.6)) : 1.0;
    float diameterFactor = caliber * GE_RainDiameterFactor(layerSeed, cycle);
    float impactSize = dropScale * diameterFactor * (wet ? water.size : 1.0);
    if (ring)
    {
        float age = impact.secondsSinceImpact;
        float life = 0.50 * sqrt(impactSize);
        float radius = age * (0.32 + 0.08 * impactSize) * pc.waterRippleSpeed;
        if (age >= life || radius >= water.shore || radius <= 0.001)
            return;
        vec2 plane = vec2(corner.x, corner.y * 2.0 - 1.0);
        vec3 base = landing - origin;
        vec4 clip = Project(base + vec3(plane.x, 0.004, plane.y) * (radius / 0.82));
        if (clip.w <= 0.025)
            return;
        float fade = (1.0 - smoothstep(0.0, life, age)) * (1.0 - smoothstep(0.70, 1.0, radius / water.shore));
        vCoord = plane;
        vPositionRel = base;
        vShape = vec4(radius, impactSize, weight * fade * pc.opacity, Project(base).w);
        vEffect = vec4(ComputeDefocusPx(clip.w, focalPixels), 2.0, age / life, impactSize);
        vFragViewDist = clip.w;
        gl_Position = clip;
        return;
    }
    vec3 tip, tail;
    float visibility;
    if (splash)
    {
        float age = impact.secondsSinceImpact;
        float size = impactSize;
        float lifetime = 0.155 * sqrt(size);
        if (age < 0.0 || age >= lifetime)
            return;
        float phase = clamp(age / lifetime, 0.0, 1.0);
        if (GE_RainSheltered(landing + vec3(0.0, 0.02, 0.0)))
            return;
        // A bead in free flight reaches g * lifetime^2 / 8 at its apex.
        float crownH = 1.35 * lifetime * lifetime;
        float crownW = 0.076 * size;
        vec3 baseRel = landing - origin;
        vec4 baseClip = Project(baseRel);
        if (baseClip.w <= max(ViewParams.ge_viewRanges.x, 0.025))
            return;
        vec3 rightWS = normalize(vec3(ViewParams.ge_viewRel[0][0], ViewParams.ge_viewRel[1][0], ViewParams.ge_viewRel[2][0]));
        vec3 upWS = vec3(0.0, 1.0, 0.0);
        vec3 worldRel = baseRel + rightWS * (corner.x * crownW) + upWS * (corner.y * crownH);
        vec4 clip = Project(worldRel);
        float distanceToCamera = length(baseRel - ViewParams.ge_cameraPosRel.xyz);
        float fade = smoothstep(0.02, 0.14, distanceToCamera) *
                     (1.0 - smoothstep(pc.fadeDistance * 0.65, max(pc.fadeDistance, 0.1), distanceToCamera));
        float blurPx = ComputeDefocusPx(baseClip.w, focalPixels);
        vCoord = corner;
        float opacity = clamp(pc.opacity, 0.0, 1.0) * 0.94 * weight * fade;
        vShape = vec4(crownW, crownH, opacity * (1.0 - smoothstep(0.65, 1.0, phase)), baseClip.w);
        vPositionRel = baseRel;
        vEffect = vec4(blurPx, 1.0, phase, GE_RainHash(layerSeed + cycle + 12.7));
        vFragViewDist = clip.w;
        gl_Position = clip;
        return;
    }

    float fallSpeed = max(fallDistance * 0.55, 8.5) * mix(0.82, 1.28, GE_RainHash(layerSeed + 73.1));
    if (fine)
    {
        // Stagger the tops of the fine spray and fade through them. Match
        // motion blur and wind drift to the actual time between impacts.
        fallDistance *= mix(0.52, 1.0, GE_RainHash(layerSeed + cycle + 2.4));
        fallSpeed = fallDistance * impact.rate;
    }
    vec3 velocity = vec3(weather.x * 0.75, -fallSpeed, weather.z * 0.75);
    float travelTime = fallDistance / max(fallSpeed, 0.001);
    float remaining = contact ? 0.0 : (1.0 - impact.phase) * travelTime;
    tip = landing - velocity * remaining;
    float trailTime = contact ? exposure - impact.secondsSinceImpact : min(exposure, impact.phase * travelTime);
    tail = tip - velocity * (trailTime * lengthScale);
    if (GE_RainSheltered(tip))
        return;
    visibility = contact ? trailTime / max(exposure, 0.001) :
                 smoothstep(0.0, max(exposure / max(travelTime, 0.001), 0.001), impact.phase);

    if (fine)
        visibility *= smoothstep(0.0, 0.12, impact.phase);

    // The impact cells are world space; the streak is drawn relative to the render origin.
    vec3 tipRel = tip - origin;
    vec3 tailRel = tail - origin;
    vec4 tipClip = Project(tipRel);
    vec4 tailClip = Project(tailRel);
    if (min(tipClip.w, tailClip.w) <= max(ViewParams.ge_viewRanges.x, 0.025))
        return;
    vec2 tipNdc = tipClip.xy / tipClip.w;
    vec2 tailNdc = tailClip.xy / tailClip.w;
    vec4 previous = ViewParams.ge_prevViewProjRel * vec4(tailRel, 1.0);
    if (previous.w > 0.025 && pc.frameDeltaTime > 0.0001 && pc.frameDeltaTime < 0.2)
    {
        vec2 cameraMotion = previous.xy / previous.w - tailNdc;
        // Camera cuts must not stretch rain across the screen.
        if (length(cameraMotion) < 0.2)
            tailNdc += cameraMotion * clamp(exposure / pc.frameDeltaTime, 0.0, 2.0);
    }
    vec2 deltaPx = (tailNdc - tipNdc) * screen * 0.5;
    float streakPixels = length(deltaPx);
    vec2 axis = streakPixels > 0.001 ? deltaPx / streakPixels : vec2(0.0, 1.0);
    streakPixels = min(streakPixels, 180.0);
    vec2 side = vec2(-axis.y, axis.x);
    float diameterScale = dropScale * mix(1.0, 2.5, clamp(dropScale - 1.0, 0.0, 1.0));
    float diameter = clamp(pc.dropDiameter, 0.0005, 0.006) *
                     diameterScale * diameterFactor;
    float radius = diameter * abs(ViewParams.ge_proj[1][1]) * screen.y * 0.25 / tipClip.w;

    // Optical Depth-of-Field defocus (mirrors AllWeatherJS precipitation.js).
    float blurPx = ComputeDefocusPx(tipClip.w, focalPixels);
    float rawWidthPx = max(2.0 * radius, 0.01);
    float defocusedRadius = radius;
    float stretch = 1.0;
    float energyScale = 1.0;
    if (blurPx > 0.01)
    {
        float defocusedWidth = max(2.15, sqrt(rawWidthPx * rawWidthPx + 1.32 * blurPx * blurPx));
        defocusedRadius = 0.5 * defocusedWidth;
        stretch = 1.0 + 0.83 * blurPx / max(streakPixels, 1.0);
        float unresolved = clamp(1.0 - rawWidthPx / 1.72, 0.0, 1.0);
        energyScale = pow(rawWidthPx / defocusedWidth, 0.74) * (1.0 + 2.45 * unresolved) / stretch;
    }

    float drawnStreak = min(streakPixels * stretch, 240.0);
    float rasterRadius = max(defocusedRadius, 0.45) + 0.75;
    float along = mix(-rasterRadius, drawnStreak + rasterRadius, corner.y);
    vec2 ndc = tipNdc + (side * corner.x * rasterRadius + axis * along) * 2.0 / screen;
    float distanceToCamera = length(tipRel - ViewParams.ge_cameraPosRel.xyz);
    float fade = smoothstep(0.03, 0.18, distanceToCamera) *
                 (1.0 - smoothstep(pc.fadeDistance * 0.65, max(pc.fadeDistance, 0.1), distanceToCamera));
    float dropOpacity = mix(0.65, 1.0, GE_RainHash(layerSeed + cycle + 5.1));
    if (fine)
        dropOpacity *= 1.65;
    vCoord = vec2(corner.x * rasterRadius, along);
    vShape = vec4(defocusedRadius, drawnStreak, clamp(pc.opacity, 0.0, 1.0) * dropOpacity * weight * fade * visibility, tipClip.w);
    vPositionRel = tipRel;
    vEffect = vec4(blurPx, 0.0, 0.0, clamp(energyScale, 0.15, 2.0));
    vFragViewDist = tipClip.w;
    gl_Position = vec4(ndc * tipClip.w, tipClip.z, tipClip.w);
}
