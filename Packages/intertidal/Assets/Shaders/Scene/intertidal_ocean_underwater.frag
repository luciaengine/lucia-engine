#version 450

// Fullscreen native underwater pass: Beer-Lambert absorption/scattering fog derived from
// Intertidal's look/light blocks, animated dual-layer sun-aligned caustics on submerged
// geometry, overhead Snell's window using Intertidal's sky_color, and waterline split.

layout(std140, set = 0, binding = 0) uniform IntertidalUnderwaterUBO
{
    mat4 uInvViewProjRel;
    vec4 uEyeRelTime;         // xyz = eyeRel, w = simTime
    vec4 uEyeWorldScale;      // xyz = eyeWorld, w = entityUniformScale
    vec4 uEntityOriginFog;    // xyz = entityOriginWorld, w = underwaterFogDensity
    vec4 uEntityInvRotQuat;   // xyzw = invEntityRot
    vec4 uViewportExposure;   // xy = viewportSize, z = exposure, w = openSeaWaveHeight
    vec4 uScatterClarity;     // xyz = scatter, w = waterClarity
    vec4 uAbsorbFog;          // xyz = absorb, w = underwaterFogDensity
    vec4 uSunDirPad;          // xyz = world Y-up sun dir
    vec4 uSunColorPad;        // xyz = sunColor
    vec4 uSkyLightPad;        // xyz = skyLight
    vec4 uSunInWaterPad;      // xyz = sunInWater
    vec4 uDuskGlowPad;        // xyz = duskGlow
    vec4 uSwell;
    vec4 uSurges[8];
    vec4 uChopWaves[12];
    vec4 uChopState[12];
} ubo;

layout(set = 0, binding = 1) uniform sampler2D ge_sceneDepthTex;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

const vec2 kWaveDir = vec2(-0.42, 0.907);
const float kWaveDepth = 0.28;
const vec2 kRefPoint = vec2(1.5, 0.15);

vec3 quatRotate(vec4 q, vec3 v)
{
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

float smoothRamp(float lo, float hi, float x)
{
    float t = clamp((x - lo) / (hi - lo), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

float hash21(vec2 p)
{
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.12);
    return fract(p.x * p.y);
}

float valueNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
        mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x),
        u.y);
}

float fbm(vec2 p)
{
    float v = 0.0;
    float a = 0.5;
    mat2 rot = mat2(0.8, 0.6, -0.6, 0.8);
    for (int i = 0; i < 4; ++i)
    {
        v += a * valueNoise(p);
        p = rot * p * 2.07;
        a *= 0.5;
    }
    return v;
}

vec3 skyColor(vec3 d)
{
    float height = max(d.y, 0.0);
    vec3 base = mix(vec3(0.42, 0.52, 0.62), vec3(0.13, 0.22, 0.36), smoothRamp(0.0, 0.7, height));
    float cloud = smoothRamp(-0.12, 0.38, (fbm(d.xz / (height + 0.25) * 1.3 + 4.0) - 0.5) * 1.6);

    vec3 sunDir = normalize(ubo.uSunDirPad.xyz);
    float towardsSun = max(dot(d, sunDir), 0.0);
    vec3 light = mix(base, vec3(0.86, 0.90, 0.95), 0.75 * cloud)
        + vec3(1.0, 0.92, 0.8) * (0.5 * pow(towardsSun, 24.0)) * ubo.uSunInWaterPad.xyz;

    float below = (d.y < 0.0) ? max(1.0 + d.y * 3.0, 0.12) : 1.0;
    return (light * ubo.uSkyLightPad.xyz + ubo.uDuskGlowPad.xyz * (pow(towardsSun, 5.0) * exp(-4.0 * height))) * below;
}

float causticLayer(vec2 uv, float t)
{
    float n1 = valueNoise(uv * 2.2 + vec2(t * 0.35, -t * 0.22));
    float n2 = valueNoise(uv * 3.7 + vec2(-t * 0.28, t * 0.31) + n1 * 1.4);
    float c = abs(sin((uv.x * 1.6 + n2 * 2.4) + t * 0.6) * sin((uv.y * 1.6 - n1 * 2.2) - t * 0.45));
    return pow(1.0 - c, 6.0);
}

float evalWaveHeight(vec2 ixy)
{
    float waveSpeed = sqrt(9.81 * kWaveDepth);
    float delay = dot(ixy - kRefPoint, kWaveDir) / waveSpeed;
    float swellScale = ubo.uSwell.z;
    float h = (0.016 * sin(ubo.uSwell.x - delay * 5.1) + 0.009 * sin(ubo.uSwell.y - delay * 8.3)) * swellScale;
    for (int i = 0; i < 8; ++i)
    {
        vec4 surge = ubo.uSurges[i];
        if (surge.y == 0.0)
            continue;
        float since = surge.x - delay;
        float dur = max(surge.z, 1e-3);
        vec3 scaled = clamp(
            vec3(since / dur, (since + 2.6 * dur) / (1.5 * dur), (since - 3.0 * dur) / (1.6 * dur)),
            vec3(-20.0), vec3(20.0));
        vec3 sech = 1.0 / cosh(scaled);
        h += dot(vec3(1.0, -0.30, -0.15) * surge.y, sech * sech);
    }
    for (int i = 0; i < 12; ++i)
        h += ubo.uChopState[i].x * cos(dot(ubo.uChopWaves[i].xy, ixy) + ubo.uChopState[i].y);
    return h;
}

