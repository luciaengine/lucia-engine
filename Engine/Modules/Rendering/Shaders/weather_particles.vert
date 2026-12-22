#version 450
#include "Includes/view_origin.glsl"

layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(set = 0, binding = 2, std140) uniform ViewParamsBlock
{
#define GE_VP_MAT4(name) mat4 name;
#define GE_VP_VEC4(name) vec4 name;
#include "Includes/view_params_fields.glsl"
#undef GE_VP_VEC4
#undef GE_VP_MAT4
} ViewParams;

struct WeatherParticleRaw
{
    vec4 posAndAge;      // xyz = worldPos, w = progress/age
    vec4 velAndMaxAge;   // xyz = velocity, w = maxAge
    vec4 dataAndTag;     // xyz = anchor/normal, w = state (drip) or scale (splash)
};
layout(set = 0, binding = 4, std430) readonly buffer WeatherParticlesSSBO
{
    WeatherParticleRaw particles[];
};

layout(push_constant) uniform WeatherParticlePC
{
    uint particleCount;
    uint mode; // 0 = overhang/side drips (forming/falling), 1 = ballistic splash crowns
    float opacity;
    float dropScale;
    float shutterSeconds;
    float fadeDistance;
    float dofFocusDistance;
    float dofApertureMeters;
    float dofMaxRadiusPx;
    float dofEnabled;
    float _pad0;
    float _pad1;
    float _pad2;
    float _pad3;
    float _pad4;
    float _pad5;
} pc;

layout(location = 0) noperspective out vec2 vLocal;
layout(location = 1) flat out vec4 vMeta; // x = coreRadiusPx, y = streakPx, z = opacity, w = viewDist
layout(location = 2) flat out vec3 vPositionRel;
layout(location = 3) flat out vec4 vStyle; // x = elongation, y = progress01, z = blurPx, w = state

vec4 Project(vec3 relative)
{
    vec4 clip = ViewParams.ge_proj * (ViewParams.ge_viewRel * vec4(relative, 1.0));
    clip.xy -= ViewParams.ge_taaJitter.xy * clip.w;
    return clip;
}

