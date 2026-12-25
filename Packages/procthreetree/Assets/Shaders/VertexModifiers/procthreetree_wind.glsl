// Vertex modifier: ProcThreeTree (TreeGen Studio) wind sway & leaf flutter.
// Derived from SamG-Coder/ProcThreeTree src/wind.js (MIT License).
// Copyright (c) 2026 SamG-Coder and contributors.
//
// @deformationEnvelope 0.36 scaledBy=windStrength
// @property vec4 windStrength default=0,0,0,0
// @property vec4 windParams default=1,1,10,0
// @property float useSceneWindVolumes default=1.0
// @property float allowRootPin default=0.0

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
    if (GE_FoliageShadowIsStill(inst))
        return position;

    // Props.windStrength: xyz = wind vector (strength * dir), w = strengthScale (0 disables).
    // Props.windParams: x = speed/frequency, y = flutter amount, z = tree height, w = base Y.
    float strengthScale = Props.windStrength.w;
    float heightScale = max(Props.windParams.z, 0.001);
    float baseY = Props.windParams.w;
    if (strengthScale < 0.0001)
    {
        if (GE_HasVegetationInteractions())
        {
            float flex = clamp(2.8 / max(heightScale, 0.8), 0.12, 1.0);
            return GE_ApplyVegetationPush(position, inst, vec2(baseY, heightScale), flex);
        }
        return position;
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
    leafPhase = aUV1.y;
#endif

    // Whole-tree sway pinned strictly at the root base and lower trunk collar.
    float h = clamp((position.y - baseY) / heightScale, 0.0, 1.0);
    float rootMask = smoothstep(0.08, 0.25, h) * (1.0 - rootPin);
    float wSway = h * h * rootMask;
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
        displaced = GE_ApplyVegetationPush(displaced, inst, vec2(baseY, heightScale), flex);
    }

    return displaced;
#endif
}
