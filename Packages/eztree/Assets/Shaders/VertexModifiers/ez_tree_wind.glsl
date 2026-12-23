// EZ Tree wind vertex modifier.
// Native C++/GLSL integration derived from EZ-Tree authored wind options.
// EZ-Tree upstream: MIT License, Copyright (c) 2024 Daniel Greenheck.
//
// Culling envelope: with W = length(windStrength.xyz), each term below is bounded
// by its largest weight, with no assumption about the directions it adds along:
// trunk .32 W, branch .35 W, flutter .34 x 1.45 W along windDir + .45 lateralDir,
// vertical rain/lift dip .065 W. The sum is 1.228 W. Wind volumes can make the wind
// stronger than W; the tree extraction adds that bound to each instance's culling sphere.
// @deformationEnvelope 1.24 scaledBy=windStrength

#include "Includes/weather_wind_resolve.glsl"
#include "Includes/foliage_shadow_sway.glsl"
#include "Includes/foliage_rain_impact.glsl"
#include "Includes/vegetation_interaction.glsl"

float EZTreeWindSeed(uint index)
{
    uint x = index * 747796405u + 2891336453u;
    x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
    x = (x >> 22u) ^ x;
    return float(x & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
    if (GE_FoliageShadowIsStill(inst))
        return position;
    // Mat.uParams1: xyz = authored wind in tree space times the part's strength scale,
    // w = that strength scale, 0 when the tree has no wind.
    // Mat.uParams2: x = authored gust frequency, y = authored spatial scale,
    // z = tree height, w = base Y. All are per tree variant: the wind volumes at the
    // instance position make the wind of each tree.
    float strengthScale = Mat.uParams1.w;
    float heightScale = max(Mat.uParams2.z, 0.001);
    float height01 = clamp((position.y - Mat.uParams2.w) / heightScale, 0.0, 1.0);
    if (height01 <= 0.0)
        return position;
    if (strengthScale < 0.0001)
    {
        if (GE_HasVegetationInteractions())
        {
            float plantFlexibility = clamp(2.8 / max(heightScale, 0.8), 0.12, 1.0);
            return GE_ApplyVegetationPush(position, inst, vec2(Mat.uParams2.w, heightScale), plantFlexibility);
        }
        return position;
    }
    float trunkWeight = height01 * height01 * (3.0 - 2.0 * height01);
    float branchWeight = height01 * (0.48 + 0.52 * height01);

    mat3 basis = mat3(inst.modelMatrix);
    float frequency = max(Mat.uParams2.x, 0.0);
    float spatialScale = max(Mat.uParams2.y, 0.001);
    vec3 wind;
    if (GE_WEATHER_LIGHT.uWeatherWindCount.x < 0.5)
    {
        // With no weather wind volumes, authored wind stays in tree space; orthogonal TRS
        // transforms simplify dot(basis * (uParams1.xyz / s), basis[i]) / |basis[i]| * s
        // to uParams1[i] * |basis[i]|, skipping world-space conversion and UBO resolution.
        vec3 basisLenSq = vec3(dot(basis[0], basis[0]),
                               dot(basis[1], basis[1]),
                               dot(basis[2], basis[2]));
        wind = Mat.uParams1.xyz * sqrt(basisLenSq);
    }
    else if (GE_WEATHER_LIGHT.uWeatherWindCount.x < 1.5 &&
             GE_WEATHER_LIGHT.uWeatherWind[5].w >= 0.5 &&
             GE_WEATHER_LIGHT.uWeatherWind[6].y > 0.5 &&
             GE_WEATHER_LIGHT.uWeatherWind[4].w >= 1.0)
    {
        // Single global override wind volume at full weight: resolved world velocity, frequency,
        // and gust scale come directly from volume 0 without transforming authored wind to world
        // space or evaluating spatial shape bounds in GE_ResolveWeatherWind.
        vec3 worldVelocity = GE_WEATHER_LIGHT.uWeatherWind[4].xyz;
        vec3 invBasisLen = vec3(inversesqrt(dot(basis[0], basis[0])),
                                inversesqrt(dot(basis[1], basis[1])),
                                inversesqrt(dot(basis[2], basis[2])));
        wind = vec3(dot(worldVelocity, basis[0]),
                    dot(worldVelocity, basis[1]),
                    dot(worldVelocity, basis[2])) * invBasisLen * strengthScale;
        frequency = max(GE_WEATHER_LIGHT.uWeatherWind[5].y, 0.0);
        spatialScale = max(GE_WEATHER_LIGHT.uWeatherWind[5].z, 0.001);
    }
    else
    {
        // The authored wind turns and scales with the tree; the volumes blend over it in
        // world space, as WindVolumeResolver::ResolveAt does on the CPU.
        GE_ResolvedWind baseWind = GE_DefaultWind();
        baseWind.velocity = basis * (Mat.uParams1.xyz / strengthScale);
        baseWind.frequency = frequency;
        baseWind.gustScale = spatialScale;
        vec3 treeWorld = vec3(inst.sector) * GE_SECTOR_SIZE + inst.modelMatrix[3].xyz;
        GE_ResolvedWind resolved = GE_ResolveWeatherWind(treeWorld, baseWind);
        vec3 invBasisLen = vec3(inversesqrt(dot(basis[0], basis[0])),
                                inversesqrt(dot(basis[1], basis[1])),
                                inversesqrt(dot(basis[2], basis[2])));
        wind = vec3(dot(resolved.velocity, basis[0]),
                    dot(resolved.velocity, basis[1]),
                    dot(resolved.velocity, basis[2])) * invBasisLen * strengthScale;
        frequency = resolved.frequency;
        spatialScale = resolved.gustScale;
    }

    float time = inst.deformationTimeSeconds * frequency;
    float spatial = (position.x * 0.21 + position.y * 0.13 + position.z * 0.17) / spatialScale;
    // Every seed is the same at every vertex of a leaf card, so a card's corners never move with
    // unrelated phases and tear into a sliver; the card still bends smoothly with the position terms
    // and the edge flutter.
    // The tree's seed phases the branch-scale sway (slowGust, secondaryWave) of the bark and of every leaf, so a
    // leaf sways with the twig it hangs from. The leaf's own seed, the same at every vertex of its cards (UV1.x,
    // written by the generator), phases only its fine ripple; bark carries no UV1 and ripples with the tree's seed.
    float treeSeed = EZTreeWindSeed(inst.instanceIndex);
#ifdef HAS_UV1
    float leafSeed = fract(aUV1.x + float(inst.instanceIndex) * 0.031);
#else
    float leafSeed = treeSeed;
#endif

#ifdef HAS_UV0
    vec2 leafUv = fract(aUV0);
    vec2 fromCenter = abs(leafUv - vec2(0.5)) * 2.0;
    float edgeFlutter = smoothstep(0.25, 0.95, max(fromCenter.x, fromCenter.y));
#else
    float edgeFlutter = 0.35;
#endif

    vec3 displaced = position;
    float windMagSq = dot(wind, wind);
    if (windMagSq > 1e-8)
    {
        float invWindMag = inversesqrt(windMagSq);
        float windMagnitude = windMagSq * invWindMag;
        vec3 windDir = wind * invWindMag;
        vec2 lateralXZ = vec2(-windDir.z, windDir.x) + vec2(0.0001, 0.0);
        vec3 lateralDir = vec3(lateralXZ.x, 0.0, lateralXZ.y) * inversesqrt(dot(lateralXZ, lateralXZ));

        float slowGust = sin(time * 0.37 + spatial * 0.55 + treeSeed * 6.2831);
        float mainWave = sin(time + spatial + slowGust * 0.45);
        float secondaryWave = sin(time * 1.91 + position.x * 0.19 - position.z * 0.23 + treeSeed * 12.566);
        float ripple = sin(time * 5.2 + position.y * 0.61 + leafSeed * 18.849);

        float rainImpact = 0.0;
#ifdef HAS_UV1
        float rain = clamp(GE_WEATHER_LIGHT.uClimate.x, 0.0, 1.0);
        if (rain > 0.001)
        {
            vec3 treeOriginWS = vec3(inst.sector) * GE_SECTOR_SIZE + inst.modelMatrix[3].xyz;
            rainImpact = GE_FoliageRainImpact(treeOriginWS + position, leafSeed, inst.deformationTimeSeconds, rain);
        }
#endif

        float trunkSway = (mainWave * 0.72 + secondaryWave * 0.28) * trunkWeight * 0.32;
        float branchSway = (secondaryWave * 0.55 + slowGust * 0.45) * branchWeight * 0.35;
        float rippleWithRain = clamp(ripple + rainImpact * 0.85, -1.0, 1.0);
        float leafFlutter = rippleWithRain * edgeFlutter * branchWeight * 0.34;

        vec3 displacement = wind * trunkSway;
        displacement += lateralDir * windMagnitude * branchSway;
        displacement += (windDir + lateralDir * 0.45) * windMagnitude * leafFlutter;
        displacement.y += windMagnitude * clamp(leafFlutter * 0.12 + rainImpact * edgeFlutter * branchWeight * 0.06, -0.065, 0.065);
        displaced = position + displacement;
    }

    if (GE_HasVegetationInteractions())
    {
        float plantFlexibility = clamp(2.8 / max(heightScale, 0.8), 0.12, 1.0);
#ifdef HAS_UV1
        plantFlexibility = min(plantFlexibility + 0.35 * edgeFlutter, 1.05);
#endif
        displaced = GE_ApplyVegetationPush(displaced, inst, vec2(Mat.uParams2.w, heightScale), plantFlexibility);
    }

    return displaced;
}