void main()
{
    vLocal = vec2(0.0);
    vMeta = vec4(0.0);
    vPositionRel = vec3(0.0);
    vStyle = vec4(0.0);
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);

    uint idx = uint(gl_InstanceIndex);
    if (idx >= pc.particleCount)
        return;

    WeatherParticleRaw p = particles[idx];
    float dropScale = max(pc.dropScale, 0.25);
    vec3 tipWS;
    vec3 tailWS;
    float worldRadius;
    float elongation = 1.0;
    float progress01 = 0.0;
    float stateTag = 0.0;
    float visibility = clamp(pc.opacity, 0.0, 1.0);

    if (pc.mode == 0u)
    {
        // Overhang / side-edge drip state machine (0=Forming, 1=Falling, 2=Impacted).
        float state = p.dataAndTag.w;
        if (state >= 1.5)
            return;

        if (state < 0.5)
        {
            float progress = clamp(p.posAndAge.w, 0.0, 1.0);
            worldRadius = mix(0.0024, 0.0076, pow(progress, 0.45)) * dropScale;
            elongation = 1.25 + 0.65 * progress * progress;
            float hangOffset = worldRadius * (0.55 + 0.85 * progress);
            tipWS = p.dataAndTag.xyz - vec3(0.0, hangOffset, 0.0);
            tailWS = tipWS;
            progress01 = progress;
            stateTag = 0.0;
            visibility *= smoothstep(0.02, 0.14, progress);
        }
        else
        {
            float age = max(p.posAndAge.w, 0.0);
            float maxAge = max(p.velAndMaxAge.w, 0.05);
            if (age >= maxAge)
                return;
            tipWS = p.posAndAge.xyz;
            vec3 vel = p.velAndMaxAge.xyz;
            float exposure = min(clamp(pc.shutterSeconds, 0.001, 0.05), age + 0.004);
            tailWS = tipWS - vel * exposure;
            float speed = length(vel);
            worldRadius = 0.0044 * dropScale;
            elongation = 1.0 + min(0.9, 0.06 * speed * speed);
            progress01 = 1.0;
            stateTag = 1.0;
            visibility *= 1.0 - smoothstep(0.75 * maxAge, maxAge, age);
        }
    }
    else
    {
        // Ballistic splash crown droplet.
        float maxAge = p.velAndMaxAge.w;
        float age = p.posAndAge.w;
        if (maxAge <= 0.0 || age < 0.0 || age >= maxAge)
            return;

        float life = clamp(age / maxAge, 0.0, 1.0);
        tipWS = p.posAndAge.xyz;
        float exposure = min(clamp(pc.shutterSeconds, 0.001, 0.04), age + 0.003);
        tailWS = tipWS - p.velAndMaxAge.xyz * exposure;
        worldRadius = clamp(p.dataAndTag.w * 0.052, 0.0024, 0.013) * dropScale * (1.0 - 0.45 * life);
        elongation = 1.1;
        progress01 = 1.0 - life;
        stateTag = 2.0;
        visibility *= 1.0 - smoothstep(0.45, 1.0, life);
    }

    if (visibility <= 0.002)
        return;

    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 tipRel = tipWS - origin;
    vec3 tailRel = tailWS - origin;
    vec4 tipClip = Project(tipRel);
    vec4 tailClip = Project(tailRel);
    if (min(tipClip.w, tailClip.w) <= max(ViewParams.ge_viewRanges.x, 0.025))
        return;

    vec2 tipNdc = tipClip.xy / tipClip.w;
    vec2 tailNdc = tailClip.xy / tailClip.w;
    vec2 screen = max(vec2(textureSize(uSceneColor, 0)), vec2(1.0));
    vec2 deltaPx = (tailNdc - tipNdc) * screen * 0.5;
    float streakPx = min(length(deltaPx), 64.0);
    vec2 axis = streakPx > 0.001 ? deltaPx / length(deltaPx) : vec2(0.0, 1.0);
    vec2 side = vec2(-axis.y, axis.x);

    float focalPixels = 0.5 * screen.y * abs(ViewParams.ge_proj[1][1]);
    float radiusPx = worldRadius * focalPixels / tipClip.w;

    // Out-of-focus Depth-of-Field defocus (mirrors AllWeatherJS precipitation.js).
    float blurPx = 0.0;
    if (pc.dofEnabled > 0.5 && pc.dofApertureMeters > 0.0 && pc.dofMaxRadiusPx > 0.0)
    {
        float limitWorld = 2.0 * pc.dofMaxRadiusPx * tipClip.w / max(focalPixels, 1.0);
        float blurWorld = min(limitWorld, pc.dofApertureMeters * abs(1.0 - tipClip.w / max(pc.dofFocusDistance, 0.1)));
        blurPx = blurWorld * focalPixels / max(tipClip.w, 0.025);
    }
    float effectiveRadius = sqrt(max(radiusPx, 0.85) * max(radiusPx, 0.85) + 0.35 * blurPx * blurPx);
    float energy = clamp((max(radiusPx, 0.85) * max(radiusPx, 0.85)) / max(effectiveRadius * effectiveRadius, 0.01), 0.12, 1.0);
    float rasterRadius = effectiveRadius + 0.9;
    float stretch = 1.0 + (streakPx > 0.1 ? 0.83 * blurPx / streakPx : 0.0);
    float drawnStreak = streakPx * stretch;
    float halfH = rasterRadius * elongation;

    const vec2 corners[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                  vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    vec2 c = corners[gl_VertexIndex % 6];
    float along = mix(-halfH, drawnStreak + halfH, c.y * 0.5 + 0.5);
    vec2 ndc = tipNdc + (side * c.x * rasterRadius + axis * along) * 2.0 / screen;

    float distanceToCamera = length(tipRel - ViewParams.ge_cameraPosRel.xyz);
    float fade = smoothstep(0.05, 0.25, distanceToCamera) *
                 (1.0 - smoothstep(pc.fadeDistance * 0.65, max(pc.fadeDistance, 0.2), distanceToCamera));
    visibility *= fade * mix(1.0, sqrt(energy), smoothstep(0.5, 4.0, blurPx));
    if (visibility <= 0.002)
        return;

    vLocal = vec2(c.x * rasterRadius, along);
    vMeta = vec4(effectiveRadius, drawnStreak, visibility, tipClip.w);
    vPositionRel = tipRel;
    vStyle = vec4(elongation, progress01, blurPx, stateTag);
    gl_Position = vec4(ndc * tipClip.w, tipClip.z, tipClip.w);
}
