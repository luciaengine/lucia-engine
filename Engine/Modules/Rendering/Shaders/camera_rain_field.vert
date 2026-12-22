#version 450
// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Includes/compat_profile.glsl"

struct GpuLensRaindrop
{
    vec4 posAndRadii; // xy = isotropic viewport-height pos [0..aspect, 0..1], zw = radii (rx, ry)
    vec4 dirAgeSize;  // xy = unit motion/gravity dir, z = age, w = sizeNorm
};

layout(set = 0, binding = 0, std430) readonly buffer LensDropsBuffer
{
    GpuLensRaindrop drops[];
};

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

layout(location = 0) out vec2 vLocal;
layout(location = 1) flat out vec4 vParams; // xy = dir, z = sizeNorm, w = age
layout(location = 2) flat out vec2 vSplash; // x = splashBias, y = seed
layout(location = 3) flat out vec4 vOptics; // x = blurFrac, y = energyWeight, zw = centerUV
layout(location = 4) out vec2 vScreenLocal;  // screen-aligned normalized coords for iris shape

void main()
{
    uint idx = uint(gl_InstanceIndex);
    if (idx >= pc.dropCount)
    {
        vLocal = vec2(2.0);
        vParams = vec4(0.0, 1.0, 0.0, 0.0);
        vSplash = vec2(0.0);
        vOptics = vec4(0.0);
        vScreenLocal = vec2(2.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    const vec2 corners[6] = vec2[6](
        vec2(-1.0, -1.0), vec2( 1.0, -1.0), vec2( 1.0,  1.0),
        vec2(-1.0, -1.0), vec2( 1.0,  1.0), vec2(-1.0,  1.0));
    vec2 corner = corners[gl_VertexIndex % 6];

    GpuLensRaindrop drop = drops[idx];
    float aspect = max(pc.aspect, 0.5);
    vec2 dir = drop.dirAgeSize.xy;
    float dirLen = length(dir);
    dir = (dirLen > 1e-4) ? (dir / dirLen) : vec2(0.0, 1.0);
    vec2 perp = vec2(-dir.y, dir.x);

    vec2 centerUv = vec2(drop.posAndRadii.x / aspect, drop.posAndRadii.y);
    vec2 fromCenter = (centerUv - vec2(0.5)) * 2.0;
    float cornerScale = 1.0 + clamp(pc.wideCornerStretch, 0.0, 0.75) * clamp(dot(fromCenter, fromCenter) * 0.55, 0.0, 1.0);
    float squeeze = clamp(pc.anamorphicSqueeze, 1.0, 4.0);
    float rCoc = clamp(pc.cocRadius, 0.0, 0.095);
    float rxDrop = max(drop.posAndRadii.z, 1e-4) * cornerScale;
    float ryDrop = max(drop.posAndRadii.w, 1e-4) * cornerScale;
    float rCocX = rCoc / squeeze;
    float rxEff = sqrt(rxDrop * rxDrop + rCocX * rCocX);
    float ryEff = sqrt(ryDrop * ryDrop + rCoc * rCoc);
    float areaRatio = (rxDrop * ryDrop) / max(rxEff * ryEff, 1e-7);
    float energyWeight = clamp(pow(areaRatio, 0.38), 0.14, 1.0);

    // Cull specks dissolved below visual threshold under heavy telephoto CoC.
    if (pc.defocus > 0.70 && areaRatio < 0.008)
    {
        vLocal = vec2(2.0);
        vParams = vec4(0.0, 1.0, 0.0, 0.0);
        vSplash = vec2(0.0);
        vOptics = vec4(0.0);
        vScreenLocal = vec2(2.0);
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    float blurFrac = clamp(rCoc / max(sqrt(rxEff * ryEff), 1e-5), 0.0, 1.0);

    float seed = fract(sin(float(idx) * 12.9898 + drop.dirAgeSize.w * 78.233) * 43758.5453);
    float splashBias = clamp(pc.splashBias, 0.0, 1.0) * (1.0 - smoothstep(0.15, 0.65, blurFrac));
    float splashT = clamp(drop.dirAgeSize.z / 0.24, 0.0, 1.0);
    float splashEnv = (1.0 - splashT) * (1.0 - splashT) * splashBias;

    // Expand quad smoothly during skyward impact so the splash corona ring and star tendrils never clip.
    float margin = mix(1.35, 2.25, splashEnv);
    vec2 local = corner * margin;
    vec2 offsetDrop = perp * (local.x * rxEff) + dir * (local.y * ryEff);
    vec2 offsetScreen = vec2(local.x * rxEff, local.y * ryEff);
    vec2 offset = mix(offsetDrop, offsetScreen, smoothstep(0.15, 0.65, blurFrac));
    vec2 pos = drop.posAndRadii.xy + offset;
    vec2 uv = vec2(pos.x / aspect, pos.y);
    // Lucia's viewport uses +Y up in NDC (matching fullscreen_noinput.vert): uv.y=0 is top (+1), uv.y=1 is bottom (-1).
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

    vLocal = local;
    vParams = vec4(dir, drop.dirAgeSize.w, drop.dirAgeSize.z);
    vSplash = vec2(splashBias, seed);
    vOptics = vec4(blurFrac, energyWeight, centerUv);
    vScreenLocal = offset / vec2(rxEff, ryEff);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
