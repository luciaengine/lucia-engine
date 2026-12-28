#version 450

// Provenance: Adapted from dxu/wobble-fx/realistic-water (docs/pond.mjs,
// commit d5b1d662859a0cbd421bcb8e885ae4158655eb4d; successor to dxu/water-shader-lab
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu). Procedural hash functions from "Hash without Sine"
// by David Hoskins (Copyright (c) 2014 David Hoskins, MIT License).

#include "Includes/view_params.glsl"
#include "Includes/compat_profile.glsl"
#include "Includes/view_origin.glsl"
#include "Includes/sky_composite.glsl"

#define GE_EXPOSURE_HISTORY_BINDING 9
#define GE_EXPOSURE_HISTORY_NAME ExposureHistory
#include "Includes/exposure_history.glsl"

layout(set = 0, binding = 0) uniform sampler2D uWaveField;
layout(set = 0, binding = 1) uniform sampler2D uSceneColor;
layout(set = 0, binding = 2) uniform sampler2D uSceneDepth;
layout(set = 0, binding = 3) uniform sampler2D uPlanarReflection;
layout(set = 0, binding = 4) uniform sampler2DArrayShadow shadowMap;
layout(set = 0, binding = 5) uniform sampler2D uSkyBackdrop;
layout(set = 0, binding = 6) uniform sampler2D uWaveLight;
layout(set = 0, binding = 12) uniform sampler2D uPlanarReflectionDepth;

layout(set = 0, binding = 8, std140) uniform ShallowWaterParams
{
    mat4 MirrorViewProjRel;
    vec4 CenterYaw;
    vec4 ExtentsSin;
    vec4 GridShapeTime;
    vec4 Layers0;         // bed, depth, reflection, fresnel
    vec4 Layers1;         // wave, refraction, caustic, micro
    vec4 Layers2;         // glint, foam, spray, planarAvail
    vec4 AbsorptionPad;   // rgb = absorption, w = hasSunShadows
    vec4 HazeDarkPad;     // rgb = hazeDark, w = hasHeightFog
    vec4 HazeLightPad;    // rgb = hazeLight, w = bodyActive
    vec4 OpeningBluePad;  // rgb = openingBlue, w = 0
    vec4 BodyPosRadius;   // xyz = body world pos, w = radius
    vec4 SunDir;
    vec4 SunColor;
    vec4 SkyHorizon;
    vec4 SkyZenith;
    vec4 Swells[3];
    vec4 Winter;
    vec4 WaveLightParams; // xy = slantLocal, z = depth, w = waveLightAvail
    vec4 PlanarParams;    // x = planarDepthAvail
} uSW;

layout(set = 0, binding = 10, std140) uniform ShallowShadowData
{
    mat4 shadowVP[4];
    vec4 shadowSplits;
    vec4 shadowParams;
};
#include "Ocean/ocean_sun_shadow.glsl"

layout(set = 0, binding = 11, std140) uniform ShallowHeightFogParamsBlock
{
#include "Includes/height_fog_params_fields.glsl"
} HeightFogParams;
#define GE_HEIGHT_FOG_BACKDROP uSkyBackdrop
#include "Includes/height_fog_term.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec3 vPosRel;
layout(location = 2) in vec2 vLocalXZ;
layout(location = 3) in vec3 vWaveData;
layout(location = 4) in float vEntrained;
layout(location = 5) in float vShoreFade;

layout(location = 0) out vec4 oColor;

float saturate(float x) { return clamp(x, 0.0, 1.0); }

vec2 SWHash(vec2 p)
{
    vec3 q = fract(p.xyx * vec3(0.1031, 0.11369, 0.13787));
    q += dot(q, q.yzx + 19.19);
    return fract((q.xx + q.yz) * q.zy);
}

float SWNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 s = smoothstep(0.0, 1.0, fract(p));
    float a = SWHash(i).x;
    float b = SWHash(i + vec2(1.0, 0.0)).x;
    float c = SWHash(i + vec2(0.0, 1.0)).x;
    float d = SWHash(i + vec2(1.0, 1.0)).x;
    return mix(mix(a, b, s.x), mix(c, d, s.x), s.y);
}

