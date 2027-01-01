// Vertex modifier: ProcThreeTree (TreeGen Studio) wind sway & leaf flutter.
// Derived from SamG-Coder/ProcThreeTree src/wind.js (MIT License).
// Copyright (c) 2026 SamG-Coder and contributors.
//
// @deformationEnvelope 0.36 scaledBy=windStrength
// @property vec4 windStrength default=0,0,0,0
// @property vec4 windParams default=1,1,10,0
// @property float useSceneWindVolumes default=1.0
// @property float allowRootPin default=0.0
// @property float plantMotion default=0.0

#ifndef GE_IMPOSTOR_BAKE
#include "Includes/weather_wind_resolve.glsl"
#include "Includes/foliage_shadow_sway.glsl"
#include "Includes/foliage_rain_impact.glsl"
#include "Includes/vegetation_interaction.glsl"
#endif

vec3 ModifyVertex(vec3 position, InstanceData inst)
{
#if defined(GE_IMPOSTOR_BAKE)
    return position;
#else
    // 0 is the catalog, 1 and 2 are free stems in 3D and on sprites.
    // 3 fixes wood or stone, 4 and 5 attach flexible growth to that base.
    bool attached = Props.plantMotion > 3.5;
    bool planar = (Props.plantMotion > 1.5 && Props.plantMotion < 2.5) || Props.plantMotion > 4.5;
    if ((!attached && Props.plantMotion > 2.5) || GE_FoliageShadowIsStill(inst))
        return position;
    float mobility = 1.0;
#ifdef HAS_UV1
    if (planar && aUV1.x < 0.0)
        return position;
    if (attached)
        mobility = clamp(aUV1.x, 0.0, 1.0);
#endif

    // Props.windStrength: xyz = wind vector (strength * dir), w = strengthScale (0 disables).
    // Props.windParams: x = speed/frequency, y = flutter amount, z = tree height, w = base Y.
    float strengthScale = Props.windStrength.w;
    float heightScale = max(Props.windParams.z, 0.001);
    float baseY = Props.windParams.w;
    // Pixel cards use one sample point per horizontal run. The two
    // endpoints and both rows of corners receive the same integer shift.
    vec3 rest = position;
    float pitch = 0.0;
#ifdef HAS_UV1
    if (Props.plantMotion > 5.5)
    {
        pitch = max(aUV1.y, 1e-6);
        position = vec3(0.0, baseY + mobility * heightScale, rest.z);
    }
#endif
    if (strengthScale < 0.0001)
    {
        if (GE_HasVegetationInteractions())
        {
            float flex = clamp(2.8 / max(heightScale, 0.8), 0.12, 1.0);
            vec3 pushed = GE_ApplyVegetationPush(position, inst, vec2(baseY, heightScale), flex * mobility);
            if (pitch > 0.0)
                return rest + vec3(round((pushed.x + 0.45 * (pushed.z - rest.z)) / pitch) * pitch, 0.0, 0.0);
            return planar ? vec3(pushed.x + 0.45 * (pushed.z - position.z), pushed.y, position.z) : pushed;
        }
        return rest;
    }

    mat3 basis = mat3(inst.modelMatrix);
    vec3 basisLenSq = vec3(dot(basis[0], basis[0]),
                           dot(basis[1], basis[1]),
                           dot(basis[2], basis[2]));
    vec3 invBasisLen = inversesqrt(max(basisLenSq, vec3(1e-8)));
    vec3 windVelocity = Props.windStrength.xyz;
    float speed = max(Props.windParams.x, 0.0);
    float flutter = max(Props.windParams.y, 0.0);

    if (Props.useSceneWindVolumes > 0.5 && GE_WEATHER_LIGHT.uWeatherWindCount.x >= 0.5)
    {
        GE_ResolvedWind baseWind = GE_DefaultWind();
        baseWind.velocity = basis * (windVelocity / strengthScale);
        baseWind.frequency = speed;
        baseWind.gustScale = 1.0;
        vec3 treeWorld = vec3(inst.sector) * GE_SECTOR_SIZE + inst.modelMatrix[3].xyz;
        GE_ResolvedWind resolved = GE_ResolveWeatherWind(treeWorld, baseWind);
        windVelocity = vec3(dot(resolved.velocity, basis[0]),
                            dot(resolved.velocity, basis[1]),
                            dot(resolved.velocity, basis[2])) * invBasisLen * strengthScale;
        speed = resolved.frequency;
    }

    float windMag = length(windVelocity);
    vec2 windDir = windMag > 1e-4 ? (windVelocity.xz / windMag) : vec2(1.0, 0.0);
    float t = inst.deformationTimeSeconds * speed;
    float offset = dot(inst.modelMatrix[3].xz, vec2(0.21, 0.33));

    float rootPin = 0.0;
    float leafWeight = 0.0;
    float leafPhase = 0.0;
#ifdef HAS_COLOR
    // Only wood without explicit vertex colors packs rootPin in color.b.
    // Foliage and vertex-colored meshes store RGB color there (e.g. pink cherry blossoms have
    // color.b ~ 0.8-1.0), which would otherwise pin petals frozen while branches sway away.
    if (Props.allowRootPin > 0.5)
        rootPin = clamp(aColor.b, 0.0, 1.0);
#endif
#ifdef HAS_UV1
    leafWeight = clamp(aUV1.x, 0.0, 1.0);
    leafPhase = pitch > 0.0 ? rest.z * 50.0 / heightScale : aUV1.y;
#endif

    // Taper motion toward each attachment as well as toward the ground.
    float h = clamp((position.y - baseY) / heightScale, 0.0, 1.0);
    float rootMask = smoothstep(0.08, 0.25, h) * (1.0 - rootPin);
    float wSway = h * h * rootMask * (attached ? 0.64 * mobility : 1.0);
    float swayAmp = windMag * wSway * min(1.0, heightScale * 0.55);
    float gust = sin(t * 1.72 + offset + dot(position.xz, vec2(0.35, 0.22)));
    float sway = swayAmp * (0.084 + 0.112 * gust + 0.047 * sin(t * 2.45 + position.y + offset));

    vec3 displaced = position;
    displaced.xz += windDir * sway;

    // Fine leaf flutter from packed _wind attributes (UV1.xy + Color.r).
    if (leafWeight > 0.001 && flutter > 0.001)
    {
        float fPhase = t * 4.2 + leafPhase * 6.2831853 + offset;
        float ripple = sin(fPhase) * 0.045 + sin(fPhase * 1.73 + 1.1) * 0.022;
        vec2 perp = vec2(-windDir.y, windDir.x);
        float baseFlutterMask = smoothstep(0.04, 0.14, h) * (1.0 - rootPin);
        float fAmp = windMag * flutter * leafWeight * baseFlutterMask;
        if (Props.plantMotion > 0.5)
            fAmp *= min(heightScale, 1.0);
        float rain = clamp(GE_WEATHER_LIGHT.uClimate.x, 0.0, 1.0);
        float rainDip = 0.0;
        if (rain > 0.001)
        {
            vec3 anchorWS = vec3(inst.sector) * GE_SECTOR_SIZE + (inst.modelMatrix * vec4(position, 1.0)).xyz;
            rainDip = GE_FoliageRainImpact(anchorWS, leafPhase, inst.deformationTimeSeconds, rain);
        }
        displaced.xz += perp * (ripple * fAmp);
        displaced.y += (cos(fPhase * 1.31) * 0.018 + rainDip * 0.025) * fAmp;
    }

    if (GE_HasVegetationInteractions())
    {
        float flex = clamp(2.8 / max(heightScale, 0.8), 0.12, 1.0);
        displaced = GE_ApplyVegetationPush(displaced, inst, vec2(baseY, heightScale), flex * mobility);
    }

    // Retain painter order even when a gust or a nearby body pushes toward the camera.
    if (planar)
        displaced = vec3(displaced.x + (displaced.z - position.z) * 0.45, displaced.y, position.z);
    if (pitch > 0.0)
        return rest + vec3(round(displaced.x / pitch) * pitch, 0.0, 0.0);
    return displaced;
#endif
}
