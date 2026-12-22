// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
// Thin transparent window panes with simulated colliding/merging raindrops,
// wiped condensation tracks, and procedural fallback when no bindless field is bound.
// @property float waterDropSizeOffset "Water Drop Size Offset" default=0 range=-1.75,1.75
// @property color glassTint "Glass Tint" default=0.96,0.98,1
// @property float dryingTime "Drip Drying Time (s)" default=3 range=0.2,12
// @property float frostEdgeWidth "Frosted Border Width" default=0.08 range=0,0.3
// @property float staticDropStrength "Static Drop Strength" default=0.55 range=0,0.8
// @property float rainIntensity "Rain Intensity" default=0.8 range=0,1
// @property float rainSpeed "Rain Speed" default=1 range=0.1,3
// @property float waterRippleStrength "Water Ripple Strength" default=0.12 range=0,0.5
// @property float waterRippleSize "Water Ripple Size (m)" default=0.1 range=0.025,1
// @property float dropNormalStrength "Drop Normal Strength" default=0.35 range=0,0.8
#define GE_TWO_SIDED_KEEP_NORMAL
#define GE_SURFACE_HAS_CUSTOM_WATER
#include "Includes/water_weather.glsl"
#include "Includes/rain_runoff.glsl"
#include "Includes/surface_rain_beads.glsl"
#include "Includes/frame_linear_clamp_sampler.glsl"
#if !defined(GE_COMPAT_PROFILE)
#include "Includes/bindless_textures.glsl"
#endif
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    float dropSize = GE_WaterDropScale(Light.uWeatherWindCount.y, Props.waterDropSizeOffset);
    float waterTime = Light.uTimeParams.x * Light.uWeatherWindCount.z;
    vec3 n = normalize(sIn.normalWS);
    vec3 outside = sIn.positionWS + n * 0.065;
    float exposure = GE_SurfaceRainExposure(outside, 0.16);
    vec4 weather = GE_WaterWeather(outside, waterTime, exposure);
    float moisture = mix(weather.w, Light.uClimate.y * exposure, Light.uClimate.w);
    vec2 worldSurface = GE_RainSurfaceCoordinates(sIn.positionWS, n);
    vec2 relSurface = GE_RainSurfaceCoordinates(sIn.positionRelWS, n);
    vec3 tangent = abs(n.z) > abs(n.x) ? vec3(1, 0, 0) : vec3(0, 0, 1);

    float wetLens = 0.0;
    float trail = 0.0;
    float simMist = 0.0;
    vec2 slope = vec2(0.0);

#if !defined(GE_COMPAT_PROFILE)
    if (Light.uWeatherWindCount.w >= 1.0)
    {
        uint rainIdx = uint(max(Light.uWeatherWindCount.w - 0.5, 0.0));
        vec2 tileUv = clamp(fract(worldSurface * (0.85 / dropSize)), vec2(0.002), vec2(0.998));
        vec4 simField = textureLod(
            sampler2D(ge_BindlessTextures[nonuniformEXT(rainIdx)], ge_linearClampSampler),
            tileUv, 0.0);
        float activeRain = clamp(Props.rainIntensity * moisture, 0.0, 1.0);
        vec2 simNormal = (simField.rg * 2.0 - 1.0) * Props.dropNormalStrength * 1.45 * activeRain;
        float simLiquid = simField.b * activeRain;
        simMist = simField.a * activeRain * 0.72;
        slope = simNormal;
        wetLens = simLiquid;
        trail = clamp((1.0 - simField.a) * activeRain, 0.0, 1.0);
    }
    else
#endif
    {
        float horizontal = worldSurface.x;
        float lane = floor(horizontal * 13.0);
        float vertical = worldSurface.y * 5.0;
        float bead = 0.0;
        for (int laneNeighbor = -1; laneNeighbor <= 1; ++laneNeighbor)
        for (int neighbor = -1; neighbor <= 1; ++neighbor)
        {
            float cell = floor(vertical) + float(neighbor);
            vec2 id = vec2(lane + float(laneNeighbor), cell);
            float seed = GE_RainHash(id + 17.0);
            GE_RunoffMotion motion = GE_SampleRunoff(id, waterTime,
                                                     Props.rainSpeed * mix(0.18, 0.36, seed));
            vec2 q = vec2(horizontal * 13.0 - id.x - (0.15 + seed * 0.7),
                          vertical - (cell + 1.0 - motion.travel));
            if (abs(q.x) > 0.4 * dropSize || q.y < -0.45 * dropSize || q.y > max(0.5, 0.4 * dropSize))
                continue;
            float enabled = GE_RainActive(id, motion.cycle, Props.rainIntensity * weather.w) *
                            smoothstep(0.0, 0.04, motion.age) * (1.0 - smoothstep(0.96, 1.0, motion.age));
            vec2 shape = q * vec2(8.0, 8.0) / dropSize;
            float head = exp(-dot(shape, shape)) * enabled;
            float sincePass = GE_RunoffTimeSincePass(motion, cell + 1.0 - vertical);
            float remaining = 1.0 - smoothstep(0.0, Props.dryingTime, sincePass);
            trail += exp(-pow(q.x * 12.0 / (dropSize * max(remaining, 0.15)), 2.0)) * smoothstep(0.0, 0.10, q.y) *
                     (1.0 - smoothstep(0.25, 0.48, q.y)) * enabled * remaining;
            bead += head;
            slope += shape * head * Props.dropNormalStrength;
        }
        vec3 largeBeads = GE_SurfaceRainBeads(worldSurface, vec2(22.0), 31.0, Props.rainIntensity * moisture, dropSize);
        vec3 fineBeads = GE_SurfaceRainBeads(worldSurface, vec2(46.0), 101.0, Props.rainIntensity * moisture, dropSize);
        slope += (largeBeads.xy * 1.8 + fineBeads.xy) * Props.staticDropStrength;
        wetLens = clamp(bead + largeBeads.z + fineBeads.z, 0.0, 1.0);
    }

    vec2 windOnPane = vec2(dot(weather.xyz, tangent), weather.y);
    slope += GE_WaterRippleNormal(relSurface, windOnPane, waterTime,
                                 Props.waterRippleSize * dropSize) * Props.waterRippleStrength *
             clamp(wetLens + trail * 0.5, 0.0, 1.0);
    float edge = min(min(sIn.uv0.x, 1.0 - sIn.uv0.x), min(sIn.uv0.y, 1.0 - sIn.uv0.y));
    float frost = Props.frostEdgeWidth > 0.0 ? 1.0 - smoothstep(0.0, Props.frostEdgeWidth, edge) : 0.0;
    o.normalWS = normalize(n + tangent * slope.x + vec3(0, slope.y, 0));
    if (dot(n, sIn.viewDirWS) < 0.0) o.normalWS = -o.normalWS;
    o.baseColor = vec3(0.01);
    o.specularIor = 1.45;
    float baseRough = mix(0.025, 0.34, simMist);
    o.roughness = max(mix(baseRough, 0.018, wetLens), frost * 0.45);
    o.transmissionWeight = 1.0;
    o.transmissionRefractionStrength = mix(0.025, 0.095, wetLens);
    o.transmissionBlur = max(simMist * 4.2 * (1.0 - wetLens), frost * 6.0);
    float lensLight = clamp(dot(slope, vec2(-0.45, 0.8)), -0.10, 0.18);
    o.transmissionColor = Props.glassTint * (1.0 + lensLight);
    o.planarReflectionMask = 0.0;
    return o;
}
