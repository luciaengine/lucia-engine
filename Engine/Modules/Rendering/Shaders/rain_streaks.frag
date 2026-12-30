#version 450
#include "Includes/rain_streak_params.glsl"
#include "Includes/snow_crystal.glsl"
#include "Includes/snow_noise.glsl"
layout(location = 0) noperspective in vec2 vCoord;
layout(location = 1) flat in vec4 vShape;  // x = radiusPx, y = streakPx, z = opacity, w = viewDist
// Relative to the render origin, the frame of ge_cameraPosRel and of the LightBuffer's posRange.
layout(location = 2) flat in vec3 vPositionRel;
layout(location = 3) flat in vec4 vEffect; // x = blurPx, y = kind (0=streak, 1=jet, 2=ring), z = phase01, w = energyScale
layout(location = 4) noperspective in float vFragViewDist;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uDepth;
layout(set = 0, binding = 5) uniform samplerCube ge_irradianceCube;
// The environment block without the sky light table: no height variant, so the sky light reads the cube as it is.
#define GE_ENV_DATA_BINDING 6
#include "Includes/env_data_ubo.glsl"
#include "Includes/sky_light.glsl"
#include "Includes/view_origin.glsl"
#define GE_EXPOSURE_HISTORY_BINDING 7
#include "Includes/exposure_history.glsl"
struct RainLocalLight
{
#include "Includes/light_packed_fields.glsl"
};
layout(set = 0, binding = 4, std430) readonly buffer LightBuffer
{
    uvec4 lightHeader;
    RainLocalLight localLights[];
};

float Bell(float x) { return exp(-x * x); }

float Phase(vec3 direction, vec3 toEye)
{
    // Broad side response and a brighter lobe looking towards the light.
    float cosTheta = dot(direction * inversesqrt(max(dot(direction, direction), 1e-8)), toEye);
    return 0.12 + 0.88 * pow(max(cosTheta, 0.0), 6.0);
}

vec3 ComputeDropRadiance(vec3 toEye)
{
    vec3 radiance = max(RainLights.ambient.rgb * RainLights.ambient.w, vec3(0.0)) * 0.45;
    vec3 skyDirection = normalize(vec3(toEye.x, max(toEye.y, 0.35), toEye.z));
    vec3 positionWS = vPositionRel + GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    radiance += max(GE_SkyLightIrradiance(GE_SkyLightAt(positionWS), skyDirection, 0.0), vec3(0.0)) * 1.4;
    if (RainLights.direction.w > 0.0)
        radiance += max(RainLights.color.rgb, vec3(0.0)) * RainLights.direction.w *
                    Phase(RainLights.direction.xyz, toEye) * 0.08;
    for (int i = 0; i < min(int(RainLights.secondaryCount.x), 3); ++i)
        radiance += max(RainLights.secondaryColors[i].rgb, vec3(0.0)) *
                    Phase(RainLights.secondaryDirs[i].xyz, toEye) * 0.08;
    for (uint i = 0u; i < min(lightHeader.x, 32u); ++i)
    {
        RainLocalLight light = localLights[i];
        if (light.meta.w == 0u || (light.meta.x != 1u && light.meta.x != 2u))
            continue;
        vec3 fromLight = vPositionRel - light.posRange.xyz;
        float distanceSquared = dot(fromLight, fromLight);
        float rangeSquared = max(light.posRange.w * light.posRange.w, 0.001);
        float attenuation = pow(max(1.0 - distanceSquared / rangeSquared, 0.0), 2.0) /
                            max(distanceSquared, 0.25);
        if (light.meta.x == 2u)
            attenuation *= smoothstep(light.spotParams.x, light.areaParams.w,
                                       dot(normalize(fromLight), light.dirIntensity.xyz));
        radiance += max(light.colorAreaWidth.rgb * light.dirIntensity.w, vec3(0.0)) *
                    attenuation * Phase(fromLight, toEye) * 0.08;
    }
    return radiance * GE_PreExposure();
}

