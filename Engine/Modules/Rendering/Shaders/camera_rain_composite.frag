#version 450
// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Includes/compat_profile.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 1) uniform sampler2D uRainField;
layout(set = 0, binding = 2) uniform sampler2D uWipeMask;

layout(push_constant) uniform CameraRainCompositePC
{
    float time;
    float intensity;
    float refraction;
    float motionSpeed;
    float gravityDirX;
    float gravityDirY;
    float pitchUp;
    float opticalScale;
    float lensDefocus;
    float opacityRetention;
    float microSprayVis;
    float veilHaze;
    float apertureBlades;
    float apertureRoundness;
    float apertureRotRad;
    float anamorphicSqueeze;
} pc;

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

float Hash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123);
}

vec2 Hash2(vec2 p)
{
    return vec2(Hash(p + vec2(3.1, 17.7)), Hash(p + vec2(41.3, 9.2)));
}

// One isotropic layer of ultra-fine lens-locked micro-spray beads cleared by sliding tracks.
// Returns xy = outward hemispherical dome vector matching camera_rain_field.frag, z = mask.
vec3 MicroSprayLayer(vec2 uv, vec2 centerIso, float cellSize, float seed, float spawnChance, float minR, float maxR, float wipe)
{
    // Anchor micro-spray lattice to the viewport center so focal-length zoom expands radially instead of drifting from top-left.
    vec2 p = (uv - centerIso) / cellSize;
    vec2 cell = floor(p);
    vec2 f = p - cell;
    float h = Hash(cell + vec2(seed, seed * 2.13));
    if (h > spawnChance)
        return vec3(0.0);

    vec2 anchor = 0.22 + 0.56 * Hash2(cell + vec2(seed * 1.7 + 3.1, seed * 0.9 + 11.7));
    vec2 q = f - anchor;
    float r = mix(minR, maxR, Hash(cell + seed + 31.3));
    float d = length(q) / r;
    if (d >= 1.15)
        return vec3(0.0);
    float mask = (1.0 - smoothstep(0.62, 1.12, d)) * wipe * 0.68;
    vec2 dome = (q / max(r, 1e-4)) * mask;
    return vec3(dome, mask);
}

vec3 FineMicroSpray(vec2 uv, float aspect, float intensity, float wipe, float upExpose, float opticalScale)
{
    if (intensity <= 0.10 || wipe <= 0.02)
        return vec3(0.0);

    vec2 centered = (vUV - 0.5) * vec2(aspect, 1.0) * 2.0;
    float edgeBias = mix(mix(0.35, 0.90, upExpose), 1.0, smoothstep(0.14, 1.12, length(centered)));
    float chance = clamp(smoothstep(0.10, 0.92, intensity) * edgeBias * (1.0 + 0.45 * upExpose), 0.0, 1.0);
    float s = clamp(opticalScale, 0.20, 4.5);
    vec2 centerIso = vec2(aspect * 0.5, 0.5);

    vec3 l0 = MicroSprayLayer(uv, centerIso, 0.027 * s, 7.3, chance * 0.44, 0.070, 0.135, wipe);
    vec3 l1 = MicroSprayLayer(uv, centerIso, 0.016 * s, 29.1, chance * 0.42, 0.068, 0.130, wipe);
    vec3 l2 = MicroSprayLayer(uv, centerIso, 0.010 * s, 61.7, chance * 0.36, 0.065, 0.125, wipe);
    vec3 outSpray = l0;
    if (l1.z > outSpray.z)
        outSpray = l1;
    if (l2.z > outSpray.z)
        outSpray = l2;
    return outSpray;
}

