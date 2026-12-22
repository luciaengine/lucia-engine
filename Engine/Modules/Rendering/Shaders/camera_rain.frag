#version 450
#include "Includes/compat_profile.glsl"
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(push_constant) uniform CameraRainPC
{
    float shaderAnimationTime;
    float lensRainIntensity;
    float lensRefraction;
} pc;

float Hash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123);
}

vec2 Hash2(vec2 p)
{
    return vec2(Hash(p + vec2(3.1, 17.7)), Hash(p + vec2(41.3, 9.2)));
}

// Soft, organic, out-of-focus camera-lens droplet in isotropic viewport-height units.
// Returns (bend.x, bend.y, mask, blurRadiusNorm).
vec4 EvalSoftLensDrop(vec2 q, float radius, float seed, float softFactor, float sag)
{
    float rBase = max(radius, 1e-5);
    float edgeSoft = clamp(softFactor, 0.14, 0.28);
    float maxExtent = rBase * (1.0 + sag * 0.6) * (1.09 + edgeSoft);
    if (abs(q.x) > maxExtent || abs(q.y) > maxExtent)
        return vec4(0.0);

    // Subtle gravity teardrop sag: slightly narrower upper neck (q.y < 0, since +vUV.y is downward).
    float yNorm = clamp(-q.y / rBase, -1.0, 1.0);
    float widthScale = 1.0 - sag * smoothstep(0.0, 1.0, yNorm) * 0.55;
    vec2 qs = vec2(q.x / max(widthScale, 0.65), q.y / (1.0 + sag * 0.6));

    // Low-order organic edge irregularity so beads do not look like perfect stamps.
    float angle = atan(qs.y, qs.x);
    float wobble = 1.0 + 0.055 * sin(angle * 2.0 + seed * 11.3) + 0.035 * cos(angle * 3.0 - seed * 7.1);
    float rEff = max(rBase * wobble, 1e-5);
    float d = length(qs) / rEff;
    if (d >= 1.0 + edgeSoft)
        return vec4(0.0);

    float mask = 1.0 - smoothstep(1.0 - edgeSoft, 1.0 + edgeSoft, d);
    // Smooth, bounded dome gradient: real convex water lens curve without a harsh 1/sqrt(1-r^2) spike.
    float falloff = 1.0 - 0.52 * clamp(d * d, 0.0, 1.0);
    vec2 grad = (qs / rEff) * falloff * mask;
    float blurNorm = mask * clamp(radius / 0.022, 0.20, 1.0);
    return vec4(grad, mask, blurNorm);
}

