// @texture albedoMap srgb
// @texture normalMap linear
// @texture metallicRoughnessMap linear
// @texture emissiveMap srgb
// @texture aoMap linear
// @texture coatNormalMap linear
// @texture gltfSheenColorMap srgb
// @texture gltfDataMap0 linear
// @texture gltfDataMap1 linear
// @texture gltfDataMap2 linear
// @texture gltfDataMap3 linear
// @texture gltfDataMap4 linear
// @texture gltfDataMap5 linear
// @maskCoverageSeed

// The imported surface reserves slots 6..11 for physical maps.
#define GE_GLTF_PHYSICAL_TEXTURES
#undef GE_DETAIL_ENABLED
#define EvaluateSurface GE_EvaluateGltfBase
#include "standard_pbr.glsl"
#undef EvaluateSurface

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
struct GE_GltfUVFootprint
{
    vec2 Dx0;
    vec2 Dy0;
    vec2 Dx1;
    vec2 Dy1;
};

vec4 GE_GltfSample(SurfaceInput sIn, GE_GltfUVFootprint footprint, uint slot)
{
    vec4 st = sIn.textureST[slot];
    vec4 st2 = sIn.textureST2[slot];
    bool uv1 = st.w == 1.0;
    vec2 uv = GE_TransformUV(uv1 ? sIn.uv1 : sIn.uv0, st, st2);
    vec2 dx = uv1 ? footprint.Dx1 : footprint.Dx0;
    vec2 dy = uv1 ? footprint.Dy1 : footprint.Dy0;
    return textureGrad(GE_MATERIAL_TEXTURE(slot), uv,
                       vec2(dot(dx, st.xy), dot(dx, st2.xy)),
                       vec2(dot(dy, st.xy), dot(dy, st2.xy)));
}

uint GE_GltfMapSlot(uint word, uint offset)
{
    return (word >> (offset * 4u)) & 15u;
}

#ifdef GE_GLASS_SHADOW_COLOR
float GE_GltfGlassTransmission(vec2 uv0, vec2 uv1, float weight)
{
    uint slot = GE_GltfMapSlot(uint(Mat.uUser0.y), 2u);
    vec4 st = ge_MatData.TextureST[slot];
    vec4 st2 = ge_MatData.TextureST2[slot];
    vec2 uv = GE_TransformUV(st.w == 1.0 ? uv1 : uv0, st, st2);
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    return slot != 0u ? weight * textureGrad(GE_MATERIAL_TEXTURE(slot), uv, dx, dy).r : weight;
}
#endif
#endif

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = GE_EvaluateGltfBase(sIn);
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    GE_GltfUVFootprint footprint = GE_GltfUVFootprint(dFdx(sIn.uv0), dFdy(sIn.uv0), dFdx(sIn.uv1), dFdy(sIn.uv1));
    uint firstSlots = uint(Mat.uUser0.x);
    uint secondSlots = uint(Mat.uUser0.y);
#ifdef GE_SHEEN_ENABLED
    uint sheenColor = GE_GltfMapSlot(firstSlots, 0u);
    uint sheenRoughness = GE_GltfMapSlot(firstSlots, 1u);
    if (sheenColor != 0u)
        o.sheenColor *= GE_GltfSample(sIn, footprint, sheenColor).rgb;
    if (sheenRoughness != 0u)
        o.sheenRoughness *= GE_GltfSample(sIn, footprint, sheenRoughness).a;
#endif
#ifdef GE_CLEARCOAT_ENABLED
    uint coatWeight = GE_GltfMapSlot(firstSlots, 2u);
    uint coatRoughness = GE_GltfMapSlot(firstSlots, 3u);
    if (coatWeight != 0u)
        o.clearCoat *= GE_GltfSample(sIn, footprint, coatWeight).r;
    if (coatRoughness != 0u)
        o.clearCoatRoughness *= GE_GltfSample(sIn, footprint, coatRoughness).g;
#endif
#if defined(GE_COAT_NORMAL_ENABLED) && defined(HAS_TANGENT)
    vec3 coatNormal = GE_DecodeTangentNormal(GE_GltfSample(sIn, footprint, 5u));
    coatNormal.xy *= Mat.uUser0.w;
    o.coatNormalWS = sIn.textureST[5].w == 1.0 ? GE_StandardUV1NormalWS(sIn, coatNormal)
                                             : normalize(sIn.TBN * coatNormal);
#endif
#ifdef GE_ANISOTROPY_ENABLED
    uint anisotropyMap = GE_GltfMapSlot(firstSlots, 4u);
    if (anisotropyMap != 0u)
    {
        vec3 sampleValue = GE_GltfSample(sIn, footprint, anisotropyMap).rgb;
        vec2 direction = sampleValue.rg * 2.0 - 1.0;
        o.anisotropy *= sampleValue.b;
        if (dot(direction, direction) > 1.0e-8)
            o.anisotropyRotation += atan(direction.y, direction.x);
    }
#endif
#ifdef GE_IRIDESCENCE_ENABLED
    uint filmWeight = GE_GltfMapSlot(secondSlots, 0u);
    uint filmThickness = GE_GltfMapSlot(secondSlots, 1u);
    if (filmWeight != 0u)
        o.thinFilmWeight *= GE_GltfSample(sIn, footprint, filmWeight).r;
    if (filmThickness != 0u)
        o.thinFilmThickness = mix(Mat.uUser0.z, o.thinFilmThickness, GE_GltfSample(sIn, footprint, filmThickness).g);
#endif
#ifdef GE_TRANSMISSION_ENABLED
    uint transmission = GE_GltfMapSlot(secondSlots, 2u);
    uint thickness = GE_GltfMapSlot(secondSlots, 3u);
    if (transmission != 0u)
        o.transmissionWeight *= GE_GltfSample(sIn, footprint, transmission).r;
    if (thickness != 0u)
        o.refractionDistance *= GE_GltfSample(sIn, footprint, thickness).g;
#endif
#endif
    return o;
}
