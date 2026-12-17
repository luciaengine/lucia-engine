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

// Clean-room spherical-cap dome lens contribution from a single drop center.
// Returns (bend.x, bend.y, dropMask, rimShadow).
vec4 EvalDomeDrop(vec2 q, float radius, float elongation)
{
    vec2 scaled = vec2(q.x, q.y / max(elongation, 0.5));
    float d = length(scaled) / max(radius, 1e-4);
    if (d >= 1.18)
        return vec4(0.0);

    float px = max(abs(GE_DFDX(d)) + abs(GE_DFDY(d)), 0.04);
    float mask = 1.0 - smoothstep(1.0 - px, 1.0 + px, d);
    float rClamped = min(d, 0.99);
    float z = sqrt(max(1.0 - rClamped * rClamped, 0.08));
    vec2 grad = (scaled / max(radius * z, 1e-4)) * mask;

    // Subtle dark meniscus outline right along the contact rim.
    float rim = smoothstep(0.72, 0.98, d) * (1.0 - smoothstep(0.98, 1.18, d));
    return vec4(grad, mask, rim);
}

// Gravity-sliding hero drops with stick-slip motion, tapered wet track, and left-behind micro-beads.
// Returns (bend.x, bend.y, clearMask, rimShadow).
vec4 SlidingHeroDrops(vec2 uv, float intensity, float t)
{
    vec2 grid = vec2(7.0, 3.5);
    vec2 p = uv * grid;
    vec2 cell = floor(p);
    vec4 accum = vec4(0.0);

    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, y);
        float spawn = Hash(id + vec2(11.3, 29.7));
        if (spawn > intensity * 0.72)
            continue;

        float speed = mix(0.06, 0.14, Hash(id + vec2(5.1, 13.9)));
        float clock = t * speed + Hash(id + vec2(19.7, 3.3)) * 13.0;
        float cycle = floor(clock);
        float age = fract(clock);

        vec2 anchor = 0.18 + 0.64 * Hash2(id + cycle * 7.13);
        // Stick-slip slide: holds, slips, pauses, then accelerates downward.
        float slip1 = smoothstep(0.18, 0.44, age);
        float slip2 = smoothstep(0.54, 0.92, age);
        float slideDist = 0.55 * slip1 + 0.85 * slip2;
        float wiggleFreq = mix(8.0, 14.0, Hash(id + cycle * 2.7));
        float meander = 0.032 * sin(slideDist * wiggleFreq + spawn * 25.0);

        vec2 headPos = id + anchor + vec2(meander, slideDist);
        float life = smoothstep(0.0, 0.07, age) * (1.0 - smoothstep(0.86, 1.0, age));
        float radius = mix(0.09, 0.165, Hash(id + cycle + 41.0)) * sqrt(max(life, 0.0));

        vec2 qHead = p - headPos;
        vec4 dome = EvalDomeDrop(qHead, radius, 1.28);
        accum.xy += dome.xy * life;
        accum.z = max(accum.z, dome.z * life);
        accum.w = max(accum.w, dome.w * life);

        // Tapered wet track + 3 left-behind micro-beads along the recent slide path.
        float trailY = (id.y + anchor.y + slideDist) - p.y;
        if (trailY > 0.0 && trailY < slideDist)
        {
            float trailT = clamp(trailY / max(slideDist, 0.001), 0.0, 1.0);
            float trailWiggle = 0.032 * sin((slideDist - trailY) * wiggleFreq + spawn * 25.0);
            float dx = p.x - (id.x + anchor.x + trailWiggle);
            float trailRadius = radius * mix(0.58, 0.16, trailT);
            float track = (1.0 - smoothstep(trailRadius * 0.4, trailRadius, abs(dx))) * (1.0 - trailT) * life * 0.72;
            accum.z = max(accum.z, track);
            accum.xy += vec2(dx / max(trailRadius, 0.01), 0.15) * track * 0.25;

            for (int m = 0; m < 3; ++m)
            {
                float mf = (float(m) + 0.35 + 0.45 * Hash(id + cycle + float(m) * 19.0)) / 3.2;
                float beadSlide = slideDist * mf;
                if (beadSlide < slideDist - 0.08)
                {
                    vec2 beadPos = id + anchor + vec2(0.032 * sin(beadSlide * wiggleFreq + spawn * 25.0), beadSlide);
                    float evap = 1.0 - smoothstep(0.05, 0.55, (slideDist - beadSlide));
                    float mr = radius * mix(0.24, 0.38, Hash(id + float(m) * 31.0)) * evap * life;
                    vec4 micro = EvalDomeDrop(p - beadPos, mr, 1.05);
                    accum.xy += micro.xy * 0.65 * evap;
                    accum.z = max(accum.z, micro.z * evap);
                    accum.w = max(accum.w, micro.w * 0.6 * evap);
                }
            }
        }
    }
    return accum;
}

