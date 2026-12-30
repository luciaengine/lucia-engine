#ifndef GE_SURFACE_DEFORMATION_GLSL
#define GE_SURFACE_DEFORMATION_GLSL

// Shared multi-surface deformation, puddle pooling, ice seams, carry-over darkening/gloss,
// skid-mark tinting, and surface-matched dust/spray tint helpers.
// Reuses puddle_volume.glsl and winter_ice.glsl without requiring global descriptor bindings.
// Track/rut/spray shading models adapted from diffusionstudio/fuji-drift
// (src/{tracks,ruts,dust,spray}.ts, MIT License, Copyright (c) 2026 Diffusion Studio Inc.).
// See THIRD_PARTY_NOTICES.md.

#include "puddle_volume.glsl"
#include "winter_ice.glsl"

const int GE_SURFACE_DRY_ASPHALT = 0;
const int GE_SURFACE_DRY_DIRT_GRAVEL = 1;
const int GE_SURFACE_WET_PUDDLE = 2;
const int GE_SURFACE_MUD = 3;
const int GE_SURFACE_SNOW = 4;
const int GE_SURFACE_SLUSH = 5;
const int GE_SURFACE_ICE = 6;
const int GE_SURFACE_DRY_SAND = 7;
const int GE_SURFACE_WET_SAND = 8;
const int GE_SURFACE_GRASS_FOLIAGE = 9;
const int GE_SURFACE_SHALLOW_WATER = 10;

struct GE_SurfaceDeformationInput
{
    vec3 albedo;
    float roughness;
    vec3 normalWS;
    float metallic;
    vec2 worldXZ;
    // (Depth [-MaxDepth..0], Rim [0..MaxRim], Compaction [0..1], RecoveryRate)
    vec4 groundDeform;
    // (NormalX, NormalY, NormalZ, HeightMeters)
    vec4 rippleNormalHeight;
    int stateId;
    float wetness;
    float hollowDepth;
    float snowDepth;
    float carryOverCoating;
    int carryOverSourceState;
    float skidMask;
    float trampleStrength;
};

struct GE_SurfaceDeformationResult
{
    vec3 albedo;
    float roughness;
    vec3 normalWS;
    float heightOffset;
    float puddleMask;
    float dampMask;
    float iceMask;
};

float GE_ComputeSurfaceHeightOffset(vec4 groundDeform)
{
    return groundDeform.x + groundDeform.y;
}

// Returns vec4(color.rgb, baseOpacity) matching Engine/Weather/MultiSurfaceDeformationField.cpp.
vec4 GE_SurfaceSkidTint(int stateId)
{
    if (stateId == GE_SURFACE_DRY_DIRT_GRAVEL)
        return vec4(0.26, 0.20, 0.14, 0.52);
    if (stateId == GE_SURFACE_WET_PUDDLE)
        return vec4(0.04, 0.045, 0.055, 0.62);
    if (stateId == GE_SURFACE_MUD)
        return vec4(0.19, 0.12, 0.07, 0.85);
    if (stateId == GE_SURFACE_SNOW)
        return vec4(0.50, 0.60, 0.72, 0.78);
    if (stateId == GE_SURFACE_SLUSH)
        return vec4(0.30, 0.29, 0.27, 0.80);
    if (stateId == GE_SURFACE_ICE)
        return vec4(0.86, 0.93, 0.98, 0.68);
    if (stateId == GE_SURFACE_DRY_SAND)
        return vec4(0.64, 0.54, 0.36, 0.60);
    if (stateId == GE_SURFACE_WET_SAND)
        return vec4(0.38, 0.31, 0.21, 0.76);
    if (stateId == GE_SURFACE_GRASS_FOLIAGE)
        return vec4(0.24, 0.28, 0.12, 0.65);
    if (stateId == GE_SURFACE_SHALLOW_WATER)
        return vec4(0.72, 0.84, 0.90, 0.45);
    return vec4(0.055, 0.055, 0.060, 0.75);
}

// Returns vec4(dustOrSprayTint.rgb, emissionScale) matching MultiSurfaceDeformationField.cpp.
vec4 GE_SurfaceDustTint(int stateId)
{
    if (stateId == GE_SURFACE_DRY_DIRT_GRAVEL)
        return vec4(0.56, 0.45, 0.32, 1.00);
    if (stateId == GE_SURFACE_WET_PUDDLE)
        return vec4(0.72, 0.78, 0.84, 1.15);
    if (stateId == GE_SURFACE_MUD)
        return vec4(0.31, 0.20, 0.12, 1.25);
    if (stateId == GE_SURFACE_SNOW)
        return vec4(0.89, 0.93, 0.98, 1.35);
    if (stateId == GE_SURFACE_SLUSH)
        return vec4(0.52, 0.51, 0.49, 1.05);
    if (stateId == GE_SURFACE_ICE)
        return vec4(0.82, 0.91, 0.99, 0.70);
    if (stateId == GE_SURFACE_DRY_SAND)
        return vec4(0.79, 0.69, 0.48, 1.20);
    if (stateId == GE_SURFACE_WET_SAND)
        return vec4(0.49, 0.41, 0.28, 0.65);
    if (stateId == GE_SURFACE_GRASS_FOLIAGE)
        return vec4(0.36, 0.46, 0.19, 0.75);
    if (stateId == GE_SURFACE_SHALLOW_WATER)
        return vec4(0.78, 0.88, 0.95, 1.40);
    return vec4(0.24, 0.24, 0.26, 0.55);
}

