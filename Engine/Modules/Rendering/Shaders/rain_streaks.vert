#version 450
// Rain streaks, multi-jet ground splashes, expanding splash rings, roof occlusion,
// and optical Depth-of-Field defocus (defocus math and ring/jet shapes adapted from
// maxliebscher/AllWeatherJS, MIT License, Copyright (c) 2026 Max Liebscher).
#include "Includes/rain_streak_params.glsl"
#include "Includes/rain_impacts.glsl"
#define GE_WEATHER_LIGHT RainLights
#define GE_WATER_WEATHER_VERTEX
#include "Includes/water_weather.glsl"
#include "Includes/view_origin.glsl"

layout(location = 0) noperspective out vec2 vCoord;
layout(location = 1) flat out vec4 vShape;  // x = radiusPx, y = streakPx, z = opacity, w = viewDist
layout(location = 2) flat out vec3 vPositionRel;
layout(location = 3) flat out vec4 vEffect; // x = blurPx, y = kind (0=streak, 1=jet, 2=ring), z = phase01, w = energyScale
layout(location = 4) noperspective out float vFragViewDist;
layout(set = 0, binding = 0) uniform sampler2D uSceneColor;

// relative: a position relative to the render origin.
vec4 Project(vec3 relative)
{
    vec4 clip = ViewParams.ge_proj * (ViewParams.ge_viewRel * vec4(relative, 1.0));
    // Composited after TAA: use the resolved, unjittered camera.
    clip.xy -= ViewParams.ge_taaJitter.xy * clip.w;
    return clip;
}

float ComputeDefocusPx(float viewDepth, float focalPixels)
{
    if (pc.dofEnabled <= 0.5 || pc.dofApertureMeters <= 0.0 || pc.dofMaxRadiusPx <= 0.0)
        return 0.0;
    float limitWorld = 2.0 * pc.dofMaxRadiusPx * viewDepth / max(focalPixels, 1.0);
    float blurWorld = min(limitWorld, pc.dofApertureMeters * abs(1.0 - viewDepth / max(pc.dofFocusDistance, 0.1)));
    return blurWorld * focalPixels / max(viewDepth, 0.025);
}

