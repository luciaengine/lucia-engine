#version 450

// Native infinite ocean surface shader matching Intertidal's Beauty look (common.wgsl, view.wgsl,
// waterlook.wgsl, beauty.wgsl, shade.wgsl) seamlessly across every 3D pocket boundary:
// - Never cuts a hole beneath 3D pockets (zero sky bleed / zero grey halo)
// - Matches Intertidal's exact wave height, phase, and slope inside/around the pocket SDF
// - Bit-exact 3D gradient noise for clouds/sky reflections (including below-horizon darkening)
// - Drifting open-sea foam lace + wispy multi-scale shoreline contact foam

layout(std140, set = 0, binding = 0) uniform IntertidalOceanUBO
{
    mat4 uViewProjRel;
    mat4 uInvViewProjRel;
    vec4 uEyeRelTime;
    vec4 uEyeWorldScale;
    vec4 uEntityOriginHorizon;
    vec4 uEntityInvRotQuat;
    vec4 uGridParams;
    vec4 uViewportDepth;
    vec4 uScatterRipples;
    vec4 uAbsorbRefl;
    vec4 uFoamTintCover;
    vec4 uPaleTintPockets;
    vec4 uSunDirPad;
    vec4 uSunColorPad;
    vec4 uSkyLightPad;
    vec4 uSunInWaterPad;
    vec4 uDuskGlowPad;
    vec4 uSwell;
    vec4 uSurges[8];
    vec4 uChopWaves[12];
    vec4 uChopState[12];
    vec4 uPocketPosScale[4];
    vec4 uPocketInvRot[4];
    vec4 uPocketParams[4];
    vec4 uInteractorPosRad[16];
    vec4 uInteractorVel[16];
} ubo;

layout(set = 0, binding = 1) uniform sampler2D ge_sceneDepthTex;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vRelPos;
layout(location = 2) in vec2 vOceanLocalXY;
layout(location = 3) in float vWaveHeight;
layout(location = 4) in float vDistToCam;

layout(location = 0) out vec4 outColor;

const vec2 kWaveDir = vec2(-0.42, 0.907);
const float kWaveDepth = 0.28;
const vec2 kRefPoint = vec2(1.5, 0.15);

// Must match kFarSwells in IntertidalWaves.cpp for CPU buoyancy parity.
const int kFarSwellCount = 8;
const vec2 kFarDirs[8] = vec2[8](
    vec2(-0.420,  0.907),
    vec2(-0.766,  0.643),
    vec2( 0.139,  0.990),
    vec2(-0.940,  0.342),
    vec2( 0.574,  0.819),
    vec2(-0.174,  0.985),
    vec2( 0.866,  0.500),
    vec2(-0.643, -0.766)
);
const float kFarK[8]     = float[8](0.31, 0.47, 0.23, 0.69, 0.53, 0.89, 0.39, 0.61);
const float kFarAmp[8]   = float[8](0.0165, 0.01125, 0.0150, 0.0075, 0.00825, 0.00525, 0.00675, 0.0045);
const float kFarSpeed[8] = float[8](1.74, 1.42, 2.08, 1.18, 1.33, 1.05, 1.56, 1.25);
const float kFarPhase[8] = float[8](0.4, 1.9, 3.1, 4.7, 2.5, 5.3, 0.9, 3.8);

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

// Direct ports of Intertidal shared/common.wgsl 3D gradient noise & fbm.
uint hash3(int x, int y, int z)
{
    uint h = (uint(x) * 0x8da6b343u) ^ (uint(y) * 0xd8163841u) ^ (uint(z) * 0xcb1ab31fu);
    h ^= h >> 15u;
    h *= 0x2c1b3c6du;
    h ^= h >> 12u;
    h *= 0x297a2d39u;
    return h ^ (h >> 15u);
}

float latticeGradient(uint h, vec3 offset)
{
    vec3 g = vec3(uvec3(h & 1023u, (h >> 10u) & 1023u, (h >> 20u) & 1023u)) * (2.0 / 1023.0) - 1.0;
    return dot(g, offset);
}