// Computes vec2(puddleMask, dampMask) using the shared volume-conserving hollow solver.
vec2 GE_ApplyRutWaterPooling(float depressionDepth, float wetness, float hollowDepth, float edgeSoftness)
{
    float w = clamp(wetness, 0.0, 1.0);
    float hollow = clamp(hollowDepth, 0.0, 1.0);
    float rut = clamp(depressionDepth, 0.0, 1.0);
    vec3 profile = GE_PuddleHollowProfileFromOctaves(hollow, rut, rut * 0.65);
    float waterLine = GE_SolvePuddleWaterLine(w * clamp(0.35 + 0.65 * max(hollow, rut), 0.0, 1.0),
                                              profile.x, profile.y, profile.z);
    float effectiveDepth = clamp(max(hollow, rut * 1.25), 0.0, 1.0);
    return GE_PuddleSubmersionAndDamp(effectiveDepth, waterLine, edgeSoftness);
}

// Blends crystalline ice sheen, Voronoi fracture veins, and bright scrape scratches.
void GE_BlendIceSurface(vec2 worldXZ,
                        float iceDepth,
                        float iceMask,
                        float scrapeMask,
                        inout vec3 albedo,
                        inout float roughness,
                        inout vec3 normalWS)
{
    float amount = clamp(iceMask, 0.0, 1.0);
    if (amount <= 0.001)
        return;

    float powder = 0.0;
    vec3 iceColor = GE_IceColor(worldXZ * 0.85, max(iceDepth, 0.0), powder);
    float seam = 1.0 - smoothstep(0.002, 0.025, GE_IceSeam(worldXZ * 1.4));
    vec3 scrapeColor = GE_SurfaceSkidTint(GE_SURFACE_ICE).rgb;
    float scrape = clamp(scrapeMask, 0.0, 1.0);
    vec3 blendedIce = mix(iceColor, scrapeColor, scrape * 0.8);
    float iceRough = mix(0.055, 0.32, clamp(powder + scrape * 0.65 + seam * 0.2, 0.0, 1.0));
    albedo = mix(albedo, blendedIce, amount * 0.82);
    roughness = mix(roughness, iceRough, amount);
#if !defined(GE_COMPAT_PROFILE)
    vec3 seamTilt = normalize(vec3(seam * 0.04, 1.0, scrape * 0.06));
    normalWS = normalize(mix(normalWS, seamTilt, amount * 0.25));
#endif
}

// Applies carry-over darkening/gloss (wet/mud/wet-sand) or pale dusting (snow/slush).
void GE_ApplyCarryOverTrail(inout vec3 albedo, inout float roughness, int sourceState, float coating01)
{
    float c = clamp(coating01, 0.0, 1.0);
    if (c <= 0.001)
        return;

    vec4 tint = GE_SurfaceSkidTint(sourceState);
    if (sourceState == GE_SURFACE_SNOW || sourceState == GE_SURFACE_ICE)
    {
        albedo = mix(albedo, tint.rgb, c * 0.65);
        roughness = mix(roughness, 0.72, c * 0.55);
    }
    else if (sourceState == GE_SURFACE_MUD || sourceState == GE_SURFACE_SLUSH || sourceState == GE_SURFACE_WET_SAND)
    {
        albedo = mix(albedo, tint.rgb, c * 0.75);
        roughness = mix(roughness, 0.24, c * 0.70);
    }
    else
    {
        albedo = mix(albedo, albedo * 0.55, c * 0.70);
        roughness = mix(roughness, 0.14, c * 0.80);
    }
}