// Sparse gravity-sliding rivulets in isotropic viewport-height units with faint wet trails.
// Returns (bend.x, bend.y, mask, blurRadiusNorm).
vec4 SlidingRivulets(vec2 uv, float aspect, float intensity, float t)
{
    vec2 cellSize = vec2(0.24, 0.36);
    vec2 cell = floor(uv / cellSize);
    vec2 center = vec2(aspect * 0.5, 0.5);
    vec4 accum = vec4(0.0);

    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, y);
        float spawn = Hash(id + vec2(11.3, 29.7));

        float speed = mix(0.045, 0.11, Hash(id + vec2(5.1, 13.9)));
        float clock = t * speed + Hash(id + vec2(19.7, 3.3)) * 13.0;
        float cycle = floor(clock);
        float age = fract(clock);

        vec2 anchor = (id + vec2(0.18, 0.10) + vec2(0.64, 0.42) * Hash2(id + cycle * 7.13)) * cellSize;
        float radial = length(anchor - center) * 2.0;
        float heroGate = smoothstep(0.14, 0.80, radial);
        if (spawn > intensity * mix(0.28, 0.68, heroGate))
            continue;

        // Stick-slip slide: clings, slips briefly, pauses, then glides down.
        float slip1 = smoothstep(0.16, 0.44, age);
        float slip2 = smoothstep(0.56, 0.94, age);
        float slideScale = mix(0.55, 1.0, Hash(id + cycle * 3.9));
        float slideDist = (0.10 * slip1 + 0.16 * slip2) * slideScale;
        float wiggleFreq = mix(28.0, 46.0, Hash(id + cycle * 2.7));
        float meander = 0.007 * sin(slideDist * wiggleFreq + spawn * 25.0);

        vec2 headPos = anchor + vec2(meander, slideDist);
        float life = smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.84, 1.0, age));
        float radius = mix(0.012, 0.022, Hash(id + cycle + 41.0)) * sqrt(max(life, 0.0));

        vec4 head = EvalSoftLensDrop(uv - headPos, radius, spawn + cycle * 1.7, 0.20, 0.18);
        accum.xy += head.xy * life;
        accum.z = max(accum.z, head.z * life);
        accum.w = max(accum.w, head.w * life);

        // Faint translucent wet trail + 3 evaporating micro-beads behind the sliding head.
        float trailY = headPos.y - uv.y;
        if (trailY > 0.0 && trailY < slideDist)
        {
            float trailT = clamp(trailY / max(slideDist, 1e-4), 0.0, 1.0);
            float pastSlide = slideDist - trailY;
            float trailWiggle = 0.007 * sin(pastSlide * wiggleFreq + spawn * 25.0);
            float dx = uv.x - (anchor.x + trailWiggle);
            float trailWidth = radius * mix(0.40, 0.14, trailT);
            float track = (1.0 - smoothstep(trailWidth * 0.25, trailWidth, abs(dx))) *
                          (1.0 - trailT) * life * 0.48;
            accum.z = max(accum.z, track);
            accum.xy += vec2(dx / max(trailWidth, 1e-4), 0.12) * track * 0.32;
            accum.w = max(accum.w, track * 0.25);

            for (int m = 0; m < 3; ++m)
            {
                float mf = (float(m) + 0.32 + 0.45 * Hash(id + cycle + float(m) * 19.0)) / 3.2;
                float beadSlide = slideDist * mf;
                if (beadSlide < slideDist - radius * 1.4)
                {
                    vec2 beadPos = anchor + vec2(0.007 * sin(beadSlide * wiggleFreq + spawn * 25.0), beadSlide);
                    float evap = 1.0 - smoothstep(0.02, 0.18, slideDist - beadSlide);
                    float mr = radius * mix(0.22, 0.36, Hash(id + float(m) * 31.0)) * evap * life;
                    vec4 micro = EvalSoftLensDrop(uv - beadPos, mr, spawn + float(m) * 5.3, 0.24, 0.06);
                    accum.xy += micro.xy * 0.55 * evap;
                    accum.z = max(accum.z, micro.z * 0.85 * evap);
                    accum.w = max(accum.w, micro.w * 0.65 * evap);
                }
            }
        }
    }
    return accum;
}

// Isotropic clinging droplet layer (medium beads or fine spray).
vec4 ClingingDropLayer(vec2 uv, float aspect, float cellSize, float seed, float intensity, float t,
                       float spawnMax, float biasFloor, float biasStart, float biasEnd,
                       float minR, float maxR, float softFactor, float sag, float rateScale)
{
    vec2 cell = floor(uv / cellSize);
    vec2 center = vec2(aspect * 0.5, 0.5);
    vec4 accum = vec4(0.0);

    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, y);
        float h = Hash(id + seed);
        float clock = t * (0.04 + 0.03 * h) * rateScale + Hash(id + seed + 9.0) * 17.0;
        float cycle = floor(clock);
        float age = fract(clock);
        vec2 anchor = (id + 0.16 + 0.68 * Hash2(id + cycle * 5.7 + seed)) * cellSize;
        float radial = length(anchor - center) * 2.0;
        float edgeBias = mix(biasFloor, 1.0, smoothstep(biasStart, biasEnd, radial));
        if (h > intensity * spawnMax * edgeBias)
            continue;

        float life = smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.76, 1.0, age));
        float r = mix(minR, maxR, Hash(id + cycle + seed + 23.0)) * pow(max(life, 0.0), 0.45);
        vec4 drop = EvalSoftLensDrop(uv - anchor, r, h + seed * 0.37, softFactor, sag);
        accum.xy += drop.xy * life;
        accum.z = max(accum.z, drop.z * life);
        accum.w = max(accum.w, drop.w * life);
    }
    return accum;
}