float noise3(vec3 p)
{
    vec3 base = floor(p);
    ivec3 c = ivec3(base);
    vec3 f = p - base;
    vec3 fade = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

    float y0z0 = mix(
        latticeGradient(hash3(c.x, c.y, c.z), f),
        latticeGradient(hash3(c.x + 1, c.y, c.z), f - vec3(1.0, 0.0, 0.0)),
        fade.x);
    float y1z0 = mix(
        latticeGradient(hash3(c.x, c.y + 1, c.z), f - vec3(0.0, 1.0, 0.0)),
        latticeGradient(hash3(c.x + 1, c.y + 1, c.z), f - vec3(1.0, 1.0, 0.0)),
        fade.x);
    float y0z1 = mix(
        latticeGradient(hash3(c.x, c.y, c.z + 1), f - vec3(0.0, 0.0, 1.0)),
        latticeGradient(hash3(c.x + 1, c.y, c.z + 1), f - vec3(1.0, 0.0, 1.0)),
        fade.x);
    float y1z1 = mix(
        latticeGradient(hash3(c.x, c.y + 1, c.z + 1), f - vec3(0.0, 1.0, 1.0)),
        latticeGradient(hash3(c.x + 1, c.y + 1, c.z + 1), f - vec3(1.0, 1.0, 1.0)),
        fade.x);

    return 1.5 * mix(mix(y0z0, y1z0, fade.y), mix(y0z1, y1z1, fade.y), fade.z);
}

float fbm3(vec3 p0)
{
    vec3 p = p0;
    float amplitude = 0.5;
    float sum = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        sum += amplitude * noise3(p);
        p = p * 2.03 + vec3(17.3, 5.1, 9.7);
        amplitude *= 0.5;
    }
    return sum;
}