// Clinging spherical-cap dome drops & dense crisp micro-droplets.
vec4 StaticDomeLayer(vec2 uv, float scale, float seed, float intensity, float t, float minR, float maxR, float rateScale)
{
    vec2 p = uv * scale;
    vec2 cell = floor(p);
    vec4 accum = vec4(0.0);

    for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x)
    {
        vec2 id = cell + vec2(x, y);
        float h = Hash(id + seed);
        if (h > intensity * 0.82)
            continue;

        float clock = t * (0.045 + 0.035 * h) * rateScale + Hash(id + seed + 9.0) * 17.0;
        float cycle = floor(clock);
        float age = fract(clock);
        vec2 anchor = 0.16 + 0.68 * Hash2(id + cycle * 5.7 + seed);
        float life = smoothstep(0.0, 0.06, age) * (1.0 - smoothstep(0.76, 1.0, age));
        float r = mix(minR, maxR, Hash(id + cycle + seed + 23.0)) * pow(max(life, 0.0), 0.45);
        vec4 dome = EvalDomeDrop(p - id - anchor, r, mix(1.0, 1.18, h));
        accum.xy += dome.xy * life;
        accum.z = max(accum.z, dome.z * life);
        accum.w = max(accum.w, dome.w * life);
    }
    return accum;
}

void main()
{
    vec2 size = vec2(textureSize(uSceneColor, 0));
    float intensity = clamp(pc.lensRainIntensity, 0.0, 1.0);
    if (intensity <= 0.001)
    {
        oColor = GE_TAP_LOD0(uSceneColor, vUV);
        return;
    }

    vec2 uv = vUV * vec2(size.x / max(size.y, 1.0), 1.0);
    float t = pc.shaderAnimationTime;

    // Non-uniform edge bias keeps the center slightly clearer while framing the lens perimeter.
    vec2 centered = vUV * 2.0 - 1.0;
    float edgeBias = mix(0.78, 1.15, smoothstep(0.15, 0.95, length(centered)));
    float localIntensity = clamp(intensity * edgeBias, 0.0, 1.0);

    vec4 hero = SlidingHeroDrops(uv, localIntensity, t);
    vec4 medium = StaticDomeLayer(uv, 9.5, 3.7, localIntensity, t, 0.08, 0.18, 1.0);
    vec4 small = StaticDomeLayer(uv, 18.0, 41.3, localIntensity, t, 0.065, 0.14, 1.25);
    vec4 micro = StaticDomeLayer(uv, 34.0, 97.1, intensity, t, 0.055, 0.115, 1.5);

    vec2 bend = hero.xy * 1.15 + medium.xy * 0.75 + small.xy * 0.42 + micro.xy * 0.22;
    float clearMask = clamp(max(max(hero.z, medium.z), max(small.z, micro.z)), 0.0, 1.0);
    float rimShadow = clamp(max(max(hero.w, medium.w), max(small.w, micro.w * 0.5)), 0.0, 1.0);

    vec2 uvStep = 1.0 / max(size, vec2(1.0));
    vec2 refractOffset = bend * pc.lensRefraction * 6.5 * uvStep;

    // Subtle chromatic dispersion on steeper dome rims.
    float dispScale = 0.08 * length(bend);
    vec2 uvR = clamp(vUV - refractOffset * (1.0 + dispScale), 0.5 * uvStep, 1.0 - 0.5 * uvStep);
    vec2 uvG = clamp(vUV - refractOffset, 0.5 * uvStep, 1.0 - 0.5 * uvStep);
    vec2 uvB = clamp(vUV - refractOffset * (1.0 - dispScale), 0.5 * uvStep, 1.0 - 0.5 * uvStep);
    vec3 refracted = vec3(
        GE_TAP_LOD0(uSceneColor, uvR).r,
        GE_TAP_LOD0(uSceneColor, uvG).g,
        GE_TAP_LOD0(uSceneColor, uvB).b);

    // Light glass condensation mist outside wiped drop/trail footprints so beads read cleanly.
    float mistWeight = smoothstep(0.15, 0.85, intensity) * 0.38 * (1.0 - clearMask);
    vec3 color = refracted;
    if (mistWeight > 0.005)
    {
        vec2 blur = uvStep * 3.5;
        vec3 mist = (GE_TAP_LOD0(uSceneColor, clamp(vUV + vec2(blur.x, 0.0), 0.5 * uvStep, 1.0 - 0.5 * uvStep)).rgb +
                     GE_TAP_LOD0(uSceneColor, clamp(vUV - vec2(blur.x, 0.0), 0.5 * uvStep, 1.0 - 0.5 * uvStep)).rgb +
                     GE_TAP_LOD0(uSceneColor, clamp(vUV + vec2(0.0, blur.y), 0.5 * uvStep, 1.0 - 0.5 * uvStep)).rgb +
                     GE_TAP_LOD0(uSceneColor, clamp(vUV - vec2(0.0, blur.y), 0.5 * uvStep, 1.0 - 0.5 * uvStep)).rgb +
                     refracted) * 0.2;
        color = mix(refracted, mist * 0.96, mistWeight);
    }

    // Physical dome optics: subtle contact rim darkening + top-rim sky/specular crescent.
    float sceneLuma = dot(refracted, vec3(0.2126, 0.7152, 0.0722));
    float meniscusSpec = pow(max(dot(normalize(bend + vec2(1e-4)), vec2(-0.4, -0.9)), 0.0), 4.0) *
                         clamp(length(bend) * 0.35, 0.0, 1.0) * clearMask;
    color *= 1.0 - rimShadow * 0.24;
    color += refracted * (meniscusSpec * 0.35) + vec3(meniscusSpec * mix(0.04, 0.22, clamp(sceneLuma, 0.0, 1.0)));

    oColor = vec4(color, 1.0);
}
