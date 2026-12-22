#version 450
#include "Includes/rain_streak_params.glsl"
#include "Includes/rain_impacts.glsl"
#define GE_WEATHER_LIGHT RainLights
#define GE_WATER_WEATHER_VERTEX
#include "Includes/water_weather.glsl"
#include "Includes/view_origin.glsl"

layout(location = 0) noperspective out vec2 vCoord;
layout(location = 1) flat out vec4 vShape;
layout(location = 2) flat out vec3 vPositionRel;
layout(set = 0, binding = 0) uniform sampler2D uSceneColor;

// relative: a position relative to the render origin.
vec4 Project(vec3 relative)
{
    vec4 clip = ViewParams.ge_proj * (ViewParams.ge_viewRel * vec4(relative, 1.0));
    // Composited after TAA: use the resolved, unjittered camera.
    clip.xy -= ViewParams.ge_taaJitter.xy * clip.w;
    return clip;
}

void main()
{
    vCoord = vec2(0.0);
    vShape = vec4(0.0);
    vPositionRel = vec3(0.0);
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    int columns = max(pc.cellCountX, 1);
    if (gl_InstanceIndex >= columns * max(pc.cellCountZ, 0))
        return;
    vec2 id = vec2(pc.cellMinX + gl_InstanceIndex % columns,
                   pc.cellMinZ + gl_InstanceIndex / columns);
    int subQuad = gl_VertexIndex / 6;
    bool splash = (subQuad == 1);
    int layer = (subQuad >= 2) ? (subQuad - 1) : 0;
    vec2 layerSeed = id + vec2(float(layer) * 13.7, float(layer) * 29.3);
    GE_RainImpact impact = GE_SampleRainImpact(layerSeed, pc.shaderAnimationTime, pc.rainSpeed);
    if (layer >= 1)
    {
        vec2 subJitter = vec2(GE_RainHash(layerSeed + 3.1), GE_RainHash(layerSeed + 17.9));
        impact.center = (id + 0.10 + 0.80 * subJitter) * GE_RAIN_CELL_SIZE;
    }
    float height = max(pc.fallHeight, 0.01);
    float dropScale = GE_WaterDropScale(pc.waterDropSize, pc.fallingRainSizeOffset);
    float lengthScale = (dropScale < 1.0)
                            ? mix(0.65, 1.0, (dropScale - 0.25) / 0.75)
                            : mix(1.0, 1.35, dropScale - 1.0);
    float diameterScale = dropScale * mix(1.0, 2.5, clamp(dropScale - 1.0, 0.0, 1.0));
    float exposure = clamp(pc.shutterSeconds, 0.0, 0.05) * lengthScale;
    float landingHeight;
    if (!GE_RainSurfaceHeight(impact.center, landingHeight))
        landingHeight = pc.groundHeight;
    vec3 landing = vec3(impact.center.x, landingHeight + 0.002, impact.center.y);
    float fallDistance = pc.groundHeight + height - landing.y;
    if (fallDistance <= 0.0)
        return;
    float cycle = impact.cycle + (splash ? 0.0 : 1.0);
    vec4 weather = GE_WaterWeather(landing, pc.shaderAnimationTime);
    if (GE_RainActive(layerSeed, cycle, pc.rainIntensity * weather.w) == 0.0)
        return;

    vec3 tip, tail;
    float visibility;
    if (splash)
    {
        float age = impact.secondsSinceImpact;
        float launch = mix(0.9, 1.35, GE_RainHash(layerSeed + cycle));
        float lifetime = 2.0 * launch / 9.81;
        if (age >= lifetime)
            return;
        float angle = 6.2831853 * GE_RainHash(layerSeed + cycle + 12.7);
        vec2 lateral = vec2(cos(angle), sin(angle)) * 0.30;
        tip = landing + vec3(lateral.x, launch - 4.905 * age, lateral.y) * age;
        tail = tip;
        visibility = 1.0 - smoothstep(0.55 * lifetime, lifetime, age);
    }
    else
    {
        float fallSpeed = max(fallDistance * 0.55, 8.5) * mix(0.82, 1.28, GE_RainHash(layerSeed + 73.1));
        vec3 velocity = vec3(weather.x * 0.75, -fallSpeed, weather.z * 0.75);
        float travelTime = fallDistance / max(fallSpeed, 0.001);
        float remaining = (1.0 - impact.phase) * travelTime;
        tip = landing - velocity * remaining;
        tail = tip - velocity * min(exposure, impact.phase * travelTime);
        if (GE_RainSheltered(tip))
            return;
        visibility = smoothstep(0.0, max(exposure / max(travelTime, 0.001), 0.001), impact.phase);
    }
    // The impact cells are world space; the streak is drawn relative to the render origin.
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    vec3 tipRel = tip - origin;
    vec3 tailRel = tail - origin;
    vec4 tipClip = Project(tipRel);
    vec4 tailClip = Project(tailRel);
    if (min(tipClip.w, tailClip.w) <= max(ViewParams.ge_viewRanges.x, 0.025))
        return;
    vec2 tipNdc = tipClip.xy / tipClip.w;
    vec2 tailNdc = tailClip.xy / tailClip.w;
    vec4 previous = ViewParams.ge_prevViewProjRel * vec4(tailRel, 1.0);
    if (previous.w > 0.025 && pc.frameDeltaTime > 0.0001 && pc.frameDeltaTime < 0.2)
    {
        vec2 cameraMotion = previous.xy / previous.w - tailNdc;
        // Camera cuts must not stretch rain across the screen.
        if (length(cameraMotion) < 0.2)
            tailNdc += cameraMotion * clamp(exposure / pc.frameDeltaTime, 0.0, 2.0);
    }
    // The resolved target may be larger than ViewParams' internal TAA extent.
    vec2 screen = max(vec2(textureSize(uSceneColor, 0)), vec2(1.0));
    vec2 deltaPx = (tailNdc - tipNdc) * screen * 0.5;
    float streakPixels = length(deltaPx);
    vec2 axis = streakPixels > 0.001 ? deltaPx / streakPixels : vec2(0.0, 1.0);
    streakPixels = min(streakPixels, 180.0);
    vec2 side = vec2(-axis.y, axis.x);
    float diameter = clamp(pc.dropDiameter, 0.0005, 0.006) *
                     diameterScale * mix(0.7, 1.3, GE_RainHash(layerSeed + cycle));
    if (splash)
        diameter *= 2.0;
    float radius = diameter * abs(ViewParams.ge_proj[1][1]) * screen.y * 0.25 / tipClip.w;
    float rasterRadius = max(radius, 0.45) + 0.75;
    const vec2 corners[6] = vec2[6](vec2(-1, 0), vec2(1, 0), vec2(1, 1),
                                  vec2(-1, 0), vec2(1, 1), vec2(-1, 1));
    vec2 corner = corners[gl_VertexIndex % 6];
    float along = mix(-rasterRadius, streakPixels + rasterRadius, corner.y);
    vec2 ndc = tipNdc + (side * corner.x * rasterRadius + axis * along) * 2.0 / screen;
    float distanceToCamera = length(tipRel - ViewParams.ge_cameraPosRel.xyz);
    float fade = smoothstep(0.12, 0.65, distanceToCamera) *
                 (1.0 - smoothstep(pc.fadeDistance * 0.65, max(pc.fadeDistance, 0.1), distanceToCamera));
    float dropOpacity = mix(0.65, 1.0, GE_RainHash(layerSeed + cycle + 5.1));
    vCoord = vec2(corner.x * rasterRadius, along);
    vShape = vec4(radius, streakPixels, clamp(pc.opacity, 0.0, 1.0) * dropOpacity * fade * visibility, tipClip.w);
    vPositionRel = tipRel;
    gl_Position = vec4(ndc * tipClip.w, tipClip.z, tipClip.w);
}