float hash21(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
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

float fbm2(vec2 p)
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

// Direct ports of Intertidal shared/view.wgsl and views/beauty.wgsl (Y-up).
float schlick(float cosine, float f0)
{
    float x = 1.0 - clamp(cosine, 0.0, 1.0);
    float x2 = x * x;
    return f0 + (1.0 - f0) * x2 * x2 * x;
}

float ggx(vec3 n, vec3 v, vec3 l, float alpha)
{
    vec3 h = normalize(v + l);
    float nDotH = max(dot(n, h), 0.0);
    float nDotL = max(dot(n, l), 0.0);
    float nDotV = max(dot(n, v), 0.02);

    float alpha2 = alpha * alpha;
    float d = nDotH * nDotH * (alpha2 - 1.0) + 1.0;

    float k = alpha * 0.5;
    return alpha2 / (3.14159265 * d * d) * nDotL / (4.0 * (nDotL * (1.0 - k) + k) * (nDotV * (1.0 - k) + k));
}

vec3 skyColor(vec3 d)
{
    float height = max(d.y, 0.0);
    vec3 base = mix(vec3(0.42, 0.52, 0.62), vec3(0.13, 0.22, 0.36), smoothRamp(0.0, 0.7, height));
    float cloud = smoothRamp(-0.12, 0.38, fbm3(vec3(d.xz / (height + 0.25), 0.0) * 1.3 + 4.0));

    vec3 sunDir = normalize(ubo.uSunDirPad.xyz);
    float towardsSun = max(dot(d, sunDir), 0.0);
    vec3 light = mix(base, vec3(0.86, 0.90, 0.95), 0.75 * cloud)
        + vec3(1.0, 0.92, 0.8) * (0.5 * pow(towardsSun, 24.0)) * ubo.uSunInWaterPad.xyz;

    float below = (d.y < 0.0) ? max(1.0 + d.y * 3.0, 0.12) : 1.0;
    return (light * ubo.uSkyLightPad.xyz + ubo.uDuskGlowPad.xyz * (pow(towardsSun, 5.0) * exp(-4.0 * height))) * below;
}

vec3 hazeColor(vec3 d)
{
    vec3 sunDir = normalize(ubo.uSunDirPad.xyz);
    float sunSide = 0.5 + 0.5 * dot(normalize(d.xz + 1e-5), normalize(sunDir.xz + 1e-5));
    return mix(vec3(0.52, 0.60, 0.67), vec3(0.66, 0.70, 0.73), sunSide) * ubo.uSkyLightPad.xyz
        + ubo.uDuskGlowPad.xyz * (sunSide * sunSide * sunSide * 0.7);
}

vec3 ambientLight(vec3 n)
{
    return ubo.uSkyLightPad.xyz * mix(vec3(0.10, 0.12, 0.13), vec3(0.44, 0.51, 0.60), 0.5 + 0.5 * n.y);
}

vec3 foamTint(float thickness)
{
    vec3 paleTint = ubo.uPaleTintPockets.xyz;
    vec3 inner = mix(
        max(vec3(0.13, 0.33, 0.37) + paleTint, vec3(0.03)),
        vec3(0.42, 0.57, 0.63) + paleTint * 0.4,
        smoothRamp(0.0, 0.5, thickness));
    return ubo.uFoamTintCover.xyz * mix(inner, vec3(0.68, 0.73, 0.77), smoothRamp(0.4, 1.0, thickness));
}

vec3 foamLight(vec3 n)
{
    vec3 sunDir = normalize(ubo.uSunDirPad.xyz);
    return ambientLight(n) * 0.95 + ubo.uSunColorPad.xyz * (max(dot(n, sunDir) + 0.02, 0.0) * 0.185);
}

// Signed distance outside the nearest active 3D pocket's rounded box (0 inside/on boundary).
float evalPocketOutsideDist(vec3 worldPos)
{
    int count = int(ubo.uPaleTintPockets.w + 0.5);
    if (count <= 0)
        return 100.0;
    float minDist = 100.0;
    for (int i = 0; i < 4; ++i)
    {
        if (i >= count || ubo.uPocketParams[i].w < 0.5)
            continue;
        float sc = max(ubo.uPocketPosScale[i].w, 0.01);
        vec3 lp = quatRotate(ubo.uPocketInvRot[i], worldPos - ubo.uPocketPosScale[i].xyz) / sc;
        vec2 ixy = vec2(1.038, 0.87) + lp.xz;
        vec2 q = abs(ixy - vec2(1.038, 0.885)) - (vec2(0.94, 0.76) - vec2(0.28));
        float roundedSdf = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - 0.28;
        minDist = min(minDist, max(roundedSdf, 0.0));
    }
    return minDist;
}

float evalPocketCoreSuppression(vec3 worldPos)
{
    int count = int(ubo.uPaleTintPockets.w + 0.5);
    if (count <= 0)
        return 0.0;
    float suppress = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        if (i >= count || ubo.uPocketParams[i].w < 0.5)
            continue;
        float sc = max(ubo.uPocketPosScale[i].w, 0.01);
        vec3 lp = quatRotate(ubo.uPocketInvRot[i], worldPos - ubo.uPocketPosScale[i].xyz) / sc;
        vec2 ixy = vec2(1.038, 0.87) + lp.xz;
        vec2 q = abs(ixy - vec2(1.038, 0.885)) - (vec2(0.94, 0.76) - vec2(0.28));
        float roundedSdf = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - 0.28;
        float edgeDist = -roundedSdf;
        float feather = max(ubo.uPocketParams[i].x, 0.24);
        suppress = max(suppress, smoothstep(0.08, feather * 0.85, edgeDist));
    }
    return suppress;
}

