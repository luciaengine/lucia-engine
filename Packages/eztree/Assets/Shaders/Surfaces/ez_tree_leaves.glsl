// Surface shader: EZ Tree leaves.
// Native C++ port integration for @dgreenheck/ez-tree, MIT License.
// Copyright (c) 2024 Daniel Greenheck.
//
// Texture names (albedoMap, normalMap, metallicRoughnessMap, aoMap) are
// provided by the adapter's bindless slot macros.

// @depthUv1X
// Depth coverage reads the seed in UV1.x. UV1.y is needed only for color-pass occlusion.
#include "Includes/mask_coverage.glsl"
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS) && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
#include "Includes/water_weather.glsl"
#include "Includes/surface_rain_beads.glsl"
#endif

float GE_EZTreeLeafAlpha(vec4 albedo)
{
    const float kAuthoredAlphaMax = 0.999;
    const float kMissingTextureSaturationMax = 0.02;
    const float kMissingTextureMinChannel = 0.85;
    const float kChromaCutoutLo = 0.035;
    const float kChromaCutoutHi = 0.16;

    // Match upstream EZ-Tree for authored PNG leaves: use texture alpha
    // directly with the material alpha-test cutoff.
    if (albedo.a < kAuthoredAlphaMax)
        return albedo.a;

    float maxChannel = max(max(albedo.r, albedo.g), albedo.b);
    float minChannel = min(min(albedo.r, albedo.g), albedo.b);
    float saturation = maxChannel - minChannel;
    // The material default albedo is 1x1 opaque white. Chroma cutout of that
    // sample discards every card, so a missing bind still draws the tint.
    if (saturation <= kMissingTextureSaturationMax && minChannel >= kMissingTextureMinChannel)
        return 1.0;

    // Some external atlases are opaque RGB sheets. Infer a cutout from
    // leaf-like chroma instead of brightness so white/gray atlas backing does
    // not survive alpha testing.
    float greenDominance = albedo.g - max(albedo.r, albedo.b);
    return smoothstep(kChromaCutoutLo, kChromaCutoutHi, max(saturation * 0.75, greenDominance * 1.5));
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    vec2 uvAlbedo = GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);

    // A far leaf reads the last levels, where the filtered alpha falls under the cutoff. There the
    // coverage test compares the alpha with the leaf's seed (UV1.x). The alpha of that test keeps at
    // least 32 texels across, so a passing leaf keeps a leaf shape. The color keeps the sampler's
    // own level, because a finer color level makes far leaves grainy. Depth-only variants read no
    // color, so they make one sample. An albedo map that keeps its alpha coverage in each mip
    // (TextureCook) needs neither: skip derivatives/tail math and read the mip-filtered alpha directly.
    float tailWeight = 0.0;
    vec4 shapeSample;
    float leafAlpha;
    // Compute derivatives in uniform control flow for WGSL / tint conformance.
    vec2 uvDx = dFdx(uvAlbedo);
    vec2 uvDy = dFdy(uvAlbedo);
    bool boundShape = false;
    if (Mat.AlbedoCoverageKept != 0u)
    {
        shapeSample = textureGrad(albedoMap, uvAlbedo, uvDx, uvDy);
        leafAlpha = GE_EZTreeLeafAlpha(shapeSample);
        o.opacity = leafAlpha * Mat.uBaseColor.a;
    }
    else
    {
        float footprint = GE_MaskCoverageMajorFootprint(uvDx, uvDy, GE_MATERIAL_MIP_BIAS);
        tailWeight = GE_MaskCoverageTailWeight(footprint);
        boundShape = footprint > kFoliageShapeFootprint;
        float shapeGradient = kFoliageShapeFootprint * exp2(-GE_MATERIAL_MIP_BIAS);
        vec2 shapeDx = boundShape ? vec2(shapeGradient, 0.0) : uvDx;
        vec2 shapeDy = boundShape ? vec2(0.0, shapeGradient) : uvDy;
        shapeSample = textureGrad(albedoMap, uvAlbedo, shapeDx, shapeDy);
        leafAlpha = GE_EZTreeLeafAlpha(shapeSample);
        o.opacity = GE_MaskCoverageLeafOpacity(leafAlpha, Mat.uBaseColor.a,
                                               clamp(Props.alphaCutoff, 0.0, 1.0), tailWeight, sIn.uv1.x);
    }

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    vec2 uvMR = GE_TransformUV(sIn.uv0, sIn.textureST[2], sIn.textureST2[2]);
    vec2 uvNormal = GE_TransformUV(sIn.uv0, sIn.textureST[1], sIn.textureST2[1]);
    vec4 albedo = boundShape ? textureGrad(albedoMap, uvAlbedo, uvDx, uvDy) : shapeSample;
    float colorAlpha = boundShape ? GE_EZTreeLeafAlpha(albedo) : leafAlpha;
    float colorTrust = max(smoothstep(0.45, 0.95, colorAlpha), tailWeight);
    vec3 leafColor = mix(Mat.uBaseColor.rgb, albedo.rgb, colorTrust);
    o.baseColor = leafColor * Mat.uBaseColor.rgb;

    vec4 mr = texture(metallicRoughnessMap, uvMR);
    o.roughness = mr.g * Mat.uParams0.y;
    o.metallic = mr.b * Mat.uParams0.x;

    vec2 uvAO = GE_TransformUV(sIn.uv0, sIn.textureST[4], sIn.textureST2[4]);
    o.ao = texture(aoMap, uvAO).r;
    // UV1.y stores the rest-pose canopy occlusion. UV1.x is the wind seed.
    o.ao *= 1.0 - clamp(sIn.uv1.y, 0.0, 1.0);