// Airborne snow forward scattering (Henyey-Greenstein), low-sun golden tint, and tumble flash
// adapted from dxu/wobble-fx (snow/docs/snow/{airborne,flakes}.mjs, MIT License, Copyright (c) 2026 dxu).
vec3 ComputeSnowRadiance(vec3 toEye, float onwardG, float gold, float flash)
{
    vec3 viewRay = -toEye;
    vec3 sunToward = dot(RainLights.direction.xyz, RainLights.direction.xyz) > 1e-6
                   ? -normalize(RainLights.direction.xyz)
                   : vec3(0.0, 1.0, 0.0);
    float lowSun = smoothstep(0.45, 0.05, max(sunToward.y, 0.0));
    vec3 sunTint = mix(vec3(0.92, 0.95, 1.05), vec3(1.04, 0.87, 0.64), gold * (0.4 + 0.6 * lowSun));
    vec3 skyDirection = normalize(vec3(toEye.x, max(toEye.y, 0.35), toEye.z));
    vec3 positionWS = vPositionRel + GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 radiance = max(RainLights.ambient.rgb * RainLights.ambient.w, vec3(0.0)) * 0.45
                  + max(GE_SkyLightIrradiance(GE_SkyLightAt(positionWS), skyDirection, 0.0), vec3(0.0)) * 1.35;
    if (RainLights.direction.w > 0.0)
        radiance += max(RainLights.color.rgb, vec3(0.0)) * RainLights.direction.w * sunTint
                  * GE_SnowAirPhase(dot(viewRay, sunToward), onwardG) * (0.28 + 0.22 * flash);
    for (int i = 0; i < min(int(RainLights.secondaryCount.x), 3); ++i)
    {
        vec3 secDir = RainLights.secondaryDirs[i].xyz;
        float secCos = dot(secDir, toEye) * inversesqrt(max(dot(secDir, secDir), 1e-8));
        radiance += max(RainLights.secondaryColors[i].rgb, vec3(0.0)) * GE_SnowAirPhase(secCos, onwardG) * 0.22;
    }
    for (uint i = 0u; i < min(lightHeader.x, 32u); ++i)
    {
        RainLocalLight light = localLights[i];
        if (light.meta.w == 0u || (light.meta.x != 1u && light.meta.x != 2u))
            continue;
        vec3 fromLight = vPositionRel - light.posRange.xyz;
        float distanceSquared = dot(fromLight, fromLight);
        float rangeSquared = max(light.posRange.w * light.posRange.w, 0.001);
        float attenuation = pow(max(1.0 - distanceSquared / rangeSquared, 0.0), 2.0) /
                            max(distanceSquared, 0.25);
        if (light.meta.x == 2u)
            attenuation *= smoothstep(light.spotParams.x, light.areaParams.w,
                                       dot(normalize(fromLight), light.dirIntensity.xyz));
        float lightCos = dot(fromLight, toEye) * inversesqrt(max(distanceSquared, 1e-8));
        radiance += max(light.colorAreaWidth.rgb * light.dirIntensity.w, vec3(0.0))
                  * attenuation * GE_SnowAirPhase(lightCos, onwardG) * 0.20;
    }
    return radiance * GE_PreExposure();
}