void main()
{
    vCoord = vec2(0.0);
    vShape = vec4(0.0);
    vPositionRel = vec3(0.0);
    vEffect = vec4(0.0);
    vFragViewDist = 0.0;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    int columns = max(pc.cellCountX, 1);
    if (gl_InstanceIndex >= columns * max(pc.cellCountZ, 0))
        return;
    vec2 id = vec2(pc.cellMinX + gl_InstanceIndex % columns,
                   pc.cellMinZ + gl_InstanceIndex / columns);
    int subQuad = gl_VertexIndex / 6;
    if (pc.rainIntensity < 0.0)
    {
        // Six independent trajectories per cell. Wrap vertically in world space, outside the visible band.
        vec2 key = id + float(subQuad) * vec2(53.3,17.7);
        float seed = GE_RainHash(key);
        float coverage = smoothstep(seed, seed + 0.045, RainLights.uSnowCover.y);
        if (coverage <= 0.0)
            return;
        float t = pc.shaderAnimationTime;
        vec3 camera = ViewParams.ge_cameraPosRel.xyz + GE_ViewOriginOf(ViewParams.ge_renderOrigin);
        float phase = GE_RainHash(key + 11.0) * 6.2831853;
        float speed = mix(0.55,1.65, GE_RainHash(key + 19.0));
        float relativeY = mod(phase * 2.0 - t * speed - camera.y + 6.0, 12.0) - 6.0;
        vec2 xz = (id + vec2(GE_RainHash(key + 1.0), GE_RainHash(key + 3.0))) * GE_RAIN_CELL_SIZE;
        vec3 point = vec3(xz.x, camera.y + relativeY, xz.y);
        vec2 wind = GE_ResolveWeatherWind(point, GE_DefaultWind()).velocity.xz;
        point.xz += 0.27 * vec2(sin(t * 1.1 + phase), cos(t * 1.31 + phase))
                  + 0.08 * vec2(cos(phase + t * 2.7),sin(phase + t * 2.1))
                  - clamp(wind,vec2(-4.0),vec2(4.0)) * (0.57 * sin(phase - t * speed * 0.35));
        float d = length(point - camera);
        if (d > 11.8 || GE_RainSheltered(point))
            return;
        vPositionRel = point - GE_ViewOriginOf(ViewParams.ge_renderOrigin);
        vec4 clip = Project(vPositionRel);
        if (clip.w < 0.12)
            return;
        vec2 dims = vec2(textureSize(uSceneColor, 0));
        float focal = 0.5 * dims.y * abs(ViewParams.ge_proj[1][1]);
        float blur = ComputeDefocusPx(clip.w, focal);
        float radius = RainLights.uSnowOptics.x * mix(0.38,0.95,GE_RainHash(key + 35.0)) * focal / clip.w;
        float pixels = clamp(radius + blur, 0.85, 30.0);
        float fade = smoothstep(0.12,0.6,d) * (1.0 - smoothstep(7.5,11.8,d))
                   * (1.0 - smoothstep(4.6,6.0,abs(relativeY)));
        const vec2 quad[6] = vec2[6](vec2(-1,-1),vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(1,1),vec2(-1,1));
        vCoord = quad[gl_VertexIndex % 6];
        vShape = vec4(pixels, 0.0, coverage * fade * min(1.0, radius*radius/(pixels*pixels)), clip.w);
        vEffect = vec4(blur, 3.0, phase + t * (seed - 0.5), seed);
        vFragViewDist = clip.w;
        clip.xy += vCoord * (2.0 * pixels / dims) * clip.w;
        gl_Position = clip;
        return;
    }
    bool splash = (subQuad == 1);
    bool ring = (subQuad == 5);
    int layer = (subQuad >= 2 && subQuad <= 4) ? (subQuad - 1) : 0;
    vec2 layerSeed = id + vec2(float(layer) * 13.7, float(layer) * 29.3);
    GE_RainImpact impact = GE_SampleRainImpact(layerSeed, pc.shaderAnimationTime, pc.rainSpeed);
    if (layer >= 1)
    {
        vec2 subJitter = vec2(GE_RainHash(layerSeed + 3.1), GE_RainHash(layerSeed + 17.9));
        impact.center = (id + 0.10 + 0.80 * subJitter) * GE_RAIN_CELL_SIZE;
    }
    float height = max(pc.fallHeight, 0.01);
    float exposure = clamp(pc.shutterSeconds, 0.0, 0.05);
    float landingHeight;
    if (!GE_RainSurfaceHeight(impact.center, landingHeight))
        landingHeight = pc.groundHeight;
    vec3 landing = vec3(impact.center.x, landingHeight + 0.002, impact.center.y);
    float fallDistance = pc.groundHeight + height - landing.y;
    if (fallDistance <= 0.0)
        return;
    float cycle = impact.cycle + ((splash || ring) ? 0.0 : 1.0);
    vec4 weather = GE_WaterWeather(landing, pc.shaderAnimationTime);
    if (GE_RainActive(layerSeed, cycle, pc.rainIntensity * weather.w) == 0.0)
        return;

    vec2 screen = max(vec2(textureSize(uSceneColor, 0)), vec2(1.0));
    float focalPixels = 0.5 * screen.y * abs(ViewParams.ge_proj[1][1]);
    vec3 origin = GE_ViewOriginOf(ViewParams.ge_renderOrigin);
    float dropScale = GE_WaterDropScale(pc.waterDropSize, pc.fallingRainSizeOffset);
    float lengthScale = mix(0.65, 1.35, clamp((dropScale - 0.25) / 1.75, 0.0, 1.0));
    const vec2 corners[6] = vec2[6](vec2(-1, 0), vec2(1, 0), vec2(1, 1),
                                    vec2(-1, 0), vec2(1, 1), vec2(-1, 1));
    vec2 corner = corners[gl_VertexIndex % 6];

    // Sub-quad 5 (expanding water rings) is intentionally skipped here because this pass has
    // no surface-wetness/puddle mask; puddle_ground.glsl and rain_wet_object.glsl emit
    // puddle-masked expanding rings strictly on wet water pools, while sub-quad 1 renders
    // small impact splashes on all exposed surfaces.
    if (ring)
        return;

    vec3 tip, tail;
    float visibility;
    if (splash)
    {
        float age = impact.secondsSinceImpact;
        float lifetime = 0.165;
        if (age < 0.0 || age >= lifetime)
            return;
        float phase = clamp(age / lifetime, 0.0, 1.0);
        if (GE_RainSheltered(landing + vec3(0.0, 0.02, 0.0)))
            return;
        float size = (0.72 + 0.45 * GE_RainHash(layerSeed + cycle)) * dropScale;
        float crownH = (0.042 + sin(3.14159265 * phase) * 0.115) * size;
        float crownW = (0.055 + 0.145 * phase) * size;
        vec3 baseRel = landing - origin;
        vec4 baseClip = Project(baseRel);
        if (baseClip.w <= max(ViewParams.ge_viewRanges.x, 0.025))
            return;
        vec3 rightWS = normalize(vec3(ViewParams.ge_viewRel[0][0], ViewParams.ge_viewRel[1][0], ViewParams.ge_viewRel[2][0]));
        vec3 upWS = vec3(0.0, 1.0, 0.0);
        vec3 worldRel = baseRel + rightWS * (corner.x * crownW) + upWS * (corner.y * crownH);
        vec4 clip = Project(worldRel);
        float distanceToCamera = length(baseRel - ViewParams.ge_cameraPosRel.xyz);
        float fade = smoothstep(0.02, 0.14, distanceToCamera) *
                     (1.0 - smoothstep(pc.fadeDistance * 0.65, max(pc.fadeDistance, 0.1), distanceToCamera));
        float blurPx = ComputeDefocusPx(baseClip.w, focalPixels);
        vCoord = vec2(corner.x, corner.y * 2.0 - 1.0);
        vShape = vec4(crownW, crownH, clamp(pc.opacity, 0.0, 1.0) * 0.42 * fade * (1.0 - phase), baseClip.w);
        vPositionRel = baseRel;
        vEffect = vec4(blurPx, 1.0, phase, 1.0);
        vFragViewDist = clip.w;
        gl_Position = clip;
        return;
    }

    float fallSpeed = max(fallDistance * 0.55, 8.5) * mix(0.82, 1.28, GE_RainHash(layerSeed + 73.1));
    vec3 velocity = vec3(weather.x * 0.75, -fallSpeed, weather.z * 0.75);
    float travelTime = fallDistance / max(fallSpeed, 0.001);
    float remaining = (1.0 - impact.phase) * travelTime;
    tip = landing - velocity * remaining;
    tail = tip - velocity * min(exposure * lengthScale, impact.phase * travelTime);
    if (GE_RainSheltered(tip))
        return;
    visibility = smoothstep(0.0, max(exposure / max(travelTime, 0.001), 0.001), impact.phase);

    // The impact cells are world space; the streak is drawn relative to the render origin.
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
    vec2 deltaPx = (tailNdc - tipNdc) * screen * 0.5;
    float streakPixels = length(deltaPx);
    vec2 axis = streakPixels > 0.001 ? deltaPx / streakPixels : vec2(0.0, 1.0);
    streakPixels = min(streakPixels, 180.0);
    vec2 side = vec2(-axis.y, axis.x);
    float diameterScale = dropScale * mix(1.0, 2.5, clamp(dropScale - 1.0, 0.0, 1.0));
    float diameter = clamp(pc.dropDiameter, 0.0005, 0.006) *
                     diameterScale * mix(0.7, 1.3, GE_RainHash(layerSeed + cycle));
    float radius = diameter * abs(ViewParams.ge_proj[1][1]) * screen.y * 0.25 / tipClip.w;

    // Optical Depth-of-Field defocus (mirrors AllWeatherJS precipitation.js).
    float blurPx = ComputeDefocusPx(tipClip.w, focalPixels);
    float rawWidthPx = max(2.0 * radius, 0.01);
    float defocusedRadius = radius;
    float stretch = 1.0;
    float energyScale = 1.0;
    if (blurPx > 0.01)
    {
        float defocusedWidth = max(2.15, sqrt(rawWidthPx * rawWidthPx + 1.32 * blurPx * blurPx));
        defocusedRadius = 0.5 * defocusedWidth;
        stretch = 1.0 + 0.83 * blurPx / max(streakPixels, 1.0);
        float unresolved = clamp(1.0 - rawWidthPx / 1.72, 0.0, 1.0);
        energyScale = pow(rawWidthPx / defocusedWidth, 0.74) * (1.0 + 2.45 * unresolved) / stretch;
    }

    float drawnStreak = min(streakPixels * stretch, 240.0);
    float rasterRadius = max(defocusedRadius, 0.45) + 0.75;
    float along = mix(-rasterRadius, drawnStreak + rasterRadius, corner.y);
    vec2 ndc = tipNdc + (side * corner.x * rasterRadius + axis * along) * 2.0 / screen;
    float distanceToCamera = length(tipRel - ViewParams.ge_cameraPosRel.xyz);
    float fade = smoothstep(0.03, 0.18, distanceToCamera) *
                 (1.0 - smoothstep(pc.fadeDistance * 0.65, max(pc.fadeDistance, 0.1), distanceToCamera));
    float dropOpacity = mix(0.65, 1.0, GE_RainHash(layerSeed + cycle + 5.1));
    vCoord = vec2(corner.x * rasterRadius, along);
    vShape = vec4(defocusedRadius, drawnStreak, clamp(pc.opacity, 0.0, 1.0) * dropOpacity * fade * visibility, tipClip.w);
    vPositionRel = tipRel;
    vEffect = vec4(blurPx, 0.0, 0.0, clamp(energyScale, 0.15, 2.0));
    vFragViewDist = tipClip.w;
    gl_Position = vec4(ndc * tipClip.w, tipClip.z, tipClip.w);
}
