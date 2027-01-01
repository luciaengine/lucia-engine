// Surface shader: ProcThreeTree (TreeGen Studio) foliage, flowers, grass, and hanging plants.
// Derived from SamG-Coder/ProcThreeTree src/tree.js (applyLeafLighting, bothFaces) (MIT License).
// Copyright (c) 2026 SamG-Coder and contributors.

#define GE_SNOW_FOLIAGE
#include "Includes/mask_coverage.glsl"
#if !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/tree_lod_silhouette.glsl"
#endif
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/water_weather.glsl"
#include "Includes/surface_rain_beads.glsl"
#endif

// @property color baseColor default=1,1,1,1
// @property float roughness default=1.0
// @property float metallic default=0.0
// @property float leafTransmission default=1.0
// @property float undersideMix default=0.0
// @property vec3 underColour default=1,1,1
// @property float petalUvMode default=0.0
// @property float bothFaces default=0.0
// @property float useVertexColor default=0.0
// @property float unlit default=0.0
// @property float paintedLight default=0.0
// @property float silhouetteBranchBlend default=0.0

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    vec2 uvAlbedo = GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
#if defined(GE_EARLY_Z_PREPASS_COVERAGE)
    // DepthPrepass already evaluated cutout and silhouette coverage and the color pass uses Equal depth.
    vec4 albedo = texture(albedoMap, uvAlbedo);
    o.opacity = 1.0;
#elif defined(GE_WGSL_COOK)
    vec2 uvDx = dFdx(uvAlbedo);
    vec2 uvDy = dFdy(uvAlbedo);
    float pixelFootprint = max(length(dFdx(sIn.positionRelWS)), length(dFdy(sIn.positionRelWS)));
    vec4 albedo = textureGrad(albedoMap, uvAlbedo, uvDx, uvDy);

    if (Mat.AlbedoCoverageKept != 0u)
    {
        o.opacity = albedo.a * Props.baseColor.a;
    }
    else
    {
        float footprint = GE_MaskCoverageMajorFootprint(uvDx, uvDy, GE_MATERIAL_MIP_BIAS);
        float tailWeight = GE_MaskCoverageTailWeight(footprint);
        float seed = 0.5;
#ifdef HAS_UV1
        seed = sIn.uv1.y;
#endif
        o.opacity = GE_MaskCoverageLeafOpacity(
            albedo.a, Props.baseColor.a, clamp(Props.alphaCutoff, 0.0, 1.0), tailWeight, seed);
    }
#if !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE) && defined(GE_TREE_LOD_SILHOUETTE_GLSL)
    if (Props.silhouetteBranchBlend > 0.001 && o.opacity > 0.0)
    {
        float branchFineness = 0.65;
        float silSeed = 0.5;
#ifdef HAS_UV1
        branchFineness = mix(0.35, 1.0, clamp(sIn.uv1.x, 0.0, 1.0));
        silSeed = sIn.uv1.y;
#endif
        float silOpacity = GE_TreeSilhouetteOpacity(
            o.opacity, branchFineness, pixelFootprint, 0.28, 0.015, 0.06, silSeed);
        o.opacity = mix(o.opacity, silOpacity, clamp(Props.silhouetteBranchBlend, 0.0, 1.0));
    }
#endif
#else
    vec4 albedo;
    if (Mat.AlbedoCoverageKept != 0u)
    {
        albedo = texture(albedoMap, uvAlbedo);
        o.opacity = albedo.a * Props.baseColor.a;
    }
    else
    {
        vec2 uvDx = dFdx(uvAlbedo);
        vec2 uvDy = dFdy(uvAlbedo);
        albedo = textureGrad(albedoMap, uvAlbedo, uvDx, uvDy);
        float footprint = GE_MaskCoverageMajorFootprint(uvDx, uvDy, GE_MATERIAL_MIP_BIAS);
        float tailWeight = GE_MaskCoverageTailWeight(footprint);
        float seed = 0.5;
#ifdef HAS_UV1
        seed = sIn.uv1.y;
#endif
        o.opacity = GE_MaskCoverageLeafOpacity(
            albedo.a, Props.baseColor.a, clamp(Props.alphaCutoff, 0.0, 1.0), tailWeight, seed);
    }