GE_SurfaceDeformationResult GE_ApplySurfaceDeformation(GE_SurfaceDeformationInput inSurface)
{
    GE_SurfaceDeformationResult result;
    result.albedo = inSurface.albedo;
    result.roughness = clamp(inSurface.roughness, 0.04, 1.0);
    result.normalWS = normalize(inSurface.normalWS);
    result.heightOffset = GE_ComputeSurfaceHeightOffset(inSurface.groundDeform);
    result.puddleMask = 0.0;
    result.dampMask = 0.0;
    result.iceMask = 0.0;

    float rutDepth01 = clamp(-inSurface.groundDeform.x * 3.0, 0.0, 1.0);
    float compaction = clamp(inSurface.groundDeform.z, 0.0, 1.0);
    float wet = clamp(inSurface.wetness, 0.0, 1.0);

    vec2 pooling = GE_ApplyRutWaterPooling(rutDepth01, wet, inSurface.hollowDepth, 0.08);
    result.puddleMask = pooling.x;
    result.dampMask = pooling.y;

    // General darkening and gloss reduction in damp areas.
    if (result.dampMask > 0.001)
    {
        result.albedo *= mix(1.0, 0.58, result.dampMask * 0.85);
        result.roughness = mix(result.roughness, 0.28, result.dampMask * 0.75);
    }

    if (inSurface.stateId == GE_SURFACE_MUD)
    {
        vec3 mudDark = GE_SurfaceSkidTint(GE_SURFACE_MUD).rgb;
        result.albedo = mix(result.albedo, mudDark, clamp(0.45 + 0.35 * compaction + 0.2 * wet, 0.0, 0.92));
        result.roughness = mix(result.roughness, 0.16, clamp(0.55 + 0.4 * result.puddleMask, 0.0, 1.0));
    }
    else if (inSurface.stateId == GE_SURFACE_DRY_DIRT_GRAVEL)
    {
        vec3 dirtTrack = GE_SurfaceSkidTint(GE_SURFACE_DRY_DIRT_GRAVEL).rgb;
        result.albedo = mix(result.albedo, dirtTrack, compaction * 0.45);
        result.roughness = mix(result.roughness, 0.88, 0.4);
    }
    else if (inSurface.stateId == GE_SURFACE_DRY_SAND)
    {
        result.albedo = mix(result.albedo, vec3(0.76, 0.65, 0.44), 0.35);
        result.roughness = mix(result.roughness, 0.93, 0.65);
    }
    else if (inSurface.stateId == GE_SURFACE_WET_SAND)
    {
        vec3 wetSand = GE_SurfaceSkidTint(GE_SURFACE_WET_SAND).rgb;
        result.albedo = mix(result.albedo, wetSand, 0.65);
        result.roughness = mix(result.roughness, 0.26, 0.70);
    }
    else if (inSurface.stateId == GE_SURFACE_SLUSH)
    {
        vec3 slushTint = GE_SurfaceSkidTint(GE_SURFACE_SLUSH).rgb;
        result.albedo = mix(result.albedo, slushTint, 0.68);
        result.roughness = mix(result.roughness, 0.24, 0.72);
    }
    else if (inSurface.stateId == GE_SURFACE_SNOW)
    {
        vec3 snowFresh = vec3(0.90, 0.93, 0.97);
        vec3 snowPacked = GE_SurfaceSkidTint(GE_SURFACE_SNOW).rgb;
        result.albedo = mix(result.albedo, mix(snowFresh, snowPacked, compaction), 0.85);
        result.roughness = mix(result.roughness, mix(0.78, 0.36, compaction), 0.80);
    }
    else if (inSurface.stateId == GE_SURFACE_GRASS_FOLIAGE)
    {
        float trample = clamp(inSurface.trampleStrength, 0.0, 1.0);
        vec3 crushed = GE_SurfaceSkidTint(GE_SURFACE_GRASS_FOLIAGE).rgb;
        result.albedo = mix(result.albedo, crushed, trample * 0.75);
        result.roughness = mix(result.roughness, 0.82, trample * 0.45);
    }
    else if (inSurface.stateId == GE_SURFACE_ICE)
    {
        result.iceMask = 1.0;
        GE_BlendIceSurface(inSurface.worldXZ, max(inSurface.snowDepth, 0.04), 1.0, inSurface.skidMask,
                           result.albedo, result.roughness, result.normalWS);
    }

    // Water-filled ruts, puddles, and shallow water blend ripple normals.
    float waterBlend = (inSurface.stateId == GE_SURFACE_WET_PUDDLE || inSurface.stateId == GE_SURFACE_SHALLOW_WATER)
                           ? 1.0
                           : result.puddleMask;
    if (waterBlend > 0.001)
    {
        vec3 rippleN = normalize(inSurface.rippleNormalHeight.xyz + vec3(0.0, 1.0e-5, 0.0));
        result.normalWS = normalize(mix(result.normalWS, rippleN, waterBlend * 0.85));
        result.roughness = mix(result.roughness, 0.045, waterBlend * 0.92);
        result.heightOffset += inSurface.rippleNormalHeight.w * waterBlend;
    }

    // Asphalt rubber skid marks and wet/mud/snow carry-over trails.
    if (inSurface.skidMask > 0.001 && inSurface.stateId != GE_SURFACE_ICE)
    {
        vec4 skid = GE_SurfaceSkidTint(inSurface.stateId);
        result.albedo = mix(result.albedo, skid.rgb, clamp(inSurface.skidMask * skid.a, 0.0, 0.95));
        if (inSurface.stateId == GE_SURFACE_DRY_ASPHALT)
            result.roughness = mix(result.roughness, 0.62, clamp(inSurface.skidMask, 0.0, 1.0) * 0.6);
    }

    GE_ApplyCarryOverTrail(result.albedo, result.roughness, inSurface.carryOverSourceState, inSurface.carryOverCoating);
    return result;
}

#endif // GE_SURFACE_DEFORMATION_GLSL