void main()
{
    vec2 size = vec2(textureSize(uSceneColor, 0));
    float intensity = clamp(pc.lensRainIntensity, 0.0, 1.0);
    vec3 baseColor = GE_TAP_LOD0(uSceneColor, vUV).rgb;
    if (intensity <= 0.001)
    {
        oColor = vec4(baseColor, 1.0);
        return;
    }

    float aspect = size.x / max(size.y, 1.0);
    vec2 uv = vUV * vec2(aspect, 1.0);
    float t = pc.shaderAnimationTime;

    vec4 rivulets = SlidingRivulets(uv, aspect, intensity, t);
    vec4 medium = ClingingDropLayer(uv, aspect, 0.11, 3.7, intensity, t,
                                    0.62, 0.38, 0.08, 0.80,
                                    0.007, 0.016, 0.20, 0.12, 1.0);
    vec4 fine = ClingingDropLayer(uv, aspect, 0.050, 41.3, intensity, t,
                                  0.68, 0.45, 0.05, 0.78,
                                  0.0028, 0.0065, 0.16, 0.04, 1.35);

    vec2 bend = rivulets.xy * 1.15 + medium.xy * 0.90 + fine.xy * 0.55;
    float dropMask = clamp(max(max(rivulets.z, medium.z), fine.z), 0.0, 1.0);
    if (dropMask <= 0.003)
    {
        oColor = vec4(baseColor, 1.0);
        return;
    }

    float blurNorm = clamp(max(max(rivulets.w, medium.w), fine.w), 0.0, 1.0);
    vec2 uvStep = 1.0 / max(size, vec2(1.0));
    vec2 minUv = 0.5 * uvStep;
    vec2 maxUv = 1.0 - 0.5 * uvStep;
    vec2 refractOffset = bend * pc.lensRefraction * 0.028 * vec2(1.0 / aspect, 1.0);
    vec2 refrUv = clamp(vUV - refractOffset, minUv, maxUv);

    // 7-tap hexagonal disc bokeh blur models out-of-focus front-element water beads.
    float blurPx = mix(1.2, 5.5, blurNorm) * (size.y / 1080.0);
    vec2 blurStep = blurPx * uvStep;
    vec3 bokeh = GE_TAP_LOD0(uSceneColor, refrUv).rgb;
    bokeh += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2( 1.0,  0.0     ) * blurStep, minUv, maxUv)).rgb;
    bokeh += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2( 0.5,  0.866025) * blurStep, minUv, maxUv)).rgb;
    bokeh += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2(-0.5,  0.866025) * blurStep, minUv, maxUv)).rgb;
    bokeh += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2(-1.0,  0.0     ) * blurStep, minUv, maxUv)).rgb;
    bokeh += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2(-0.5, -0.866025) * blurStep, minUv, maxUv)).rgb;
    bokeh += GE_TAP_LOD0(uSceneColor, clamp(refrUv + vec2( 0.5, -0.866025) * blurStep, minUv, maxUv)).rgb;
    bokeh *= (1.0 / 7.0);

    // Natural physical Fresnel lensing: subtle edge sheen, soft top-left sky glint, gentle interior depth.
    float sceneLuma = dot(bokeh, vec3(0.2126, 0.7152, 0.0722));
    float bendLen = length(bend);
    vec2 bendDir = bend / max(bendLen, 1e-4);
    float fresnelRim = smoothstep(0.12, 0.65, bendLen) * dropMask;
    // Lower meniscus subtly catches inverted sky light; upper edge shows a crisp soft specular highlight.
    float topGlint = pow(max(dot(bendDir, normalize(vec2(-0.35, -0.94))), 0.0), 5.0) * fresnelRim;
    float bottomCaustic = pow(max(dot(bendDir, normalize(vec2(0.15, 0.99))), 0.0), 2.5) * fresnelRim;
    vec3 dropColor = bokeh * (1.0 - fresnelRim * 0.10 + bottomCaustic * 0.14);
    dropColor += vec3(topGlint * mix(0.06, 0.24, clamp(sceneLuma, 0.0, 1.0)));

    oColor = vec4(mix(baseColor, dropColor, dropMask), 1.0);
}