vec2 evalWaveGrad(vec2 ixy, float farBlend, float footprint)
{
    float waveSpeed = sqrt(9.81 * kWaveDepth);
    float delay = dot(ixy - kRefPoint, kWaveDir) / waveSpeed;
    float swellScale = ubo.uSwell.z;

    float phaseA = ubo.uSwell.x - delay * 5.1;
    float phaseB = ubo.uSwell.y - delay * 8.3;
    float longAtten = 1.0 / (1.0 + pow(0.95 * footprint, 2.0));
    float dhDt = (0.016 * 5.1 * cos(phaseA) + 0.009 * 8.3 * cos(phaseB)) * swellScale * longAtten;
    float dhDDelay = -dhDt;

    for (int i = 0; i < 8; ++i)
    {
        vec4 surge = ubo.uSurges[i];
        if (surge.y == 0.0)
            continue;
        float since = surge.x - delay;
        float dur = max(surge.z, 1e-3);
        vec3 s = clamp(
            vec3(since / dur, (since + 2.6 * dur) / (1.5 * dur), (since - 3.0 * dur) / (1.6 * dur)),
            vec3(-20.0), vec3(20.0));
        vec3 sech = 1.0 / cosh(s);
        vec3 sechSq = sech * sech;
        vec3 d = vec3(1.0, -0.30, -0.15) * surge.y * vec3(1.0, 1.0 / 1.5, 1.0 / 1.6) / dur;
        float dtTerm = dot(d, -2.0 * sechSq * tanh(s));
        dhDDelay -= dtTerm * longAtten;
    }

    vec2 grad = kWaveDir * (dhDDelay / waveSpeed);

    float chopFade = 1.0 - smoothstep(25.0, 220.0, farBlend * 220.0);
    if (chopFade > 0.001)
    {
        vec2 cg = vec2(0.0);
        for (int i = 0; i < 12; ++i)
        {
            vec4 cw = ubo.uChopWaves[i];
            vec4 cs = ubo.uChopState[i];
            float lp = 1.0 / (1.0 + pow(cw.z * footprint, 2.0));
            float ph = dot(cw.xy, ixy) + cs.y;
            cg -= cw.xy * (cs.x * lp * sin(ph));
        }
        grad += cg * chopFade;
    }

    float farAmp = ubo.uGridParams.z * swellScale * farBlend;
    if (farAmp > 0.0005)
    {
        float t = ubo.uEyeRelTime.w;
        vec2 sg = vec2(0.0);
        for (int i = 0; i < kFarSwellCount; ++i)
        {
            float k = kFarK[i];
            float lp = 1.0 / (1.0 + pow(k * footprint, 2.0));
            float ph = dot(ixy, kFarDirs[i]) * k - t * kFarSpeed[i] + kFarPhase[i];
            sg += kFarDirs[i] * (k * kFarAmp[i] * lp * cos(ph));
        }
        grad += sg * farAmp;
    }
    return grad;
}

vec2 evalRippleSlope(vec2 ixy, float dist)
{
    float distFade = 1.0 - smoothstep(18.0, 220.0, dist);
    float strength = ubo.uScatterRipples.w * distFade;
    if (strength <= 0.001)
        return vec2(0.0);

    float t = ubo.uEyeRelTime.w;
    float gust = 0.25 + 0.90 * smoothRamp(0.25, 0.72, valueNoise(ixy * 1.15 + vec2(-0.12, 0.19) * t));

    vec2 slope = vec2(0.0);
    float freq = 3.2;
    float amp = 0.048;
    float eps = 0.045;
    mat2 rot = mat2(0.766, 0.643, -0.643, 0.766);
    vec2 p = ixy;
    for (int oct = 0; oct < 3; ++oct)
    {
        float octFade = 1.0 - smoothstep(18.0 + float(2 - oct) * 45.0, 90.0 + float(2 - oct) * 65.0, dist);
        if (octFade > 0.001)
        {
            vec2 drift = vec2(-0.22, 0.56) * (t * (0.75 + 0.28 * float(oct)));
            vec2 q = p * freq + drift;
            float n0 = valueNoise(q);
            float nx = valueNoise(q + vec2(eps, 0.0));
            float ny = valueNoise(q + vec2(0.0, eps));
            vec2 g = vec2(nx - n0, ny - n0) / eps;
            slope += g * (amp * octFade);
        }
        p = rot * p;
        freq *= 1.85;
        amp *= 0.62;
    }
    return slope * (gust * strength);
}

