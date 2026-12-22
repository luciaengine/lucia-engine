#version 450
// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Includes/compat_profile.glsl"

layout(push_constant) uniform CameraRainFieldPC
{
    float aspect;
    uint dropCount;
    float splashBias;
    float cocRadius;
    float defocus;
    float apertureBlades;
    float apertureRoundness;
    float apertureRotRad;
    float anamorphicSqueeze;
    float catsEyeStrength;
    float wideCornerStretch;
    float pad1;
} pc;

layout(location = 0) in vec2 vLocal;
layout(location = 1) flat in vec4 vParams; // xy = dir, z = sizeNorm, w = age
layout(location = 2) flat in vec2 vSplash; // x = splashBias, y = seed
layout(location = 3) flat in vec4 vOptics; // x = blurFrac, y = energyWeight, zw = centerUV
layout(location = 4) in vec2 vScreenLocal;
layout(location = 0) out vec4 oField;

float ApertureShapeScale(float theta, float blades, float roundness, float rotRad)
{
    float n = clamp(blades, 3.0, 12.0);
    float r = clamp(roundness, 0.0, 1.0);
    if (r >= 0.995)
        return 1.0;
    float sector = 6.2831853 / n;
    float halfSector = 0.5 * sector;
    float a = mod(theta - rotRad + halfSector, sector) - halfSector;
    float poly = cos(halfSector) / max(cos(a), 0.15);
    return mix(poly, 1.0, r);
}

void main()
{
    vec2 dir = vParams.xy;
    float sizeNorm = clamp(vParams.z, 0.15, 1.0);
    float age = vParams.w;
    float splashBias = vSplash.x;
    float seed = vSplash.y;
    float blurFrac = clamp(vOptics.x, 0.0, 1.0);
    float energyWeight = clamp(vOptics.y, 0.0, 1.0);
    float bokehMix = smoothstep(0.08, 0.52, blurFrac);

    // 1. Crisp front-element teardrop silhouette (used when focused close to the glass).
    float sharpH = 0.0;
    vec2 sharpDomeScreen = vec2(0.0);
    if (bokehMix < 0.999)
    {
        float splashT = clamp(age / 0.24, 0.0, 1.0);
        float splashEnv = (1.0 - splashT) * (1.0 - splashT) * splashBias;

        float rearFactor = clamp(-vLocal.y, 0.0, 1.0);
        float widthScale = 1.0 - 0.18 * rearFactor * rearFactor;
        vec2 q = vec2(vLocal.x / max(widthScale, 0.72), vLocal.y);

        float angle = atan(q.y, q.x);
        float phase = seed * 6.2831853;
        float starLobes = 0.22 * sin(angle * 5.0 + phase) +
                          0.15 * cos(angle * 7.0 - phase * 1.7) +
                          0.10 * sin(angle * 9.0 + phase * 2.3);
        float wobble = 1.0 + 0.055 * sin(angle * 2.0 + age * 0.7) + 0.03 * cos(angle * 3.0 - age * 0.4) +
                       splashEnv * (0.28 + starLobes);
        vec2 qCore = q / max(wobble, 0.55);

        float r2Core = dot(qCore, qCore);
        float coreH = (r2Core < 1.0) ? ((1.0 - r2Core) * (1.0 - r2Core)) : 0.0;

        float ringH = 0.0;
        vec2 ringDomeLocal = vec2(0.0);
        if (splashEnv > 0.02)
        {
            float rLen = length(q);
            float ringRadius = mix(0.65, 1.70, sqrt(splashT));
            float ringAngleMod = 1.0 + 0.16 * sin(angle * 6.0 + phase * 1.3) + 0.10 * cos(angle * 10.0 - phase);
            float dr = (rLen - ringRadius * ringAngleMod) / 0.18;
            float ringProfile = exp(-dr * dr);
            float arcBreak = smoothstep(-0.35, 0.45, sin(angle * 5.0 + phase) * 0.6 + cos(angle * 8.0 - phase * 1.4) * 0.4);
            ringH = ringProfile * (0.45 + 0.55 * arcBreak) * splashEnv * 0.62;
            vec2 radialDir = (rLen > 1e-4) ? (q / rLen) : vec2(0.0, 1.0);
            ringDomeLocal = radialDir * clamp(dr * 0.85, -1.0, 1.0);
        }

        sharpH = coreH + ringH;
        vec2 domeLocal = (qCore * coreH + ringDomeLocal * ringH) / max(sharpH, 1e-4);
        vec2 perp = vec2(-dir.y, dir.x);
        sharpDomeScreen = perp * domeLocal.x + dir * domeLocal.y;
    }

    // 2. Analytic aperture-shaped bokeh disc / telephoto halo (true front-element out-of-focus PSF).
    float bokehH = 0.0;
    float saRim = 0.0;
    float rBokeh = 0.0;
    float teleT = smoothstep(0.45, 0.95, clamp(pc.defocus, 0.0, 1.0));
    if (bokehMix > 0.001)
    {
        float sAngle = atan(vScreenLocal.y, vScreenLocal.x);
        float irisScale = ApertureShapeScale(sAngle, pc.apertureBlades, pc.apertureRoundness, pc.apertureRotRad);
        rBokeh = length(vScreenLocal) / max(irisScale, 0.25);

        vec2 fromCenter = vOptics.zw - vec2(0.5);
        float cornerDist = length(fromCenter);
        float catsMask = 1.0;
        if (pc.catsEyeStrength > 0.01 && cornerDist > 0.02)
        {
            vec2 radDir = fromCenter / cornerDist;
            vec2 shifted = vScreenLocal + radDir * (pc.catsEyeStrength * cornerDist * 1.45);
            float rCat = length(shifted) / max(irisScale, 0.25);
            catsMask = 1.0 - smoothstep(0.84, 1.08, rCat);
        }

        float discProfile = 1.0 - smoothstep(0.82, 1.04, rBokeh);
        saRim = smoothstep(0.58, 0.88, rBokeh) * (1.0 - smoothstep(0.88, 1.05, rBokeh));
        float teleGlow = pow(clamp(1.0 - rBokeh / 1.15, 0.0, 1.0), 1.65);
        bokehH = mix(discProfile * (0.85 + 0.35 * saRim), teleGlow, teleT) * catsMask;
    }

    float h = mix(sharpH, bokehH, bokehMix) * energyWeight;
    if (h <= 0.0015)
        discard;

    vec2 bokehDome = normalize(vScreenLocal + vec2(1e-5)) * clamp(rBokeh, 0.0, 1.0) * 0.45;
    vec2 domeScreen = mix(sharpDomeScreen, bokehDome, bokehMix);
    float rimEnergy = mix(sizeNorm, clamp(0.45 + saRim * 0.75 * (1.0 - teleT), 0.15, 1.0), bokehMix);

    oField = vec4(domeScreen * h * (1.0 - bokehMix * 0.65), h * rimEnergy, h);
}
