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
#include "Includes/rain_impacts.glsl"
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
// Each cell has a separate impact clock shared with its falling rain card.
// Neighbor cells keep rings continuous across tile boundaries.
vec4 PuddleRain(vec2 world, vec2 worldRel, float seconds, float dropSize, float groundY)
{
    vec2 cell = floor(world / GE_RAIN_CELL_SIZE);
    // Different loop iterations address different hashed centers on either side
    // of a cell boundary. Derive filtering from continuous relative coordinates,
    // never from per-cell distance or 32-bit world coordinates, or quad derivatives step/reveal the grid.
    float pixelWidth = max(length(dFdx(worldRel)), length(dFdy(worldRel)));
    vec2 slope = vec2(0);
    float rings = 0.0, roadSplash = 0.0;
    int reach = dropSize > 1.0 ? 2 : 1;
    for (int y = -reach; y <= reach; ++y)
    for (int x = -reach; x <= reach; ++x)
    {
        vec2 id = cell + vec2(x, y);
        GE_RainImpact impact = GE_SampleRainImpact(id, seconds, Props.rainSpeed);
        vec2 center = impact.center;
        // Match the authored rain field so every shader impact has a falling
        // drop and a splash at the same position; outer dry cells stay quiet.
        if (center.x < Props.rainFieldMinX || center.x >= Props.rainFieldMaxX ||
            center.y < Props.rainFieldMinZ || center.y >= Props.rainFieldMaxZ)
            continue;
        float age = impact.phase, cycle = impact.cycle;
        float impactEnabled = GE_RainActive(id, cycle, Props.rainIntensity *
            GE_WaterWeather(vec3(center.x, groundY, center.y), seconds).w);
        vec2 delta = world - center;
        float d = length(delta);
        // Break up overlapping wave fronts for large storm drops. The
        // wavelength stays fixed for each impact as the crest spreads.
        float storm = smoothstep(1.0, 1.28, dropSize) * smoothstep(0.6, 0.94, Props.rainIntensity);
        float waveScale = dropSize * mix(1.0, 0.36 + 0.36 * GE_RainHash(id + cycle), storm);
        float radius = age * 0.48 * waveScale;
        float fade = (1.0 - age) * (1.0 - age) * smoothstep(0.0, 0.045, age) * impactEnabled;
        float width = max(0.018 * waveScale, pixelWidth * 1.25);
        float ring = exp(-pow((d - radius) / width, 2.0));
        float second = exp(-pow((d - radius + 0.065 * waveScale) / width, 2.0)) * 0.45;
        rings += (ring + second) * fade;
        float waveWidth = max(0.04 * waveScale, pixelWidth * 1.5);
        float q = (d - radius) / waveWidth;
        float q2 = (d - radius + 0.09 * waveScale) / waveWidth;
        float wave = -q * exp(-q * q) - q2 * exp(-q2 * q2) * 0.45;
        slope += delta / max(d, 0.001) * wave * fade;
        // Dry-ground marks fade continuously over 120 ms. Keep their energy
        // bounded when filtering a small impact at a grazing view angle.
        float splashLife = clamp(impact.secondsSinceImpact / 0.12, 0.0, 1.0);
        float splashRadius = (0.012 + impact.secondsSinceImpact * 0.20) * dropSize;
        float splashWidth = max(0.008 * dropSize, pixelWidth);
        float splashFade = (1.0 - splashLife) * (1.0 - splashLife);
        roadSplash += exp(-pow((d - splashRadius) / splashWidth, 2.0)) *
                      (0.008 * dropSize / splashWidth) * splashFade * impactEnabled;
    }
    return vec4(slope, min(rings, 1.0), min(roadSplash, 1.0));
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
    vec4 rain = PuddleRain(worldPos, worldRel, waterTime, dropSize, sIn.positionWS.y);
    vec2 microNormal = GE_WaterRippleNormal(worldRel, weather.xz, waterTime,
                                           Props.waterNormalScale * dropSize);
    vec2 poolSlope = GE_SampleWaterRipplePoolSlope(sIn.positionWS);
    vec2 slope = (rain.xy * Props.rippleStrength + microNormal * Props.waterNormalStrength - poolSlope) * puddle;
    slope *= min(1.0, 0.35 / max(length(slope), 0.0001));
    o.normalWS = normalize(sIn.normalWS + vec3(-slope.x, 0, -slope.y));
    o.baseColor += vec3(0.14, 0.15, 0.16) * rain.w * (1.0 - puddle);
    o.planarReflectionMask = puddle;
    return o;
}