void evalInteractorWave(vec2 worldXZ, float t, out vec2 outGrad, out float outWakeFoam)
{
    outGrad = vec2(0.0);
    outWakeFoam = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        if (ubo.uInteractorVel[i].w < 0.5 || ubo.uInteractorPosRad[i].w <= 0.05)
            continue;
        float radius = ubo.uInteractorPosRad[i].w;
        vec2 rel = worldXZ - ubo.uInteractorPosRad[i].xz;
        float dist = length(rel);
        float edge = dist - radius;
        vec2 radialDir = (dist > 1e-4) ? (rel / dist) : vec2(1.0, 0.0);

        // Stationary & moving surf diffraction rings + animated shoreline surf pulses.
        if (edge > -radius * 0.5 && edge < 18.0 + radius * 1.5)
        {
            float env = exp(-max(edge, 0.0) * 0.32) * smoothstep(-radius * 0.3, 0.25, edge);
            float amp = clamp(0.06 + radius * 0.025, 0.05, 0.22);
            float ph = edge * 2.2 - t * 3.6;
            outGrad += radialDir * (amp * 2.2 * cos(ph) * env);

            float surfBand = 1.0 - smoothstep(-0.15, 1.45, max(edge, -0.15));
            float pulse = 0.55 + 0.45 * sin(edge * 5.0 - t * 3.6);
            outWakeFoam = max(outWakeFoam, surfBand * pulse * 0.55);
        }

        // Moving-object Kelvin wake waves + frothy wake foam trail.
        vec2 velXZ = ubo.uInteractorVel[i].xz;
        float speed = length(velXZ);
        if (speed > 0.25)
        {
            vec2 dir = velXZ / speed;
            vec2 perp = vec2(-dir.y, dir.x);
            float along = dot(rel, -dir);
            float wakeLen = clamp(speed * 4.5, 4.0, 42.0);
            if (along > -radius * 0.3 && along < wakeLen)
            {
                float across = dot(rel, perp);
                float coneHalf = radius + max(along, 0.0) * 0.42;
                float edgeD = abs(across) - coneHalf;
                if (edgeD < 3.0)
                {
                    float wEnv = exp(-max(along, 0.0) / (wakeLen * 0.55)) *
                                 (1.0 - smoothstep(-0.8, 2.5, edgeD));
                    float wakeAmp = clamp(speed * 0.045, 0.04, 0.28);
                    float wPh = abs(across) * 2.8 - max(along, 0.0) * 1.3 - t * 2.2;
                    float sAcross = (across >= 0.0) ? 1.0 : -1.0;
                    vec2 wGradDir = perp * (sAcross * 2.8) + dir * 1.3;
                    outGrad += wGradDir * (-wakeAmp * sin(wPh) * wEnv);

                    float armLine = exp(-pow(edgeD * 1.15, 2.0));
                    float centerWash = exp(-pow(across / max(radius * 0.85, 0.3), 2.0)) * 0.65;
                    float foamEnv = exp(-max(along, 0.0) / (wakeLen * 0.48)) * clamp(speed * 0.25, 0.2, 0.85);
                    outWakeFoam = max(outWakeFoam, (armLine + centerWash) * foamEnv);
                }
            }
        }
    }
    outGrad = clamp(outGrad, vec2(-1.2), vec2(1.2));
    outWakeFoam = clamp(outWakeFoam, 0.0, 0.82);
}

