// Surface shader: ProcThreeTree (TreeGen Studio) bark & rock material.
// Derived from SamG-Coder/ProcThreeTree src/bark-shader.js (MIT License).
// Copyright (c) 2026 SamG-Coder and contributors.

#if defined(ALPHA_TEST) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/mask_coverage.glsl"
#include "Includes/tree_lod_silhouette.glsl"
#endif
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/water_weather.glsl"
#include "Includes/surface_rain_beads.glsl"
#endif

// @property color baseColor default=1,1,1,1
// @property float roughness default=1.0
// @property float metallic default=0.0
// @property float barkDepth default=0.011
// @property float useVertexColor default=0.0
// @property float unlit default=0.0

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    vec2 uvBase = GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
    vec2 barkDx = dFdx(uvBase);
    vec2 barkDy = dFdy(uvBase);
    float pixelFootprint = max(length(dFdx(sIn.positionRelWS)), length(dFdy(sIn.positionRelWS)));
#ifdef HAS_UV1
    // Compute junction derivatives in uniform control flow for WGSL / Tint conformance.
    vec2 jDx = dFdx(sIn.uv1);
    vec2 jDy = dFdy(sIn.uv1);
#endif

    // Packed vertex metadata (Color0) when no explicit vertex color is present:
    //   x = branch junction blend weight, y = youngSkin smoothing, z = rootPin.
    float useVC = clamp(Props.useVertexColor, 0.0, 1.0);
    float jointWeight = 0.0;
    float youngSkin = 0.0;
#ifdef HAS_COLOR
    if (useVC < 0.5)
    {
        jointWeight = clamp(sIn.vertexColor.r, 0.0, 1.0);
        youngSkin = clamp(sIn.vertexColor.g, 0.0, 1.0);
    }
#endif

    // 12-step parallax occlusion mapping using ORM.a height field (matches upstream bark-shader.js).
    vec2 barkUV = uvBase;
    float barkShadow = 1.0;
    float footprint = max(length(barkDx), length(barkDy));
    float detail = (1.0 - youngSkin) * (1.0 - smoothstep(0.0025, 0.009, footprint));
    float barkDepth = max(0.0, Props.barkDepth);
#ifdef HAS_TANGENT
    if (detail > 0.0 && barkDepth > 0.0001 && gl_FrontFacing)
    {
        vec3 viewTS = normalize(transpose(sIn.TBN) * sIn.viewDirWS);
        float depth = barkDepth * detail * smoothstep(0.08, 0.38, viewTS.z);
        vec2 slope = viewTS.xy * depth / max(viewTS.z, 0.32);
        vec2 startUV = barkUV + 0.45 * slope;
        float prev = 1.0 - textureGrad(metallicRoughnessMap, startUV, barkDx, barkDy).a;
        float hit = 1.0;
        for (int i = 1; i <= 12; ++i)
        {
            float layer = float(i) / 12.0;
            float h = textureGrad(metallicRoughnessMap, startUV - slope * layer, barkDx, barkDy).a;
            float gap = 1.0 - layer - h;
            if (gap <= 0.0)
            {
                hit = layer + (gap / max(prev - gap, 0.0001)) / 12.0;
                break;
            }
            prev = gap;
        }
        barkUV = startUV - slope * hit;

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
        if (Light.uLightDirWorld.w > 0.0)
        {
            vec3 lightTS = transpose(sIn.TBN) * normalize(-Light.uLightDirWorld.xyz);
            if (lightTS.z > 0.0)
            {
                float blocked = 0.0;
                for (int j = 1; j <= 5; ++j)
                {
                    float d = float(j * j) * 0.052;
                    vec2 sUv = barkUV + lightTS.xy * (depth * d);
                    float blocker = textureGrad(metallicRoughnessMap, sUv, barkDx, barkDy).a;
                    blocked = max(blocked, (blocker - (1.0 - hit) - lightTS.z * d - 0.045) / (d + 0.08));
                }
                barkShadow = 1.0 - 0.78 * detail * smoothstep(0.0, 0.48, blocked);
            }
        }
#endif
    }
#endif

    vec4 orm = textureGrad(metallicRoughnessMap, barkUV, barkDx, barkDy);
    vec4 albedo = textureGrad(albedoMap, barkUV, barkDx, barkDy);
    vec4 normSample = textureGrad(normalMap, barkUV, barkDx, barkDy);

    // Branch junction UV blend (UV1 carries parent bark UV).
#ifdef HAS_UV1
    if (jointWeight > 0.001 && useVC < 0.5)
    {
        float blend = smoothstep(0.0, 1.0,
            jointWeight + (orm.a - 0.5) * jointWeight * (1.0 - jointWeight) * 2.5);
        albedo = mix(albedo, textureGrad(albedoMap, sIn.uv1, jDx, jDy), blend);
        orm = mix(orm, textureGrad(metallicRoughnessMap, sIn.uv1, jDx, jDy), blend);
        normSample = mix(normSample, textureGrad(normalMap, sIn.uv1, jDx, jDy), blend);
        barkShadow = mix(barkShadow, 1.0, blend);
    }
#endif

    // Younger bark suppresses mature fissures using coarser mips.
    if (youngSkin > 0.001)
    {
        vec4 soft = textureGrad(albedoMap, barkUV, barkDx * 12.0, barkDy * 12.0);
        albedo = mix(albedo, soft, youngSkin);
        normSample.xyz = mix(normSample.xyz, vec3(0.5, 0.5, 1.0), 0.93 * youngSkin);
        orm.rg = mix(orm.rg, vec2(0.97, 0.58), 0.8 * youngSkin);
    }

    vec3 baseCol = albedo.rgb * Props.baseColor.rgb;
#ifdef HAS_COLOR
    if (useVC > 0.5)
        baseCol *= sIn.vertexColor.rgb;
#endif
    o.baseColor = baseCol * barkShadow;
    o.ao = orm.r;
    o.roughness = clamp(orm.g * Props.roughness, 0.04, 1.0);
    o.metallic = orm.b * Props.metallic;
    o.opacity = 1.0;
#if defined(ALPHA_TEST) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
    o.opacity = GE_TreeSilhouetteOpacity(
        1.0, youngSkin, pixelFootprint, 0.28, 0.015, 0.06, GE_MaskCoverageScreenThreshold(gl_FragCoord.xy));
#endif

#ifdef HAS_TANGENT
    vec3 tn = GE_DecodeTangentNormal(normSample);
    o.normalWS = normalize(sIn.TBN * tn);
#else
    o.normalWS = normalize(sIn.normalWS);
#endif

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
    float wetness = clamp(Light.uClimate.y, 0.0, 1.0);
    if (wetness > 0.001 && Light.uRainFootprint.z > Light.uRainFootprint.x)
        wetness *= GE_SurfaceRainExposure(sIn.positionWS, 0.30);
    if (wetness > 0.001)
    {
        o.baseColor *= mix(1.0, 0.68, wetness);
        o.roughness = mix(o.roughness, min(o.roughness, 0.22), wetness);
        o.clearCoat = clamp(wetness * 0.45, 0.0, 1.0);
        o.clearCoatRoughness = 0.08;
        o.clearCoatIor = 1.333;
    }
    if (Props.unlit > 0.5)
    {
        o.emissive = o.baseColor;
        o.baseColor = vec3(0.0);
        o.ao = 1.0;
        o.roughness = 1.0;
        o.metallic = 0.0;
        o.clearCoat = 0.0;
    }
#endif

    return o;
}