float SWCaustic(vec2 p, float t)
{
    vec2 g = floor(p);
    vec2 w = fract(p);
    float a = 8.0;
    float b = 8.0;
    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec2 cell = vec2(float(i), float(j));
            vec2 phase = 6.2831853 * SWHash(g + cell);
            vec2 d = cell + 0.5 + 0.382 * sin(phase + t * 0.63) - w;
            float l = dot(d, d);
            b = min(b, max(a, l));
            a = min(a, l);
        }
    }
    float h = sqrt(b) - sqrt(a);
    return exp(-24.0 * h) + 0.36 * exp(-6.0 * h);
}

// Reconstruct origin-relative position from reverse-Z raw depth (negative viewport height).
vec3 ReconstructPosRel(vec2 uv, float rawDepth)
{
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - 2.0 * uv.y);
    vec4 viewP = ge_invProj * vec4(ndc, rawDepth, 1.0);
    viewP.xyz /= max(abs(viewP.w), 1.0e-20);
    return (ge_invViewRel * vec4(viewP.xyz, 1.0)).xyz;
}

vec2 ProjectRelToScreenUV(vec3 posRel)
{
    vec4 clip = ge_proj * (ge_viewRel * vec4(posRel, 1.0));
    vec2 ndc = clip.xy / max(abs(clip.w), 1.0e-6);
    return vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
}

vec2 ProjectRelToMirrorUV(vec3 posRel)
{
    // Mirror capture flips viewport Y to preserve winding, so V is not flipped.
    vec4 clip = uSW.MirrorViewProjRel * vec4(posRel, 1.0);
    return (clip.xy / max(abs(clip.w), 1.0e-6)) * 0.5 + 0.5;
}

vec3 SampleShallowWaterEnvSky(vec3 dirWS, float viewExp)
{
    float mode = uSW.OpeningBluePad.w;
    if (mode > 1.5)
        return GE_TAP_LOD0(uSkyBackdrop, GE_SkyDirToHdriUv(dirWS)).rgb * viewExp;
    if (mode > 0.5)
        return GE_TAP_LOD0(uSkyBackdrop, GE_SkyDirToViewLutUv(dirWS)).rgb * viewExp;
    return mix(uSW.SkyHorizon.rgb * viewExp, uSW.SkyZenith.rgb * viewExp,
               pow(saturate(max(dirWS.y, 0.0)), 0.65));
}

vec3 SoftCompressHighlights(vec3 col, float knee, float slope)
{
    vec3 excess = max(col - vec3(knee), vec3(0.0));
    return min(col, vec3(knee)) + excess / (vec3(1.0) + excess * slope);
}

#include "Includes/winter_ice.glsl"