void main()
{
    vec2 ndcXY = vUV * 2.0 - 1.0;
    vec4 farClip = vec4(ndcXY.x, -ndcXY.y, 0.0001, 1.0);
    vec4 farRelH = ubo.uInvViewProjRel * farClip;
    if (abs(farRelH.w) < 1e-6)
        discard;
    vec3 rayDir = normalize(farRelH.xyz / farRelH.w - ubo.uEyeRelTime.xyz);

    float scale = max(ubo.uEyeWorldScale.w, 0.01);
    vec3 eyeW = ubo.uEyeWorldScale.xyz;
    vec3 probeW = eyeW + rayDir * 0.22;
    vec3 lp = quatRotate(ubo.uEntityInvRotQuat, probeW - ubo.uEntityOriginFog.xyz) / scale;
    float surfY = ubo.uEntityOriginFog.y + evalWaveHeight(vec2(1.038, 0.87) + lp.xz) * scale;

    float depthBelow = surfY - probeW.y;
    if (depthBelow <= -0.02)
        discard;

    float waterlineMask = smoothstep(-0.02, 0.03, depthBelow);
    float eyeDepth = max(surfY - eyeW.y, 0.0);

    // Retina-safe opaque scene depth UV lookup.
    ivec2 depthSize = textureSize(ge_sceneDepthTex, 0);
    vec2 depthUV = (depthSize.x > 1 && depthSize.y > 1)
        ? clamp(gl_FragCoord.xy / vec2(depthSize), vec2(0.0), vec2(1.0))
        : vUV;
    float sceneRevZ = texture(ge_sceneDepthTex, depthUV).r;
    float rayDist = 180.0;
    bool hitGeom = false;
    if (sceneRevZ > 0.00001)
    {
        vec4 sClip = vec4(ndcXY.x, -ndcXY.y, sceneRevZ, 1.0);
        vec4 sRelH = ubo.uInvViewProjRel * sClip;
        if (abs(sRelH.w) > 1e-6)
        {
            rayDist = length(sRelH.xyz / sRelH.w - ubo.uEyeRelTime.xyz);
            hitGeom = true;
        }
    }

    float clarity = max(ubo.uScatterClarity.w, 0.25);
    float fogDensity = max(ubo.uAbsorbFog.w, 0.005) / clarity;
    vec3 scatter = max(ubo.uScatterClarity.xyz, vec3(0.001));
    vec3 absorb = max(ubo.uAbsorbFog.xyz, vec3(0.05));
    vec3 skyLight = ubo.uSkyLightPad.xyz;
    vec3 sunInWater = ubo.uSunInWaterPad.xyz;
    vec3 sunColor = ubo.uSunColorPad.xyz;
    vec3 sunDir = normalize(ubo.uSunDirPad.xyz);

    // Beer-Lambert underwater fog color derived from Intertidal's scatter/absorb ratio.
    vec3 arriving = 0.42 * skyLight + 0.95 * sunInWater;
    vec3 fogColor = (scatter * 0.55 / absorb) * arriving * exp(-eyeDepth * 0.04);
    float fogAlpha = 1.0 - exp(-rayDist * fogDensity);

    vec3 outRadiance = fogColor;
    float outAlpha = clamp(fogAlpha, 0.0, 0.94);

    // Dual-layer animated caustics projected along sun direction onto submerged geometry.
    if (hitGeom && rayDist < 45.0)
    {
        vec3 hitW = eyeW + rayDir * rayDist;
        float t = ubo.uEyeRelTime.w;
        vec2 cUV = (hitW.xz - sunDir.xz * (hitW.y / max(sunDir.y, 0.2))) * 0.45;
        float c = (causticLayer(cUV, t) + causticLayer(cUV * 1.43 + vec2(3.1, 1.7), t * 1.15)) * 0.5;
        float cFade = exp(-rayDist * fogDensity * 1.35) * smoothstep(0.0, 1.2, max(surfY - hitW.y, 0.0));
        outRadiance += sunColor * (c * 0.14 * cFade);
        outAlpha = max(outAlpha, clamp(c * 0.22 * cFade, 0.0, 0.45));
    }

    // Overhead Snell's window (critical angle ~48.6 deg -> cos ~= 0.66) + TIR ripples.
    if (!hitGeom && rayDir.y > 0.05)
    {
        float snell = smoothstep(0.60, 0.72, rayDir.y);
        float t = ubo.uEyeRelTime.w;
        vec2 rippleUV = rayDir.xz / max(rayDir.y, 0.2) * 3.5;
        float rN = valueNoise(rippleUV + vec2(-t * 0.4, t * 0.55));
        vec3 windowColor = skyColor(rayDir) * exp(-eyeDepth * 0.08);
        outRadiance = mix(outRadiance, windowColor, snell * (0.65 + 0.35 * rN));
        outAlpha = max(outAlpha, 0.85 * snell);
    }

    // Soft bright meniscus highlight along the camera waterline split.
    float meniscus = exp(-pow(abs(depthBelow) * 45.0, 2.0)) * 0.32;
    outRadiance += (skyLight * 0.55 + sunInWater * 0.22) * meniscus;
    outAlpha = clamp(max(outAlpha, meniscus) * waterlineMask, 0.0, 0.96);

    outColor = vec4(max(outRadiance, vec3(0.0)) * ubo.uViewportExposure.z, outAlpha);
}