void main()
{
    // Pixel-space axes follow the projected flight even in crosswinds.
    vec2 across = vec2(dFdx(vCoord.x), dFdy(vCoord.x));
    vec2 alongFlight = vec2(dFdx(vCoord.y), dFdy(vCoord.y));
    float blurPx = vEffect.x;
    float kind = vEffect.y;
    float alpha = 0.0;
    float filterRadius = max(vShape.x, 0.45);
    float tone = 1.0;

    if (kind > 6.5)
    {
        // Ground-hugging spindrift veil strip (dxu/wobble-fx snow/docs/snow/stream.mjs).
        float ends = 1.0 - vCoord.x * vCoord.x;
        float body = ends * ends * max(0.0, 1.0 - vCoord.y * vCoord.y);
        body *= 0.80 + 1.3 * GE_SnowLayered(vec2(vCoord.x * 3.4, vCoord.y * 1.1) + vEffect.z, 3);
        alpha = clamp(body, 0.0, 1.0) * vShape.z;
        tone = 1.15;
    }
    else if (kind > 5.5)
    {
        // Ground-hugging airborne spindrift hopping grain (dxu/wobble-fx snow/docs/snow/stream.mjs).
        alpha = smoothstep(1.0, 0.2, dot(vCoord, vCoord)) * vShape.z;
        tone = 1.25;
    }
    else if (kind > 4.5)
    {
        // A crystal loses its arms first, leaving a shrinking bead on the lens.
        float age = vEffect.x;
        float melt = smoothstep(0.16, 0.78, age);
        float size = mix(1.0, 0.49, melt);
        vec2 p = vCoord / size;
        float ice = GE_SnowCrystal(p, vEffect.z, vEffect.w, 1.25 / (size * filterRadius));
        float bead = 1.0 - smoothstep(0.24, 0.42, length(p));
        float fade = smoothstep(0.0, 0.045, age) * (1.0 - smoothstep(0.59, 1.0, age));
        float opacity = fade * mix(0.48 * ice, 0.46 * bead, melt);
        vec2 uv = gl_FragCoord.xy / vec2(textureSize(uSceneColor, 0));
        vec3 scene = textureLod(uSceneColor, uv - p * 0.006, 0.0).rgb;
        vec3 frost = vec3(0.85, 0.94, 1.0) * (0.25 * GE_PreExposure() + 0.85 * scene);
        float highlight = 1.0 - smoothstep(0.03, 0.18, length(p + vec2(0.12, 0.14)));
        vec3 water = scene * (0.77 + 0.38 * smoothstep(0.0, 0.32, p.y)) + 0.72 * highlight * GE_PreExposure();
        oColor = vec4(mix(frost, water, melt) * opacity, opacity);
        return;
    }
    if (kind > 3.5)
    {
        // Ragged billowing powder puffs (dxu/wobble-fx snow/docs/snow/{stream,flakes}.mjs).
        float angle = atan(vCoord.y, vCoord.x) + vEffect.z;
        float billow = 0.72 + 0.45 * GE_SnowLayered(vCoord * 2.1 + vEffect.w * 19.0 + vec2(vEffect.z * 0.3, 0.0), 3);
        float edge = (0.82 + 0.09 * sin(3.0 * angle) + 0.06 * cos(5.0 * angle)) * clamp(billow, 0.55, 1.12);
        alpha = (1.0 - smoothstep(0.12, edge, length(vCoord))) * clamp(billow * 0.9, 0.25, 1.15) * vShape.z;
        tone = (0.82 + 0.15 * vEffect.w) * (1.0 + 0.25 * vShape.y);
    }
    else if (kind > 2.5)
    {
        float r = length(vCoord);
        float a = atan(vCoord.y, vCoord.x) + vEffect.z;
        float spokes = pow(abs(cos(a * 3.0)), 9.0);
        float ragged = 1.0 - 0.16 * sin(a * 6.0 + vEffect.w * 40.0) - 0.11 * sin(a * 11.0 + vEffect.w * 120.0);
        float arms = smoothstep(2.0, 6.0, vShape.x) / (1.0 + blurPx);
        float falloff = mix(ragged, 0.48 + 0.5 * spokes, arms);
        alpha = (1.0 - smoothstep(0.15, max(0.35, falloff), r)) * vShape.z;
        if (vShape.x > 5.0)
        {
            float detail = smoothstep(5.0, 14.0, vShape.x) / (1.0 + blurPx);
            float ice = GE_SnowCrystal(vCoord, vEffect.z, vEffect.w, 1.0 / vShape.x);
            alpha = mix(alpha, ice * vShape.z, detail);
        }
        tone = 0.72 + 0.22 * cos(vEffect.z * 2.0);
    }
    else if (kind > 1.5)
    {
        // Expanding ground-aligned splash ring (AllWeatherJS ring wave formula).
        float x = vCoord.x;
        float y = vCoord.y;
        float r = length(vec2(x, y));
        float a = atan(y, x);
        float wave = r + 0.011 * cos(a * 5.0) + 0.007 * sin(a * 9.0);
        float soft = 1.0 / (1.0 + 0.18 * blurPx);
        float footprint = max(length(across), length(alongFlight));
        float bandwidth = max(0.042 / soft, footprint * 0.65);
        float crest = Bell((wave - 0.82) / bandwidth);
        float trough = Bell((wave - 0.72) / max(0.065, bandwidth));
        float inner = Bell((wave - 0.46) * 18.0 * soft);
        float ringAlpha = (crest + 0.59 * trough + 0.26 * inner) * (0.77 + 0.23 * cos(2.0 * a + 0.8));
        tone = 0.60 - 0.48 * trough;
        ringAlpha *= min(1.0, 0.09 / bandwidth) * min(1.5, sqrt(vEffect.w));
        alpha = clamp(ringAlpha, 0.0, 1.0) * vShape.z * soft * smoothstep(0.0, 0.15, vEffect.z);
    }
    else if (kind > 0.5)
    {
        // Short expanding crown followed by detached beads. All heights
        // and horizontal offsets vanish at contact. Each bead has its own
        // launch speed and returns to the surface under gravity.
        float age = vEffect.z;
        float seed = vEffect.w;
        vec2 pixel = max(vec2(length(across), length(alongFlight)), vec2(0.001));
        vec2 width = max(vec2(0.028, 0.065), pixel * 0.60);
        float radius = 0.035 + 0.52 * age;
        float lip = 0.34 * sin(3.14159 * min(age * 2.3, 1.0));
        vec2 rim = vec2(abs(vCoord.x) - radius, max(vCoord.y - lip, 0.0));
        float crown = Bell(rim.x / (width.x + 0.035)) * Bell(rim.y / width.y) *
                      (1.0 - smoothstep(0.18, 0.44, age));
        float beads = 0.0;
        for (int n = 0; n < 6; ++n)
        {
            float k = float(n);
            float launch = fract(seed * (k + 1.0) + k * 0.618);
            float duration = 0.55 + 0.45 * launch;
            float drift = (mod(k, 2.0) * 2.0 - 1.0) * (0.22 + 0.72 * fract(launch * 3.7 + k * 0.31));
            vec2 bead = vec2(drift * age, 3.63 * age * (duration - age));
            vec2 d = (vCoord - bead) / width;
            beads += exp(-dot(d, d)) * (1.0 - smoothstep(duration - 0.08, duration, age));
        }
        float resolve = min(1.0, 0.045 / width.x) * min(1.0, 0.10 / width.y);
        alpha = min(crown + beads * resolve, 1.0) * vShape.z / (1.0 + 0.2 * blurPx);
        tone = 2.1;
    }
    else
    {
        // Falling rain streak with smooth transition into AllWeatherJS optical DoF profile.
        float isStreak = step(1.5, vShape.y);
        float t = clamp(vCoord.y / max(vShape.y, 1.0), 0.0, 1.0) * isStreak;
        float along = vCoord.y - clamp(vCoord.y, 0.0, vShape.y);
        float r = length(vec2(vCoord.x, along));
        // Filter the tapered streak over a pixel footprint so diagonal
        // subpixel drops stay continuous as they cross pixel centers.
        float taper = mix(1.0, 0.72, t);
        float radius = vShape.x * taper;
        filterRadius = sqrt(radius * radius + 0.58);
        float sharpCov = exp2(-2.5 * r * r / (filterRadius * filterRadius));
        float xNorm = clamp(vCoord.x / max(filterRadius, 0.45), -1.5, 1.5);
        float optCov = Bell(xNorm * (2.14 + t * 0.61)) * pow(max(sin(3.14159265 * t), 0.0), 0.82) * (1.0 - 0.39 * t);
        float opticalBlend = smoothstep(0.25, 2.5, blurPx) * isStreak;
        float coverage = mix(sharpCov, optCov, opticalBlend);

        float longFade = mix(1.0, smoothstep(0.0, 0.05, t) * (1.0 - smoothstep(0.55, 1.0, t)), isStreak);
        float shimmerPhase = fract(vPositionRel.x * 13.7 + vPositionRel.z * 7.3) * 6.2831853;
        float shimmer = mix(1.0, 0.78 + 0.22 * sin(t * 15.0 + shimmerPhase), step(4.0, vShape.y));
        float blurScale = 1.0 / (1.0 + vShape.y * 0.004);
        alpha = coverage * (radius / filterRadius) * vShape.z *
                mix(longFade, 1.0, opticalBlend) * shimmer * blurScale * vEffect.w;
    }

    if (alpha < 0.002)
        discard;

    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uSceneColor, 0));
    vec2 depthUv = uv + ViewParams.ge_taaJitter.xy * vec2(0.5, -0.5);
    float depth = textureLod(uDepth, depthUv, 0.0).r;
    vec2 ndc = vec2(depthUv.x * 2.0 - 1.0, 1.0 - depthUv.y * 2.0);
    vec4 sceneView = ViewParams.ge_invProj * vec4(ndc, depth, 1.0);
    float sceneDistance = abs(sceneView.z / max(abs(sceneView.w), 1e-7));
    // Reverse-Z far (zero) is sky. Feather intersections with opaque geometry.
    // Splash rings use per-fragment view depth so they never bleed through foreground
    // spheres or the underside of canopies.
    if (depth > 0.000001)
    {
        float testDist = kind > 0.5 ? vFragViewDist : vShape.w;
        float lo = kind > 1.5 ? -0.025 : (kind > 0.5 ? -0.003 : 0.0);
        float hi = kind > 1.5 ? 0.055 : (kind > 0.5 ? 0.012 : 0.12);
        alpha *= smoothstep(lo, hi, sceneDistance - testDist);
    }
    if (alpha < 0.002)
        discard;

    vec3 toEye = normalize(ViewParams.ge_cameraPosRel.xyz - vPositionRel);
    vec3 radiance = kind > 2.5
                  ? ComputeSnowRadiance(toEye, kind > 3.5 ? 0.66 : 0.72, kind > 3.5 ? 0.38 : 0.35, vShape.y) * tone
                  : ComputeDropRadiance(toEye) * tone;

    if (kind > 1.5 && kind < 2.5)
    {
        // Refract the reflected scene across the advancing wave front.
        vec2 gradient = vCoord.x * across + vCoord.y * alongFlight;
        vec2 direction = gradient * inversesqrt(max(dot(gradient, gradient), 1e-8));
        float bend = clamp((length(vCoord) - 0.77) * 12.0, -1.0, 1.0);
        vec2 offset = direction * (bend * min(3.0, vShape.y * 1.6)) / vec2(textureSize(uSceneColor, 0));
        vec3 reflected = textureLod(uSceneColor, clamp(uv + offset, vec2(0.0), vec2(1.0)), 0.0).rgb;
        float coverage = min(0.85, alpha);
        oColor = vec4((reflected * (0.94 + 0.22 * bend) + radiance) * coverage, coverage);
        return;
    }
    if (kind < 0.5)
    {
        float lens = (1.0 - smoothstep(1.0, 3.5, vShape.w)) *
                     (1.0 - smoothstep(0.7, 3.5, blurPx)) * smoothstep(0.35, 1.15, vShape.x);
        if (lens > 0.0)
        {
            // A rounded head swept along the exposure. Bend toward the
            // opposite side of the drop and reject foreground silhouettes.
            float endOffset = vCoord.y - clamp(vCoord.y, 0.0, vShape.y);
            vec2 radial = (across * vCoord.x + alongFlight * endOffset) / filterRadius;
            float r2 = dot(radial, radial);
            lens *= 1.0 - smoothstep(0.9, 1.5, r2);
            radial *= inversesqrt(max(r2, 1.0));
            float cosine = sqrt(max(1.0 - r2, 0.0));
            float fresnel = 0.0204 + 0.9796 * pow(1.0 - cosine, 5.0);
            vec2 bend = radial * min(2.4 * filterRadius, 8.0) / vec2(textureSize(uSceneColor, 0));
            vec2 sampleUv = uv - bend;
            float bentDepth = textureLod(uDepth, depthUv - bend, 0.0).r;
            vec4 bentView = ViewParams.ge_invProj * vec4(ndc - bend * vec2(2.0, -2.0), bentDepth, 1.0);
            float behind = abs(bentView.z) - vShape.w * abs(bentView.w);
            if (behind > 0.0 && all(lessThan(abs(sampleUv - 0.5), vec2(0.5))))
            {
                vec3 refracted = textureLod(uSceneColor, sampleUv, 0.0).rgb;
                float replacement = min(alpha, 1.0) * lens * 0.46;
                radiance *= 1.0 + lens * (1.4 * fresnel - 0.25);
                if (RainLights.direction.w > 0.0)
                {
                    vec3 lateral = transpose(mat3(ViewParams.ge_viewRel)) * vec3(radial.x, -radial.y, 0.0);
                    vec3 normal = normalize(lateral + cosine * toEye);
                    float glint = max(dot(reflect(RainLights.direction.xyz, normal), toEye), 0.0);
                    radiance += RainLights.color.rgb * RainLights.direction.w * GE_PreExposure() *
                                (0.32 * lens * fresnel * pow(min(glint, 1.0), 24.0));
                }
                oColor = vec4(max(radiance, vec3(0.0)) * alpha + refracted * replacement, replacement);
                return;
            }
        }
    }
    oColor = vec4(max(radiance, vec3(0.0)) * alpha, 0.0);
}