void main()
{
    float scale = max(ubo.uEyeWorldScale.w, 0.01);
    float pocketOutsideDist = evalPocketOutsideDist(vWorldPos);
    float farBlend = smoothstep(0.35, 3.8, pocketOutsideDist);
    float footprint = vDistToCam * 0.008 / max(scale, 0.1);

    vec2 grad = evalWaveGrad(vOceanLocalXY, farBlend, footprint);
    vec2 interactorGrad = vec2(0.0);
    float interactorFoam = 0.0;
    evalInteractorWave(vWorldPos.xz, ubo.uEyeRelTime.w, interactorGrad, interactorFoam);
    float interactorMask = smoothstep(0.05, 0.6, pocketOutsideDist);
    grad += interactorGrad * interactorMask;
    vec2 ripple = evalRippleSlope(vOceanLocalXY, vDistToCam);
    vec3 normal = normalize(vec3(-(grad.x + ripple.x), 1.0, -(grad.y + ripple.y)));

    vec3 viewDir = normalize(vWorldPos - ubo.uEyeWorldScale.xyz);
    vec3 toEye = -viewDir;
    bool fromBelow = toEye.y < 0.0;
    if (fromBelow)
        normal = -normal;

    float facing = dot(normal, viewDir);
    if (facing > -0.03)
        normal = normalize(normal - viewDir * (facing + 0.03));

    float cosView = clamp(dot(normal, toEye), 0.0, 1.0);
    float fresnel = min(schlick(cosView, 0.02) * ubo.uAbsorbRefl.w, 1.0);

    // Retina-safe opaque scene depth reconstruction for shoreline absorption & contact foam.
    ivec2 depthSize = textureSize(ge_sceneDepthTex, 0);
    vec2 invRes = (depthSize.x > 1 && depthSize.y > 1)
        ? (1.0 / vec2(depthSize))
        : (1.0 / max(ubo.uViewportDepth.xy, vec2(1.0)));
    vec2 screenUV = gl_FragCoord.xy * invRes;
    float sceneRevZ = texture(ge_sceneDepthTex, screenUV).r;
    float waterThickness = 60.0;
    bool hasScenePos = false;
    vec3 sceneWorldPos = vWorldPos;
    if (sceneRevZ > 0.00001)
    {
        vec2 ndcXY = screenUV * 2.0 - 1.0;
        vec4 sceneClip = vec4(ndcXY.x, -ndcXY.y, sceneRevZ, 1.0);
        vec4 sceneRelH = ubo.uInvViewProjRel * sceneClip;
        if (abs(sceneRelH.w) > 1e-6)
        {
            vec3 sceneRel = sceneRelH.xyz / sceneRelH.w;
            waterThickness = max(length(sceneRel - ubo.uEyeRelTime.xyz) - length(vRelPos - ubo.uEyeRelTime.xyz), 0.0);
            sceneWorldPos = ubo.uEyeWorldScale.xyz + (sceneRel - ubo.uEyeRelTime.xyz);
            hasScenePos = true;
        }
    }

    vec3 sunDir = normalize(ubo.uSunDirPad.xyz);
    vec3 sunColor = ubo.uSunColorPad.xyz;
    vec3 skyLight = ubo.uSkyLightPad.xyz;
    vec3 sunInWater = ubo.uSunInWaterPad.xyz;

    // Closed-form integral of Intertidal views/waterlook.wgsl water body scattering.
    vec3 refractDir = refract(viewDir, normal, 0.75);
    vec3 arriving = 0.42 * skyLight + 0.95 * sunInWater;
    vec3 absorb = max(ubo.uAbsorbRefl.xyz, vec3(0.05));
    vec3 scatter = max(ubo.uScatterRipples.xyz, vec3(0.001));
    float outsidePocket = smoothstep(0.0, 0.45, pocketOutsideDist);
    float depthFactor = mix(1.0, 1.0 - exp(-waterThickness * 3.2), outsidePocket);
    vec3 deepBody = (scatter * 0.55 / absorb) * arriving / (1.0 + 0.9 * max(-refractDir.y, 0.0));
    vec3 shallowGlow = deepBody * 1.35 + ubo.uPaleTintPockets.xyz * 0.025 * arriving;
    vec3 bodyColor = mix(shallowGlow, deepBody, depthFactor);

    // Subtle backlit crest subsurface scattering.
    vec3 sssLightDir = normalize(sunDir + normal * 0.45);
    float sss = pow(clamp(dot(viewDir, -sssLightDir), 0.0, 1.0), 4.0) * smoothstep(-0.015, 0.065, vWaveHeight);
    bodyColor += (scatter / absorb) * sunInWater * (sss * 0.05);

    // No clamping of reflDir.y so downward-pointing reflections darken exactly like view.wgsl!
    vec3 reflDir = reflect(viewDir, normal);
    vec3 reflection = skyColor(reflDir);

    // GGX sun highlight matching waterlook.wgsl:211-222.
    vec3 halfVec = normalize(toEye + sunDir);
    float roughness = clamp(0.020 + 0.0012 * vDistToCam, 0.020, 0.35);
    vec3 sunGlint = min(
        sunColor * (0.62 * ggx(normal, toEye, sunDir, roughness) * schlick(dot(halfVec, toEye), 0.02) * 0.23),
        vec3(8.0));

    vec3 color = reflection * fresnel + bodyColor * (1.0 - fresnel) + sunGlint;

    // Drifting open-sea foam lace (shade.wgsl:48-65) + wispy multi-scale shoreline contact foam.
    float foamCov = ubo.uFoamTintCover.w;
    if (foamCov > 0.001)
    {
        float t = ubo.uEyeRelTime.w;
        float foamAmt = 0.0;

        float laceDistFade = 1.0 - smoothstep(14.0, 95.0, vDistToCam);
        if (laceDistFade > 0.001)
        {
            vec3 pLace = vec3(vOceanLocalXY - kWaveDir * 0.45 * t, t * 0.05) * 5.0;
            vec3 warped = pLace + noise3(pLace * 1.3) * 0.7;
            float lace = smoothRamp(
                0.55, 1.0,
                (1.0 - abs(noise3(warped * 1.7) * 2.2)) * 0.65 +
                (1.0 - abs(noise3(warped * 4.3 + 3.0) * 2.2)) * 0.45);
            lace *= smoothRamp(-0.05, 0.35, fbm3(pLace * 0.6 + 20.0));
            lace *= 0.65 * laceDistFade;
            foamAmt = max(foamAmt, lace);
        }

        // Wispy multi-scale shoreline foam instead of a solid white collar (suppressed inside 3D pockets).
        float shoreProx = 1.0 - smoothstep(0.0, 0.55, waterThickness);
        if (shoreProx > 0.001 && outsidePocket > 0.001)
        {
            float nCoarse = fbm2(vOceanLocalXY * 4.2 + vec2(-0.18, 0.40) * t);
            float nFine = fbm2(vOceanLocalXY * 13.5 + vec2(0.31, -0.22) * t);
            float wispy = smoothRamp(0.32, 0.76, nCoarse * 0.6 + nFine * 0.55);
            float shoreFoam = shoreProx * mix(0.18, 1.0, wispy) * (0.45 + 0.55 * nFine) * outsidePocket;
            foamAmt = max(foamAmt, clamp(shoreFoam * 0.75, 0.0, 0.75));
        }

        // Dynamic surf-ring and Kelvin-wake foam from objects across the entire open ocean.
        if (interactorFoam > 0.001 && interactorMask > 0.001)
        {
            float wNoise = fbm2(vWorldPos.xz * 1.45 + vec2(-0.22, 0.35) * t);
            float wBroken = interactorFoam * smoothRamp(0.22, 0.78, wNoise * 0.85 + 0.35);
            foamAmt = max(foamAmt, wBroken * interactorMask);
        }

        float foamAlpha = clamp(foamAmt * foamCov, 0.0, 0.85);
        if (foamAlpha > 0.001)
        {
            vec3 litFoam = foamTint(foamAlpha) * foamLight(normal);
            color = mix(color, litFoam, foamAlpha);
        }
    }

    // Distance atmospheric horizon haze matching Intertidal's haze_color(d).
    float horizon = max(ubo.uEntityOriginHorizon.w, 100.0);
    float haze = 1.0 - exp(-pow(vDistToCam / (horizon * 0.52), 1.45));
    color = mix(color, hazeColor(viewDir), clamp(haze, 0.0, 0.98));

    // Native ocean stays 100% solid over open sky (no sky bleed), and suppresses phantom
    // ocean overlap on opaque obstacles inside active 3D pocket cores so wave drawdowns
    // never carve a sky-blue crescent below the obstacle's waterline.
    float horizonFade = 1.0 - smoothstep(horizon * 0.78, horizon * 0.98, vDistToCam);
    float alpha = clamp(horizonFade, 0.0, 1.0);
    if (sceneRevZ > 0.00001 && hasScenePos)
    {
        float coreAtOcean = evalPocketCoreSuppression(vWorldPos);
        float coreAtScene = evalPocketCoreSuppression(sceneWorldPos);
        float nearWaterline = smoothstep(
            ubo.uEntityOriginHorizon.y - 0.60,
            ubo.uEntityOriginHorizon.y - 0.28,
            sceneWorldPos.y);
        alpha *= (1.0 - coreAtOcean * coreAtScene * nearWaterline);
    }
    if (alpha <= 0.002)
        discard;

    outColor = vec4(max(color, vec3(0.0)) * ubo.uGridParams.w, alpha);
}