#if !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE) && defined(GE_TREE_LOD_SILHOUETTE_GLSL)
    if (Props.silhouetteBranchBlend > 0.001)
    {
        float pixelFootprint = max(length(dFdx(sIn.positionRelWS)), length(dFdy(sIn.positionRelWS)));
        if (o.opacity > 0.0)
        {
            float branchFineness = 0.65;
            float silSeed = 0.5;
#ifdef HAS_UV1
            branchFineness = mix(0.35, 1.0, clamp(sIn.uv1.x, 0.0, 1.0));
            silSeed = sIn.uv1.y;
#endif
            float silOpacity = GE_TreeSilhouetteOpacity(
                o.opacity, branchFineness, pixelFootprint, 0.28, 0.015, 0.06, silSeed);
            o.opacity = mix(o.opacity, silOpacity, clamp(Props.silhouetteBranchBlend, 0.0, 1.0));
        }
    }
#endif
#endif

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    vec2 uvMR = GE_TransformUV(sIn.uv0, sIn.textureST[2], sIn.textureST2[2]);
    vec2 uvNormal = GE_TransformUV(sIn.uv0, sIn.textureST[1], sIn.textureST2[1]);

    vec3 baseCol = albedo.rgb * Props.baseColor.rgb;
#ifdef HAS_COLOR
    if (Props.useVertexColor > 0.5)
        baseCol *= sIn.vertexColor.rgb;
#endif

    // A seasonal instance carries the current linear palette and the amount of
    // pigment to retain. The upper right quadrant of an illustration is wood.
    if (Props.paintedLight > 0.0 && sIn.custom0.a < 1.0 &&
        (Props.useVertexColor > 0.5 || Props.unlit < 0.5 || uvAlbedo.x < 0.5 || uvAlbedo.y >= 0.5))
    {
        float value = max(max(baseCol.r, baseCol.g), baseCol.b);
        vec3 pigment = sIn.custom0.rgb * value;
        float frost = max(sIn.custom0.b - 0.5, 0.0);
        pigment += vec3(0.35, 0.51, 0.68) * frost * sqrt(value);
        baseCol = mix(pigment, baseCol, sIn.custom0.a);
    }

    // Backface underside tint (matches upstream applyLeafLighting; skip on petal tiles).
    float underMix = clamp(Props.undersideMix, 0.0, 1.0);
    bool allowUnderside = (Props.petalUvMode < 0.5)
                       || (Props.petalUvMode < 1.5 && uvAlbedo.y < 0.5)
                       || (Props.petalUvMode >= 1.5 && (uvAlbedo.y < 0.5 || uvAlbedo.x < 0.5));
    if (!gl_FrontFacing && underMix > 0.001 && Props.bothFaces < 0.5 && allowUnderside)
    {
        float brightness = dot(baseCol, vec3(0.2126, 0.7152, 0.0722));
        vec3 shifted = Props.underColour * pow(max(0.0, brightness), 0.5 - 0.24 * underMix * underMix);
        baseCol = mix(baseCol, shifted, underMix);
    }

    o.baseColor = baseCol;

    vec4 orm = texture(metallicRoughnessMap, uvMR);
    o.ao = orm.r;
    o.roughness = clamp(orm.g * Props.roughness, 0.08, 1.0);
    o.metallic = orm.b * Props.metallic;

#ifdef HAS_TANGENT
    vec3 tn = GE_DecodeTangentNormal(texture(normalMap, uvNormal));
    vec3 nWS = normalize(sIn.TBN * tn);
#else
    vec3 nWS = normalize(sIn.normalWS);
#endif
    // Pre-invert backfaces for bothFaces so adapter_forward.glsl's !gl_FrontFacing flip restores
    // the upward normal; compute the true post-adapter normal for backlighting below.
    vec3 litNormalWS = (!gl_FrontFacing && Props.bothFaces < 0.5) ? -nWS : nWS;
    if (Props.bothFaces > 0.5 && !gl_FrontFacing)
        nWS = -nWS;
    o.normalWS = nWS;

    // Thin-leaf subsurface transmission (matches upstream leafLight formula).
    float trans = max(0.0, Props.leafTransmission);
    o.subsurfaceColor = mix(o.baseColor, sqrt(max(vec3(0.0), o.baseColor)), 0.33);
    o.thickness = 0.14;