void main()
{
    // Compute derivatives in uniform control flow before any discard (WGSL/Metal compliance).
    vec3 bodyRel = uSW.BodyPosRadius.xyz - GE_ViewOrigin();
    vec3 fromBody = vPosRel - bodyRel;
    float bodyRadius = max(uSW.BodyPosRadius.w, 0.01);
    float bodyActive = uSW.HazeLightPad.w;
    float gap = length(fromBody) - bodyRadius;
    float fwGap = fwidth(gap);

    vec2 centered = vUv * 2.0 - 1.0;
    float bd = (uSW.GridShapeTime.y > 0.5)
        ? max(abs(centered.x), abs(centered.y))
        : length(centered);
    if (bd >= 1.0)
        discard;
    float feather = max(0.002, uSW.ExtentsSin.w);
    float edgeMask = 1.0 - smoothstep(max(0.0, 1.0 - feather), 1.0, bd);
    if (edgeMask <= 0.001)
        discard;

    float bedLayer = uSW.Layers0.x;
    float depthLayer = uSW.Layers0.y;
    float reflectionLayer = uSW.Layers0.z;
    float fresnelLayer = uSW.Layers0.w;
    float waveLayer = uSW.Layers1.x;
    float refractionLayer = uSW.Layers1.y;
    float causticLayer = uSW.Layers1.z;
    float microLayer = uSW.Layers1.w;
    float glintLayer = uSW.Layers2.x;
    float foamLayer = uSW.Layers2.y;
    float planarAvail = uSW.Layers2.w;

    vec2 uv = clamp(gl_FragCoord.xy * ge_screenSize.zw, vec2(0.001), vec2(0.999));
    float preExp = max(GE_PreExposure(), 1.0e-6);
    float viewExp = max(GE_ResolveExposureScale(ge_exposureParams.x, int(ge_exposureParams.y), ExposureHistory.exposureScale), 1.0e-6);
    float toDisplay = viewExp / preExp;
    float fromDisplay = preExp / viewExp;
    vec3 eyeRel = ge_cameraPosRel.xyz;
    vec3 toFrag = vPosRel - eyeRel;
    float viewDist = length(toFrag);
    vec3 ray = toFrag / max(viewDist, 1.0e-5);

    float baseRaw = GE_TAP_LOD0(uSceneDepth, uv).r;
    bool haveBed = baseRaw > 1.0e-6;
    vec3 endRel = haveBed ? ReconstructPosRel(uv, baseRaw) : (vPosRel + ray * 6.0);

    vec2 x = vLocalXZ;
    float h = vWaveData.x;
    float t = uSW.GridShapeTime.z;
    vec2 gradLocal = vWaveData.yz;
    float bubbles = saturate(vEntrained);

    vec2 wind = vec2(SWNoise(x * vec2(4.5, 9.1) + t * vec2(0.19, -0.65)),
                     SWNoise(x * vec2(8.0, 6.1) - t * vec2(-0.34, 0.5))) - 0.5;
    vec2 detail = vec2(SWNoise(x * vec2(13.0, 26.0) + 0.72 * t),
                       SWNoise(x * vec2(27.0, 49.0) - 0.62 * t)) - 0.5;
    vec2 slopeLocal = gradLocal + 0.067 * wind + 0.026 * detail;
    if (microLayer < 1.0)
        slopeLocal = mix(gradLocal, slopeLocal, microLayer);
    vec2 rough = vec2(SWNoise(x * 63.0 + t * 1.28), SWNoise(x * 48.0 - t * 1.16)) - 0.5;
    slopeLocal += rough * 0.39 * bubbles * foamLayer;

    // Rotate local slope to world XZ.
    float cYaw = uSW.CenterYaw.w;
    float sYaw = uSW.ExtentsSin.z;
    vec2 slope = vec2(cYaw * slopeLocal.x - sYaw * slopeLocal.y,
                      sYaw * slopeLocal.x + cYaw * slopeLocal.y);
    float slopeMag = length(gradLocal);

    // Narrow capillary meniscus around the primary floating body.
    float meniscus = 0.0;
    if (bodyActive > 0.5)
    {
        const float capillaryWidth = 0.005;
        float width = capillaryWidth + 0.5 * fwGap;
        meniscus = (capillaryWidth / width) * exp(-abs(gap) / width) * microLayer;
        slope -= 0.30 * meniscus * (fromBody.xz / bodyRadius);
    }

    vec3 N = normalize(vec3(-slope.x, 1.0, -slope.y));
    if (dot(N, ray) > 0.0)
        N = normalize(mix(N, -ray, 0.55));
    float angle = max(0.0, -dot(ray, N));
    float fresnel = 0.021 + 0.8 * pow(1.0 - angle, 4.0) * fresnelLayer;

    vec3 reflectedRay = reflect(ray, N);
    vec3 bend = reflectedRay - reflect(ray, vec3(0.0, 1.0, 0.0));
    float z = length(endRel - vPosRel);

    vec3 skySample = SampleShallowWaterEnvSky(reflectedRay, viewExp);
    vec3 envSky = mix(vec3(0.004, 0.043, 0.046), min(skySample, vec3(3.0)), smoothstep(-0.17, 0.25, reflectedRay.y));
    vec3 reflection = envSky;

    if (planarAvail > 0.5)
    {
        float waterRelY = uSW.CenterYaw.y - GE_ViewOrigin().y;
        vec3 calmPosRel = vec3(vPosRel.x, waterRelY, vPosRel.z);
        vec2 calmUV = ProjectRelToMirrorUV(calmPosRel);
        vec2 ruv = ProjectRelToMirrorUV(calmPosRel + bend * viewDist * 0.182 * waveLayer);
        float border = min(min(ruv.x, ruv.y), min(1.0 - ruv.x, 1.0 - ruv.y));
        ruv = mix(calmUV, ruv, 0.38 + 0.62 * smoothstep(0.0, 0.06, border));
        ruv = clamp(mix(calmUV, ruv, smoothstep(0.012, 0.62, z)), 0.002, 0.998);
        if (uSW.PlanarParams.x > 0.5 && z < 1.15 && GE_TAP_LOD0(uPlanarReflectionDepth, ruv).r <= 1.0e-5)
            ruv = calmUV;
        vec4 planarSample = GE_TAP_LOD0(uPlanarReflection, ruv);
        if (planarSample.a < 0.01)
            planarSample = GE_TAP_LOD0(uPlanarReflection, clamp(calmUV, 0.002, 0.998));
        reflection = mix(envSky, planarSample.rgb * viewExp, saturate(planarSample.a));
        reflection = mix(reflection, envSky, smoothstep(0.18, 0.84, length(slope)) * 0.88 * waveLayer);
    }

    // Snell refraction of the underwater scene.
    vec3 refrRay = refract(ray, N, 0.752);
    vec3 baseRefr = refract(ray, vec3(0.0, 1.0, 0.0), 0.752);
    vec2 coord = ProjectRelToScreenUV(
        endRel + (refrRay - baseRefr) * min(1.4, z) * mix(1.21, 0.44, smoothstep(0.055, 0.57, length(slope))));
    if (refractionLayer < 1.0)
        coord = mix(uv, coord, refractionLayer);

    float coordInBounds = step(0.001, coord.x) * step(0.001, coord.y) *
                          step(coord.x, 0.999) * step(coord.y, 0.999);
    vec2 safeCoord = clamp(coord, vec2(0.001), vec2(0.999));
    float refrRaw = GE_TAP_LOD0(uSceneDepth, safeCoord).r;
    vec3 bottomRel = (refrRaw > 1.0e-6) ? ReconstructPosRel(safeCoord, refrRaw) : endRel;
    if (coordInBounds < 0.5 || refrRaw <= 1.0e-6 || bottomRel.y > vPosRel.y + 0.006)
    {
        safeCoord = uv;
        bottomRel = endRel;
        refrRaw = baseRaw;
    }

    vec3 sunDir = normalize(uSW.SunDir.xyz);
    vec3 sunRad = uSW.SunColor.rgb;
    float sunVis = (uSW.AbsorptionPad.w > 0.5) ? saturate(OceanSunVisibility(vPosRel)) : 1.0;

    vec3 bed = (refrRaw > 1.0e-6)
        ? (GE_TAP_LOD0(uSceneColor, safeCoord).rgb * toDisplay)
        : (uSW.HazeDarkPad.rgb * 1.4);

    float lengthInWater = min(length(vPosRel - bottomRel), 3.0);
    vec3 bottomWorld = bottomRel + GE_ViewOrigin();
    vec2 q = bottomWorld.xz + vec2(-0.38, -0.27) * (bottomWorld.y - uSW.CenterYaw.y);
    q += 0.088 * (vec2(SWNoise(3.7 * q - 0.2 * t), SWNoise(4.1 * q + 0.11 * t)) - 0.5) +
         0.037 * sin(q.yx * 8.0 + vec2(0.7, -0.54) * t) +
         0.012 * sin(q.yx * 16.0 - 0.56 * t);
    float shade = smoothstep(0.020, 0.34, dot(bed, vec3(0.25, 0.55, 0.2)));
    float shore = smoothstep(0.0, 0.42, lengthInWater);

    bed *= mix(vec3(1.0), vec3(1.14, 1.33, 1.32), depthLayer);
    if (causticLayer > 0.0)
    {
        float light = 1.0 + SWCaustic(q * 2.86 + vec2(0.052, -0.067) * t, t) * (0.32 + 0.9 * SWNoise(q * 2.0 + 0.19 * t));
        if (uSW.WaveLightParams.w > 0.5)
        {
            vec2 bottomRelXZ = bottomWorld.xz - uSW.CenterYaw.xz;
            vec2 bottomLocalXZ = vec2(cYaw * bottomRelXZ.x + sYaw * bottomRelXZ.y,
                                      -sYaw * bottomRelXZ.x + cYaw * bottomRelXZ.y);
            float bottomLocalY = bottomWorld.y - uSW.CenterYaw.y;
            vec2 entryLocal = bottomLocalXZ + uSW.WaveLightParams.xy * bottomLocalY;
            vec2 wlUv = entryLocal / max(2.0 * uSW.ExtentsSin.xy, vec2(1.0e-3)) + 0.5;
            float wl = GE_TAP_LOD0(uWaveLight, clamp(wlUv, vec2(0.001), vec2(0.999))).r;
            float depthFade = clamp(-bottomLocalY / max(uSW.WaveLightParams.z, 0.05), 0.0, 1.0);
            light *= mix(1.0, wl, waveLayer * depthFade);
        }
        bed *= 1.0 - 0.8 * max(0.0, 1.0 - light) * causticLayer * sunVis;
        bed += (bed + vec3(0.15, 0.26, 0.23)) * vec3(0.88, 1.78, 1.56) * max(0.0, light - 1.0) * (0.32 + 0.68 * shade) * shore * causticLayer * sunVis;
    }

    vec3 absorption = exp(-lengthInWater * uSW.AbsorptionPad.rgb);
    vec3 haze = mix(uSW.HazeDarkPad.rgb, uSW.HazeLightPad.rgb, 0.45 + 0.46 * SWNoise(0.68 * q));
    vec3 col = bed * absorption + haze * (1.0 - absorption);
    if (depthLayer < 1.0)
        col = mix(bed, col, depthLayer);

    if (bodyActive > 0.5)
    {
        float shadeBall = length(vPosRel.xz - bodyRel.xz - vec2(0.088, 0.067));
        float bodyHeight = (uSW.BodyPosRadius.y - uSW.CenterYaw.y);
        col *= mix(0.39 + 0.61 * smoothstep(0.089, 0.383, shadeBall), 1.0, smoothstep(0.13, 0.69, bodyHeight));
    }

    if (bedLayer < 1.0)
        col = mix(uSW.OpeningBluePad.rgb, col, bedLayer);

    float echo = 0.0;
    if (bodyActive > 0.5)
    {
        echo = 1.0 - smoothstep(0.185, 0.272, length(cross(bodyRel - vPosRel, reflectedRay)));
        echo *= step(0.0, dot(bodyRel - vPosRel, reflectedRay));
    }
    float reflectMix = saturate(fresnel + 0.082 + 0.25 * smoothstep(0.11, 0.68, slopeMag) +
                                0.25 * pow(1.0 - angle, 1.55) * fresnelLayer + 0.34 * echo);
    col = mix(col, reflection, reflectMix * mix(0.57, 1.0, shore) * reflectionLayer);

    float spec = max(0.0, dot(reflectedRay, sunDir));
    col *= 1.0 - 0.48 * meniscus;
    float glitter = SWNoise(x * 97.0 + t * 0.72);
    if (glintLayer > 0.0)
    {
        vec3 beforeGlints = col;
        vec3 sunTint = uSW.SunColor.rgb / max(max(sunRad.r, max(sunRad.g, sunRad.b)), 1.0e-4);
        col += vec3(0.86, 0.97, 1.0) * 0.34 * meniscus * (1.0 - meniscus) * pow(spec, 5.0) * sunVis;
        col += vec3(1.0, 0.88, 0.59) * (0.2 * pow(spec, 147.0) + 2.5 * pow(spec, 1540.0)) * sunTint * sunVis;
        col += vec3(0.93, 1.0, 0.94) * smoothstep(0.025, 0.41, slopeMag) * pow(spec, 58.0) * 0.77 * sunVis;
        col += vec3(1.09, 1.0, 0.78) *
               smoothstep(1.028, 1.14, glitter + 0.24 * min(1.0, length(slope)) + 0.104 * max(0.0, dot(N, sunDir))) *
               (0.025 + pow(spec, 31.0) * 2.6) * sunVis;
        if (glintLayer < 1.0)
            col = mix(beforeGlints, col, glintLayer);
    }

    float grain = SWNoise(x * 62.0 + 0.56 * t + 2.0 * detail);
    float fleck = SWNoise(x * 139.0 - 0.28 * t + 1.6 * rough);
    float wake = (bodyActive > 0.5) ? ((1.0 - smoothstep(0.03, 0.14, gap)) * smoothstep(0.04, 0.32, bubbles)) : 0.0;
    float steep = smoothstep(0.17, 0.91, slopeMag);
    float crest = steep * smoothstep(0.002, 0.068, h);
    float froth = bubbles * (0.38 + 0.36 * steep) + 0.11 * crest;
    float islands = smoothstep(0.76, 1.17, 0.30 * grain + 0.57 * fleck + 0.37 * glitter +
                                           detail.x * 0.26 + 0.15 * steep + 0.16 * wake);
    float foam = clamp((froth + 0.18 * wake) * islands, 0.0, 0.89);
    if (foamLayer > 0.0)
    {
        vec3 beforeFoam = col;
        col = mix(col, vec3(0.225, 0.391, 0.356), min(0.2, 0.091 * froth + 0.03 * crest));
        col += vec3(0.025, 0.063, 0.055) * crest * max(0.0, dot(N, sunDir)) * sunVis;
        col = mix(col, vec3(0.87, 1.02, 1.0), foam);
        if (foamLayer < 1.0)
            col = mix(beforeFoam, col, foamLayer);
    }

    if (uSW.Winter.w > 0.0)
    {
        float powder;
        vec3 ice = GE_IceColor(x, uSW.Winter.x * uSW.Winter.w, powder);
        float front = 0.5 + 0.47 * (SWNoise(x * 0.7) - 0.5) + 0.15 * (shore - 0.5);
        float frozen = smoothstep(front - 0.16, front + 0.16, uSW.Winter.w);
        vec3 reflected = SampleShallowWaterEnvSky(reflect(ray,vec3(0,1,0)), viewExp);
        float reflectionWeight = (1.0 - powder) * (0.07 + 0.62 * pow(1.0 - abs(ray.y), 5.0));
        vec3 incident = max(vec3(0.06), uSW.SkyZenith.rgb * viewExp * 0.45)
                      + sunRad * (viewExp * max(0.0,sunDir.y) * sunVis * 0.31831);
        col = mix(col, mix(ice * incident, reflected, reflectionWeight), frozen);
    }

    if (uSW.HazeDarkPad.w > 0.5)
    {
        vec3 fogScatter = vec3(0.0);
        float fogTransmittance = 1.0;
        GE_HeightFogSurface(eyeRel, ray, viewDist, uv, fogScatter, fogTransmittance);
        col = col * fogTransmittance + fogScatter * viewExp;
    }

    float waterContactAlpha = haveBed ? smoothstep(0.0, 0.025, z) : 1.0;
    float alpha = saturate(edgeMask * waterContactAlpha);
    vec3 finalDisplay = SoftCompressHighlights(max(col, vec3(0.0)), 1.5, 0.85);
    oColor = vec4(finalDisplay * fromDisplay, alpha);
}
