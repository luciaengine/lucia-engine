// Opaque wet-ground surface. One flat mesh blends dry ground, damp banks and
// shallow water; the planar mask controls reflection coverage independently.
// An optional grayscale texture replaces the procedural puddle distribution.
// @texture puddleMask linear
// @property float waterDropSizeOffset "Water Drop Size Offset" default=0 range=-1.75,1.75
// @property bool useMaskTexture "Use Mask Texture" default=false
// @property color groundColor "Dry Ground Color" default=0.18,0.16,0.13
// @property float groundRoughness "Dry Roughness" default=0.88 range=0.4,1
// @property float puddleCoverage "Puddle Coverage" default=0.56 range=0,1
// @property float puddleScale "Puddle Size (m)" default=4.5 range=0.5,12
// @property float edgeSoftness "Wet Edge Width" default=0.08 range=0.01,0.25
// @property float wetDarkening "Wet Ground Darkening" default=0.72 range=0,0.95
// @property float waterRoughness "Water Roughness" default=0.045 range=0.02,0.3
// @property float rainIntensity "Rain Intensity" default=0.7 range=0,1
// @property float rainSpeed "Rain Speed" default=1 range=0.1,3
// @property float rainFieldMinX "Rain Field Min X (m)" default=-10000 range=-10000,10000
// @property float rainFieldMaxX "Rain Field Max X (m)" default=10000 range=-10000,10000
// @property float rainFieldMinZ "Rain Field Min Z (m)" default=-10000 range=-10000,10000
// @property float rainFieldMaxZ "Rain Field Max Z (m)" default=10000 range=-10000,10000
// @property float waterNormalStrength "Water Normal Strength" default=0.035 range=0,0.15
#define GE_SURFACE_HAS_CUSTOM_WATER
// @property float waterNormalScale "Water Normal Size (m)" default=0.6 range=0.1,3
// @property float rippleStrength "Ripple Strength" default=0.4 range=0,0.8
// @property float grainStrength "Ground Grain" default=0.3 range=0,1

#include "Includes/water_weather.glsl"
#include "Includes/water_ripple_pool.glsl"
#include "Includes/surface_rain_ripples.glsl"
#include "Includes/puddle_volume.glsl"

vec3 PuddleFieldOctaves(vec2 p)
{
    // Low frequency basins with smaller bank and crack irregularities, no frame noise.
    return vec3(GE_PuddleNoise(p),
                GE_PuddleNoise(p * 2.13 + 4.7),
                GE_PuddleNoise(p * 5.37 - 2.3));
}
float PuddleField(vec2 p)
{
    vec3 octaves = PuddleFieldOctaves(p);
    return octaves.x * 0.65 + octaves.y * 0.25 + octaves.z * 0.10;
}
SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    float dropSize = GE_WaterDropScale(Light.uWeatherWindCount.y, Props.waterDropSizeOffset);
    float waterTime = Light.uTimeParams.x * Light.uWeatherWindCount.z;
    vec4 weather = GE_WaterWeather(sIn.positionWS, waterTime);
    vec2 worldPos = sIn.positionWS.xz;
    vec2 worldRel = sIn.positionRelWS.xz;
    float field = PuddleField(worldPos / max(Props.puddleScale, 0.5));
    vec3 fieldOctaves = PuddleFieldOctaves(worldPos / max(Props.puddleScale, 0.5));
    vec3 maskUvH = vec3(sIn.uv0, 1.0);
    uint maskSlot = uint(GE_TEXSLOT_puddleMask);
    vec2 maskUv = vec2(dot(sIn.textureST[maskSlot].xyz, maskUvH), dot(sIn.textureST2[maskSlot].xyz, maskUvH));
    vec2 maskDdx = dFdx(maskUv);
    vec2 maskDdy = dFdy(maskUv);
    vec3 hollowProfile = GE_PuddleHollowProfileFromOctaves(fieldOctaves.x, fieldOctaves.y, fieldOctaves.z);
    if (Props.useMaskTexture)
    {
        field = textureGrad(GE_USER_TEXTURE(puddleMask), maskUv, maskDdx, maskDdy).r;
        hollowProfile = vec3(0.35, 0.45, 0.20);
    }
    float waterVolume = clamp(Props.puddleCoverage, 0.0, 1.0) * mix(1.0, Light.uClimate.y, Light.uClimate.w);
    float waterLine = GE_SolvePuddleWaterLine(waterVolume, hollowProfile.x, hollowProfile.y, hollowProfile.z);
    vec2 submersion = GE_PuddleSubmersionAndDamp(field, waterLine, max(Props.edgeSoftness, 0.01));
    float puddle = submersion.x;
    float damp = submersion.y;

    float exposure = GE_SurfaceRainExposure(sIn.positionWS, 0.55);
    puddle *= exposure;
    damp *= exposure;

    // Fine aggregate stays in the ground's albedo. Water levels the normal and
    // roughness; it is a dielectric (IOR 1.333), not a metallic mirror.
    float grain = GE_PuddleNoise(worldPos * 37.0) * 0.6 + GE_PuddleNoise(worldPos * 81.0) * 0.4;
    vec3 dry = Props.groundColor * mix(1.0, 0.65 + 0.7 * grain, Props.grainStrength);
    o.baseColor = dry * (1.0 - clamp(Props.wetDarkening, 0.0, 0.95) * damp);
    o.metallic = 0.0;
    o.roughness = mix(Props.groundRoughness, Props.waterRoughness, puddle);
    o.specularIor = mix(1.5, 1.333, puddle);
    vec3 rain = GE_SurfaceRainRipples(sIn.positionWS, sIn.positionRelWS, sIn.viewVectorWS, Props.rainIntensity, dropSize,
        Props.rainSpeed * Light.uWeatherWindCount.z,
        vec4(Props.rainFieldMinX, Props.rainFieldMinZ, Props.rainFieldMaxX, Props.rainFieldMaxZ));
    vec2 microNormal = GE_WaterRippleNormal(worldRel, weather.xz, waterTime,
                                           Props.waterNormalScale * dropSize);
    vec2 poolSlope = GE_SampleWaterRipplePoolSlope(sIn.positionWS);
    vec2 slope = (rain.xy * Props.rippleStrength + microNormal * Props.waterNormalStrength - poolSlope) * puddle;
    slope *= min(1.0, 0.35 / max(length(slope), 0.0001));
    o.normalWS = normalize(sIn.normalWS + vec3(-slope.x, 0, -slope.y));
    o.baseColor += vec3(0.14, 0.15, 0.16) * rain.z * (1.0 - puddle);
    o.planarReflectionMask = puddle;
    return o;
}