#ifdef HAS_TANGENT
    // Z reconstructed — see GE_DecodeTangentNormal (uniform for RGB8 and BC5 payloads).
    vec3 tn = GE_DecodeTangentNormal(texture(normalMap, uvNormal));
    o.normalWS = normalize(sIn.TBN * tn);
#else
    o.normalWS = normalize(sIn.normalWS);
#endif

    // Thin-leaf subsurface translucency (backlit wrap scatter).
    o.subsurfaceColor = o.baseColor * vec3(0.74, 0.98, 0.36);
    o.thickness = 0.14;

#if !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE)
    // Backlit fake-SSS fallback when the material variant does not enable GE_SUBSURFACE_ENABLED.
#ifndef GE_SUBSURFACE_ENABLED
    if (Light.uLightDirWorld.w > 0.0)
    {
        vec3 sunToLight = normalize(-Light.uLightDirWorld.xyz);
        vec3 distorted = normalize(sunToLight + o.normalWS * 0.35);
        float backView = pow(clamp(dot(sIn.viewDirWS, -distorted), 0.0, 1.0), 3.0);
        float wrap = 0.06 + backView * 0.28;
        o.emissive += o.subsurfaceColor * Light.uLightColorWorld.rgb * (Light.uLightDirWorld.w * wrap * o.ao * 0.08);
    }
#endif

    // Shelter-gated foliage wetness, glossy specular tightening, and photoreal surface beads.
    float leafWetness = clamp(Light.uClimate.y, 0.0, 1.0);
    if (leafWetness > 0.001 && Light.uRainFootprint.z > Light.uRainFootprint.x)
        leafWetness *= GE_SurfaceRainExposure(sIn.positionWS, 0.30);
    float dropScale = GE_WaterDropScale(Light.uWeatherWindCount.y, 0.0);
    vec2 cardRel = sIn.uv0 * 0.40;
    vec2 cardCoord = cardRel + vec2(sIn.uv1.x * 7.1, sIn.uv1.x * 3.3);
    float beadIntensity = leafWetness * max(Light.uClimate.x, leafWetness * 0.5);
    GE_SurfaceBeadField beads = GE_SurfaceRainBeadsRich(
        cardCoord, cardRel, vec2(0.0, -1.0), 0.25, beadIntensity, dropScale);
    if (leafWetness > 0.001)
    {
        o.baseColor *= mix(1.0, 0.76, leafWetness);
        o.roughness = mix(o.roughness, min(o.roughness, 0.16), leafWetness);

        o.baseColor *= 1.0 - beads.contactShadow * 0.24 * leafWetness;
        o.baseColor *= 1.0 + beads.internalCaustic * 0.32 * leafWetness;

        vec3 baseN = o.normalWS;
#ifdef HAS_TANGENT
        vec3 leafTan = normalize(sIn.TBN[0]);
        vec3 leafBit = normalize(sIn.TBN[1]);
#else
        vec3 upRef = abs(baseN.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3 leafTan = normalize(cross(upRef, baseN));
        vec3 leafBit = cross(baseN, leafTan);
#endif
        vec3 beadNormal = normalize(baseN + (leafTan * beads.normalSlope.x + leafBit * beads.normalSlope.y) * leafWetness);
        o.clearCoat = clamp(leafWetness * 0.35 + beads.coverage * 0.95, 0.0, 1.0);
        o.clearCoatIor = 1.333;
        o.clearCoatRoughness = mix(0.08, 0.015, beads.coverage);
        o.coatDarkening = 0.16 * leafWetness;
        o.coatNormalWS = beadNormal;
#ifdef GE_CLEARCOAT_ENABLED
        o.roughness = mix(o.roughness, o.roughness * 0.78, leafWetness);
#ifndef GE_COAT_NORMAL_ENABLED
        o.normalWS = beadNormal;
#endif
#else
        o.roughness = mix(o.roughness, 0.045, smoothstep(0.0, 0.55, beads.coverage * leafWetness));
        o.normalWS = beadNormal;
#endif
    }
#endif
#endif

    return o;
}