#if !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
    if (Light.uLightDirWorld.w > 0.0 && trans > 0.001)
    {
        vec3 toLight = normalize(-Light.uLightDirWorld.xyz);
        float backDiffuse = 0.098 * max(0.0, -dot(litNormalWS, toLight));
        float scatterDot = max(0.0, -dot(sIn.viewDirWS, toLight));
        float scatterDot2 = scatterDot * scatterDot;
        float forwardScatter = 0.024 * (scatterDot2 * scatterDot2);
        o.emissive += o.subsurfaceColor * Light.uLightColorWorld.rgb
                    * (Light.uLightDirWorld.w * trans * (backDiffuse + forwardScatter) * o.ao * 0.22);
    }

    if (GE_FORWARD_WEATHER_RAIN_SKIN && Light.uClimate.y > 0.001)
    {
        float leafWetness = clamp(Light.uClimate.y, 0.0, 1.0);
        if (Light.uRainFootprint.z > Light.uRainFootprint.x)
            leafWetness *= GE_SurfaceRainExposure(sIn.positionWS, 0.30);
        // Uniform branch on specialization constant + Light.uClimate keeps derivatives WGSL/Tint-safe.
        float dropScale = GE_WaterDropScale(Light.uWeatherWindCount.y, 0.0);
        vec2 cardRel = sIn.uv0 * 0.40;
        float seed = 0.5;
#ifdef HAS_UV1
        seed = sIn.uv1.y;
#endif
        vec2 cardCoord = cardRel + vec2(seed * 7.1, seed * 3.3);
        float beadIntensity = leafWetness * max(Light.uClimate.x, leafWetness * 0.5);
        GE_SurfaceBeadField beads = GE_SurfaceRainBeadsRich(
            cardCoord, cardRel, vec2(0.0, -1.0), 0.25, beadIntensity, dropScale);
        if (leafWetness > 0.001)
        {
            o.baseColor *= mix(1.0, 0.76, leafWetness);
            o.baseColor *= 1.0 - beads.contactShadow * 0.22 * leafWetness;
            o.baseColor *= 1.0 + beads.internalCaustic * 0.28 * leafWetness;
            o.roughness = mix(o.roughness, min(o.roughness, 0.16), leafWetness);
            o.clearCoat = clamp(leafWetness * 0.35 + beads.coverage * 0.90, 0.0, 1.0);
            o.clearCoatIor = 1.333;
            o.clearCoatRoughness = mix(0.08, 0.015, beads.coverage);
        }
    }
    if (Props.unlit > 0.5)
    {
        o.emissive = o.baseColor;
#if defined(GE_SHADES_SCENE_COLOUR)
        // The illustration already includes its own lighting. Keep its palette in display space.
        if (Props.paintedLight > 0.0)
            o.emissive *= 1.38 / GE_ViewExposureScale();
#endif
        o.baseColor = vec3(0.0);
        o.ao = 1.0;
        o.roughness = 1.0;
        o.metallic = 0.0;
        o.clearCoat = 0.0;
    }
#if defined(GE_SHADES_SCENE_COLOUR)
    else if (Props.paintedLight > 0.0)
    {
        // Retain the painted bounce light under a canopy. Direct light, weather and shadows
        // still shade the full volume, and the fill fades with the sun.
        float sun = smoothstep(0.0, 800.0, Light.uLightDirWorld.w);
        float key = dot(o.normalWS, vec3(-0.53, 0.72, -0.44));
        float wrap = 0.72 + 0.28 * key + 0.20 * smoothstep(0.20, 0.45, key);
        vec3 pigment = max(o.baseColor, vec3(0.0));
        vec3 bounce = 2.45 * pigment + 0.53 * sqrt(pigment);
        vec3 warmth = mix(vec3(0.85, 0.93, 1.05), vec3(1.13, 1.02, 0.87), wrap);
        o.emissive += bounce * warmth * (wrap * sun * Props.paintedLight / GE_ViewExposureScale());
    }
#endif
#endif
#endif

    return o;
}