void main()
{
    vec2 size = vec2(textureSize(uSceneColor, 0));
    vec2 uvStep = 1.0 / max(size, vec2(1.0));
    vec2 minUv = 0.5 * uvStep;
    vec2 maxUv = 1.0 - 0.5 * uvStep;

    float intensity = clamp(pc.intensity, 0.0, 1.0);
    vec3 baseColor = GE_TAP_LOD0(uSceneColor, vUV).rgb;
    if (intensity <= 0.001)
    {
        oColor = vec4(baseColor, 1.0);
        return;
    }

    float defocus = clamp(pc.lensDefocus, 0.0, 1.0);
    float squeezeY = 1.0 / clamp(pc.anamorphicSqueeze, 1.0, 4.0);
    float aspect = size.x / max(size.y, 1.0);
    vec2 isoUv = vUV * vec2(aspect, 1.0);

    vec4 field = GE_TAP_LOD0(uRainField, vUV);
    float H = field.a;
    float wipe = GE_TAP_LOD0(uWipeMask, vUV).r;

    float upExpose = clamp(pc.pitchUp, 0.0, 1.0);
    // Subtle camera-lens wet film wiped razor-sharp by sliding tracks, plus front-element veiling glare under defocus.
    float edgeFactor = smoothstep(0.10, 1.15, length((vUV - 0.5) * vec2(aspect, 1.0) * 2.0));
    float mistAmt = intensity * wipe * mix(mix(0.28, 0.62, upExpose), 0.90, edgeFactor);
    float veil = clamp(pc.veilHaze, 0.0, 0.25) * intensity * (0.45 + 0.55 * wipe);
    vec3 bgColor = baseColor;
    if (mistAmt > 0.01 || veil > 0.005)
    {
        float mistRadiusPx = (mix(1.4, 4.2, mistAmt) + veil * 48.0) * (size.y / 1080.0);
        vec3 mistBlur = vec3(0.0);
        const float kGoldenAngle = 2.39996323;
        for (int i = 0; i < 8; ++i)
        {
            float fi = float(i);
            float rad = sqrt((fi + 0.5) / 8.0) * mistRadiusPx;
            float theta = fi * kGoldenAngle;
            vec2 tapUv = clamp(vUV + vec2(cos(theta), sin(theta)) * rad * uvStep, minUv, maxUv);
            mistBlur += GE_TAP_LOD0(uSceneColor, tapUv).rgb;
        }
        mistBlur *= (1.0 / 8.0);
        float blendAmt = clamp(mistAmt * 0.72 + veil * 0.85, 0.0, 0.85);
        bgColor = mix(baseColor, mistBlur, blendAmt);
        if (veil > 0.005)
            bgColor += mistBlur * (veil * 0.14);
    }

    float rimSignal = clamp(field.b / max(H, 1e-4), 0.15, 1.0);
    float edgeSoft = mix(0.025, 0.065, rimSignal);
    float crispMask = smoothstep(0.32 - edgeSoft, 0.32 + edgeSoft, H);
    float bokehMask = (1.0 - exp(-H * mix(2.4, 1.45, defocus))) * clamp(pc.opacityRetention, 0.14, 1.0);
    float bokehMode = smoothstep(0.06, 0.32, defocus);
    float dropMask = mix(crispMask, bokehMask, bokehMode);

    vec3 spray = FineMicroSpray(isoUv, aspect, intensity, wipe * (1.0 - smoothstep(0.16, 0.34, H)), upExpose, pc.opticalScale);
    spray.z *= clamp(pc.microSprayVis, 0.0, 1.0);
    float totalMask = clamp(max(dropMask, spray.z), 0.0, 1.0);
    if (totalMask <= 0.003)
    {
        oColor = vec4(bgColor, 1.0);
        return;
    }

    // Normalized bounded outward dome vector: overlapping metaballs blend seamlessly with zero spike.
    vec2 dropDome = (H > 1e-4) ? (field.rg / H) : vec2(0.0);
    dropDome = clamp(dropDome, vec2(-1.0), vec2(1.0));
    vec2 dome = mix(spray.xy, dropDome, dropMask);

    // Outward dome -> negative UV shift samples across drop center for true convex inverting lenslet refraction.
    float refrScale = pc.refraction * mix(0.012, 0.048, dropMask * rimSignal + (1.0 - dropMask) * 0.12) * mix(1.0, 0.65, defocus);
    vec2 refrShift = dome * refrScale * vec2(squeezeY / aspect, 1.0);
    vec2 refrUv = clamp(vUV - refrShift, minUv, maxUv);

    // Crisp jewel-like interior on wide/macro focus; 12-tap aperture-shaped bokeh blur + chromatic fringe when defocused.
    float softRadiusPx = (mix(0.30, 1.05, rimSignal) + defocus * mix(6.0, 18.0, rimSignal)) * (size.y / 1080.0);
    vec3 refrColor = GE_TAP_LOD0(uSceneColor, refrUv).rgb;
    if (defocus > 0.04)
    {
        const float kGoldenAngle = 2.39996323;
        for (int i = 0; i < 12; ++i)
        {
            float fi = float(i);
            float rNorm = sqrt((fi + 0.5) / 12.0);
            float theta = fi * kGoldenAngle;
            float iris = ApertureShapeScale(theta, pc.apertureBlades, pc.apertureRoundness, pc.apertureRotRad);
            vec2 offsetPx = vec2(cos(theta), sin(theta)) * (rNorm * softRadiusPx * iris);
            offsetPx.x *= squeezeY;
            refrColor += GE_TAP_LOD0(uSceneColor, clamp(refrUv + offsetPx * uvStep, minUv, maxUv)).rgb;
        }
        refrColor *= (1.0 / 13.0);
        // Delicate longitudinal chromatic fringe along the refracted dome vector.
        vec2 chromaOffset = dome * (defocus * 0.0022 * refrScale) * vec2(1.0 / aspect, 1.0);
        refrColor.r = mix(refrColor.r, GE_TAP_LOD0(uSceneColor, clamp(refrUv - chromaOffset, minUv, maxUv)).r, 0.45);
        refrColor.b = mix(refrColor.b, GE_TAP_LOD0(uSceneColor, clamp(refrUv + chromaOffset, minUv, maxUv)).b, 0.45);
    }
    else
    {
        refrColor += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2( softRadiusPx,  softRadiusPx) * uvStep, minUv, maxUv)).rgb;
        refrColor += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2(-softRadiusPx,  softRadiusPx) * uvStep, minUv, maxUv)).rgb;
        refrColor += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2( softRadiusPx, -softRadiusPx) * uvStep, minUv, maxUv)).rgb;
        refrColor += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2(-softRadiusPx, -softRadiusPx) * uvStep, minUv, maxUv)).rgb;
        refrColor *= 0.2;
    }

    // Purely translucent glassy water shading anchored to world-up (-gravityDir), zero subtractive black shadows.
    vec2 gravDir = vec2(pc.gravityDirX, pc.gravityDirY);
    float gravLen = length(gravDir);
    gravDir = (gravLen > 1e-4) ? (gravDir / gravLen) : vec2(0.0, 1.0);
    vec2 skyUp = -gravDir;
    vec2 lightDir2D = normalize(skyUp + vec2(-0.30 * gravDir.y, 0.30 * gravDir.x));

    vec3 N = normalize(vec3(dome * 1.45, 1.0));
    vec3 lightDir3D = normalize(vec3(lightDir2D * 0.65, 1.0));
    vec3 halfDir = normalize(lightDir3D + vec3(0.0, 0.0, 1.0));
    float lambert = clamp(dot(lightDir3D, N), 0.0, 1.0);
    float specExp = mix(96.0, 14.0, defocus);
    float spec = pow(max(dot(N, halfDir), 0.0), specExp) * (1.0 - bokehMode * 0.82);
    float fresnel = pow(clamp(1.0 - N.z, 0.0, 1.0), mix(2.8, 2.2, defocus));
    float caustic = pow(clamp(dot(dome, gravDir), 0.0, 1.0), 1.8) * mix(0.14, 0.06, defocus);

    vec3 skyTint = GE_TAP_LOD0(uSceneColor, clamp(vUV + skyUp * 0.08, minUv, maxUv)).rgb;
    vec3 envGlow = max(skyTint, vec3(0.14, 0.17, 0.22));
    float refrLuma = dot(refrColor, vec3(0.2126, 0.7152, 0.0722));
    float rimAccent = mix(1.0, 0.75 + 0.65 * rimSignal, bokehMode);
    float brightBoost = smoothstep(0.35, 1.0, refrLuma) * bokehMode * mix(0.24, 0.10, smoothstep(0.5, 1.0, defocus)) * rimAccent;

    vec3 dropColor = refrColor * mix(0.94, 1.10, lambert) * (1.0 + brightBoost);
    dropColor = mix(dropColor, envGlow, fresnel * mix(0.28, 0.14, defocus));
    dropColor += envGlow * (caustic * mix(0.35, 1.0, clamp(refrLuma + 0.25, 0.0, 1.0)));
    dropColor += mix(vec3(1.0), envGlow, 0.35) * (spec * mix(0.14, 0.36, clamp(refrLuma + 0.15, 0.0, 1.0)));
    float anamorphicAmt = smoothstep(1.05, 2.0, clamp(pc.anamorphicSqueeze, 1.0, 4.0));
    if (anamorphicAmt > 0.01)
    {
        float horizBand = exp(-dome.y * dome.y * 18.0) * (1.0 - abs(dome.x) * 0.35);
        float glint = pow(max(spec, 0.0), 0.7) * horizBand * anamorphicAmt * 0.22 * (1.0 - bokehMode * 0.45);
        vec3 anamorphicTint = mix(envGlow, vec3(0.55, 0.78, 1.0), 0.35);
        dropColor += anamorphicTint * glint;
    }

    oColor = vec4(mix(bgColor, dropColor, totalMask), 1.0);
}
