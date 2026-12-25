// Surface shader: Standard PBR (unified).
// When no texture is assigned, 1x1 default textures yield identity values
// so the material params control the result.
// Texture names (albedoMap, normalMap, …) are provided by the adapter's
// bindless slot macros.
//
// The declared texture set. The ladder names keep their canonical ordinals;
// heightMap, this surface's own name, packs onto the first free one, 6, and
// the four detail maps occupy their secondary ordinals 8..11.
// @texture albedoMap srgb
// @texture normalMap linear
// @texture metallicRoughnessMap linear
// @texture emissiveMap srgb
// @texture aoMap linear
// @texture coatNormalMap linear
// @texture heightMap linear
// @texture detailAlbedoMap srgb
// @texture detailNormalMap linear
// @texture detailRoughnessMap linear
// @texture detailCavityMap linear
// @maskCoverageSeed
//
// Parallax (GE_PARALLAX_MARCH): a bound height map displaces uv0 by the relief
// march, and every map samples at the displaced UV through its own tiling with
// textureGrad at the UNDISPLACED footprint, so the march's discontinuities at
// relief edges never pick a wrong mip. The hit then marches toward the primary
// directional light, and the lighting darkens that light's direct term by the
// result. Hex tiling never reaches this path: the keyword is refused while it is on.

// The emission's exposure weight (uParams19.w, emissiveExposureWeight): the forward adapter shows the
// emission as emission x exposure^weight, so 1 is physical and 0 shows it at its authored brightness
// whatever the view's exposure (Adapters/adapter_forward.glsl).
#define GE_SURFACE_EMISSIVE_EXPOSURE_WEIGHT Mat.uParams19.w

// Runtime virtual texture cache: opt-in per material. The projected albedo is blended over
// baseColor in the colour path only; depth and motion variants keep their minimal layout.
#if defined(GE_RUNTIME_VIRTUAL_TEXTURE_ENABLED) && !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
#include "../Includes/frame_linear_clamp_sampler.glsl"
layout(set = 0, binding = 82) uniform texture2DArray ge_runtimeVirtualTextureCacheTex;
#include "../Includes/runtime_virtual_texture_sample.glsl"
#endif

#ifdef GE_SURFACE_UV_FOOTPRINT
// The undisplaced uv0 footprint through a map's tiling: the transforms are affine, so the
// gradients are exact.
void GE_StandardTiledFootprint(vec4 st, vec4 st2, vec4 uvFootprint, out vec2 uvPerPixelX, out vec2 uvPerPixelY)
{
    uvPerPixelX = vec2(dot(uvFootprint.xy, st.xy), dot(uvFootprint.xy, st2.xy));
    uvPerPixelY = vec2(dot(uvFootprint.zw, st.xy), dot(uvFootprint.zw, st2.xy));
}
#endif

#ifdef GE_PARALLAX_MARCH
float GE_ParallaxSampleHeight(vec2 uvHeight, float lod)
{
    return textureLod(GE_USER_TEXTURE(heightMap), uvHeight, lod).r;
}

#ifndef GE_COMPAT_PROFILE
#define GE_PARALLAX_MAX_SLAB
float GE_ParallaxSampleMaxSlab(vec2 uvHeight)
{
    uint slabIdx = Mat.HeightMaxSlabIndex;
    if (slabIdx == 0u)
        return 1.0;
#ifdef GE_CAN_SPECIALIZE_MATERIAL_ROW
    if (GE_FORWARD_MATERIAL_ROW != kPerInstanceMaterialRow)
    {
        ivec2 sz = textureSize(ge_BindlessTextures[slabIdx], 0);
        if (sz.x <= 1 || sz.y <= 1)
            return 1.0;
        ivec2 cell = ivec2(floor(fract(uvHeight) * vec2(sz))) & (sz - ivec2(1));
        return texelFetch(ge_BindlessTextures[slabIdx], cell, 0).r;
    }
#endif
    ivec2 sz = textureSize(ge_BindlessTextures[nonuniformEXT(slabIdx)], 0);
    if (sz.x <= 1 || sz.y <= 1)
        return 1.0;
    ivec2 cell = ivec2(floor(fract(uvHeight) * vec2(sz))) & (sz - ivec2(1));
    return texelFetch(ge_BindlessTextures[nonuniformEXT(slabIdx)], cell, 0).r;
}
#endif

#ifdef GE_PARALLAX_SILHOUETTE
#include "../Includes/interleaved_gradient_noise.glsl"
#endif

#include "../Includes/parallax_occlusion.glsl"

// What the relief march hands the rest of the surface: where every map samples, and what the
// lighting and the steps view read.
struct GE_StandardRelief
{
    vec2 uv0;                    // uv0 displaced to the relief hit, repeats
    float primaryLightOcclusion; // the hit's self-shadow toward the primary directional light, 0..1
    int heightSamples;           // height samples the view march and the self-shadow took
#ifdef GE_PARALLAX_WRITES_DEPTH
    float depthMetres;           // metres along the view ray from the polygon to the hit
#endif
#if defined(GE_PARALLAX_WRITES_DEPTH) && defined(GE_PARALLAX_DEPTH_TOLERANCE)
    float stepMetres;            // metres along the view ray one linear step spans
#endif
#ifdef GE_PARALLAX_READS_DEPTH
    bool hidden;                 // the prepass's depth here is something in front of the relief
#endif
#ifdef GE_PARALLAX_SILHOUETTE
    bool clipped;                // true when the ray exited the curved shell or UV bounds
    vec3 rotAxisN;               // seen-face normal axis for curved tangent-frame rotation
    vec3 rotAxisT;               // tangent ray axis for curved tangent-frame rotation
    float rotAngle;              // radians rotated around the osculating shell
    bool hasSlopeNormal;         // true when heightfield slope normal reconstruction ran
    vec3 slopeNormalWS;          // world-space heightfield slope normal
    float hitDepthMetres;        // ray distance to hit for triplanar projection
    float uvPerMetre;            // uv repeats per world metre for triplanar scaling
#endif
};

// The relief at this pixel. reliefDepth rides uParams16.y (LegacyMaterialLanes.h), a fraction of
// one height repeat; 0 skips the march.
GE_StandardRelief GE_StandardParallax(SurfaceInput sIn)
{
    vec4 heightRow0 = sIn.textureST[GE_TEXSLOT_heightMap];
    vec4 heightRow1 = sIn.textureST2[GE_TEXSLOT_heightMap];
    GE_ParallaxFrame frame = GE_ParallaxBuildFrame(sIn.normalWS, sIn.tangentWS.xyz, sIn.positionFootprintX,
                                                   sIn.positionFootprintY, sIn.uvFootprint.xy, sIn.uvFootprint.zw);
#ifdef GE_PARALLAX_SILHOUETTE
    int silhouetteMode = int(clamp(floor(Mat.uParams3.z + 0.5), 0.0, 3.0));
    GE_ParallaxRay ray = GE_ParallaxSetupSilhouetteRay(frame, sIn.viewDirWS, Mat.uParams16.y, sIn.uv0,
                                                       silhouetteMode, sIn.normalFootprintX, sIn.normalFootprintY,
                                                       heightRow0, heightRow1);
#else
    GE_ParallaxRay ray = GE_ParallaxSetupRay(frame, sIn.viewDirWS, Mat.uParams16.y, heightRow0, heightRow1);
#endif
    vec2 heightTexels = vec2(textureSize(GE_USER_TEXTURE(heightMap), 0));
    float lod = GE_ParallaxMarchLod(frame, heightRow0, heightRow1, heightTexels, ge_mipBiasParams.x);
    vec2 heightUv = GE_TransformUV(sIn.uv0, heightRow0, heightRow1);
#ifdef GE_PARALLAX_READS_DEPTH
    // The prepass marched and wrote the hit's depth; rebuild the hit from it rather than march again.
    GE_ParallaxHit hit = GE_ParallaxHitAtDepth(ray, sIn.prepassDepthOffset);
    float rayDepthError = ray.depthMetres > 0.0 ? sIn.prepassDepthOffsetError / ray.depthMetres : 0.0;
  #ifdef GE_PARALLAX_SILHOUETTE
    GE_ParallaxReliefCheck check = GE_ParallaxCheckSilhouetteRelief(
        heightUv, ray, hit.rayDepth, sIn.prepassDepthOffset, sIn.prepassDepthOffsetError, rayDepthError, lod);
  #else
    GE_ParallaxReliefCheck check = GE_ParallaxCheckRelief(heightUv, ray, hit.rayDepth, rayDepthError, lod);
  #endif
    hit.fetches = check.fetches;
#else
    GE_ParallaxHit hit = GE_ParallaxMarch(heightUv, ray, lod);
#endif

    GE_StandardRelief relief;
#ifdef GE_PARALLAX_READS_DEPTH
    relief.hidden = !check.onRelief;
#endif
#ifdef GE_PARALLAX_SILHOUETTE
    float contactBlend = clamp(Mat.uParams4.w, 0.0, 1.0);
    if (!hit.clipped && contactBlend > 0.0)
    {
        // Only soften silhouette shell exits (ray.canClip). Do not derive a contact gap from
        // (1.0 - hit.rayDepth) or the relief's own prepass depth, which punches holes in solid mortar floors.
        float contactGapMetres = -1.0;
        float contactCov = GE_ParallaxContactCoverage(hit.rayDepth, ray.maxShellDepth, ray.canClip,
                                                      contactBlend, contactGapMetres, ray.reliefMetres);
        if (contactCov < 1.0 && contactCov <= GE_InterleavedGradientNoise(sIn.fragCoordXY))
            hit.clipped = true;
    }
    relief.clipped = hit.clipped;
    relief.rotAxisN = frame.normal * ray.faceSign;
    relief.rotAxisT = ray.tangentRayDir;
    relief.rotAngle = hit.normalRotationAngle;
    relief.hasSlopeNormal = false;
    relief.slopeNormalWS = frame.normal;
    relief.hitDepthMetres = hit.rayDepth * (ray.rayLengthMetres > 0.0 ? ray.rayLengthMetres : ray.reliefMetres);
    relief.uvPerMetre = 1.0 / max(sqrt(length(cross(frame.axisU, frame.axisV))), 1.0e-4);
  #if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    float slopeStrength = clamp(Mat.uParams4.y, 0.0, 2.0);
    if (!hit.clipped && slopeStrength > 0.0)
    {
        relief.slopeNormalWS = GE_ParallaxSlopeNormal(frame, ray, heightUv + hit.heightUvOffset,
                                                      heightRow0, heightRow1, heightTexels, lod, slopeStrength);
        relief.hasSlopeNormal = true;
    }
  #endif
#endif
    relief.uv0 = sIn.uv0 + hit.surfaceUvOffset;
#ifdef GE_PARALLAX_SILHOUETTE
    GE_ParallaxShadow shadow;
    shadow.light = 1.0;
    shadow.fetches = 0;
  #ifndef GE_DEPTH_ONLY_FRAGMENT
    if (!hit.clipped)
    {
        GE_ParallaxFrame shadowFrame = frame;
        shadowFrame.normal = normalize(GE_ParallaxRotateVector(frame.normal, relief.rotAxisN, relief.rotAxisT,
                                                               relief.rotAngle));
        shadow = GE_ParallaxSelfShadow(shadowFrame, ray, hit, heightUv, sIn.primaryLightDirectionWS,
                                       heightRow0, heightRow1, heightTexels, ge_mipBiasParams.x);
    }
  #endif
#else
    GE_ParallaxShadow shadow = GE_ParallaxSelfShadow(frame, ray, hit, heightUv, sIn.primaryLightDirectionWS,
                                                     heightRow0, heightRow1, heightTexels, ge_mipBiasParams.x);
#endif
    relief.primaryLightOcclusion = shadow.light;
    relief.heightSamples = hit.fetches + shadow.fetches;
#ifdef GE_PARALLAX_WRITES_DEPTH
  #ifdef GE_PARALLAX_SILHOUETTE
    if (ray.linearSteps == 0 && !hit.clipped && ray.reliefMetres > 0.0 && Mat.uParams3.w > 0.0)
    {
        // Straight-on extruded shell: write vertical relief depth even when lateral shift < 0.5 px.
        float h0 = GE_ParallaxSampleHeight(heightUv, lod);
        relief.depthMetres = max(1.0 - h0, 0.0) * ray.reliefMetres;
        relief.heightSamples += 1;
    }
    else
    {
        relief.depthMetres = hit.rayDepth * ray.depthMetres;
    }
  #else
    relief.depthMetres = hit.rayDepth * ray.depthMetres;
  #endif
#endif
#if defined(GE_PARALLAX_WRITES_DEPTH) && defined(GE_PARALLAX_DEPTH_TOLERANCE)
    relief.stepMetres = ray.depthMetres / float(max(ray.linearSteps, 1));
#endif
    return relief;
}

// One map at uv0 through its own tiling, sampled with the undisplaced footprint.
vec4 GE_StandardSampleAt(GE_MaterialTexture map, vec4 st, vec4 st2, vec2 uv0, vec4 uvFootprint)
{
    vec2 uvPerPixelX, uvPerPixelY;
    GE_StandardTiledFootprint(st, st2, uvFootprint, uvPerPixelX, uvPerPixelY);
    return textureGrad(map, GE_TransformUV(uv0, st, st2), uvPerPixelX, uvPerPixelY);
}

#if defined(GE_PARALLAX_SILHOUETTE) && !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
vec4 GE_StandardSampleTriplanar(GE_MaterialTexture map, vec4 st, vec4 st2,
                                vec3 hitPosRel, vec3 posDx, vec3 posDy,
                                float uvPerMetre, vec3 weights)
{
    vec2 pX = hitPosRel.zy * uvPerMetre;
    vec2 pY = hitPosRel.xz * uvPerMetre;
    vec2 pZ = hitPosRel.xy * uvPerMetre;
    vec2 dxX, dyX, dxY, dyY, dxZ, dyZ;
    GE_StandardTiledFootprint(st, st2, vec4(posDx.zy * uvPerMetre, posDy.zy * uvPerMetre), dxX, dyX);
    GE_StandardTiledFootprint(st, st2, vec4(posDx.xz * uvPerMetre, posDy.xz * uvPerMetre), dxY, dyY);
    GE_StandardTiledFootprint(st, st2, vec4(posDx.xy * uvPerMetre, posDy.xy * uvPerMetre), dxZ, dyZ);
    return textureGrad(map, GE_TransformUV(pX, st, st2), dxX, dyX) * weights.x
         + textureGrad(map, GE_TransformUV(pY, st, st2), dxY, dyY) * weights.y
         + textureGrad(map, GE_TransformUV(pZ, st, st2), dxZ, dyZ) * weights.z;
}
#endif
#else
// One map at `uv` through its own tiling and the material's hex blend.
vec4 GE_StandardSampleHex(GE_MaterialTexture map, vec2 uv, vec4 st, vec4 st2)
{
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE) && !defined(GE_WGSL_COOK)
    // Without hex tiling both samples use the same transformed UV and the blend weight is zero.
    if (!GE_FORWARD_HEX_TILING || Mat.uParams0.z < 0.5)
        return texture(map, GE_TransformUV(uv, st, st2));
#endif
    vec2 uvA, uvB;
    float blend = 0.0;
    GE_ComputeHexBlendUV(uv, st, st2, Mat.uParams0.z, Mat.uParams0.w, Mat.uParams3.x, uvA, uvB, blend);
    return mix(texture(map, uvA), texture(map, uvB), blend);
}

#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
// The tangent-space normal at `uv` through its own tiling and the hex blend: each sample is decoded,
// then the two are mixed.
vec3 GE_StandardSampleHexNormal(GE_MaterialTexture map, vec2 uv, vec4 st, vec4 st2)
{
    vec2 uvA, uvB;
    float blend = 0.0;
    GE_ComputeHexBlendUV(uv, st, st2, Mat.uParams0.z, Mat.uParams0.w, Mat.uParams3.x, uvA, uvB, blend);
    return mix(GE_DecodeTangentNormal(texture(map, uvA)), GE_DecodeTangentNormal(texture(map, uvB)), blend);
}
#endif
#endif

#ifdef GE_MASK_COVERAGE_SEED
// The far mask (mask_coverage.glsl): the albedo footprint selects the coverage test, and past the
// 32-texel bound the alpha is read at the bound, so a triangle that passes keeps the mask's shape.

// UV per pixel of the albedo map at uv0, through its tiling, along the longer axis.
float GE_StandardMaskFootprint(SurfaceInput sIn)
{
    vec4 st = sIn.textureST[0];
    vec4 st2 = sIn.textureST2[0];
#ifdef GE_SURFACE_UV_FOOTPRINT
    vec2 uvDx, uvDy;
    GE_StandardTiledFootprint(st, st2, sIn.uvFootprint, uvDx, uvDy);
#else
    vec2 uv = GE_TransformUV(sIn.uv0, st, st2);
    vec2 uvDx = GE_DFDX(uv);
    vec2 uvDy = GE_DFDY(uv);
#endif
    return GE_AnisotropicMaskFootprint(uvDx, uvDy, GE_MATERIAL_MIP_BIAS);
}

// The weight of the far test. It is 0 when the albedo map keeps its alpha coverage in each mip
// (TextureCook): the cutoff test then keeps the coverage.
float GE_StandardMaskTail(SurfaceInput sIn)
{
    return Mat.AlbedoCoverageKept != 0u ? 0.0 : GE_MaskCoverageTailWeight(GE_StandardMaskFootprint(sIn));
}

// The alpha of `map` at `uv` through its tiling, read at the 32-texel bound. The bound is the same
// along both axes, so the hex rotation does not change it.
float GE_StandardMaskShapeAlpha(GE_MaterialTexture map, vec2 uv, vec4 st, vec4 st2)
{
    float shapeGradient = GE_MaskCoverageShapeGradient(GE_MATERIAL_MIP_BIAS);
    vec2 shapeDx = vec2(shapeGradient, 0.0);
    vec2 shapeDy = vec2(0.0, shapeGradient);
#ifdef GE_PARALLAX_MARCH
    return textureGrad(map, GE_TransformUV(uv, st, st2), shapeDx, shapeDy).a;
#else
    if (!GE_FORWARD_HEX_TILING || Mat.uParams0.z < 0.5)
        return textureGrad(map, GE_TransformUV(uv, st, st2), shapeDx, shapeDy).a;
    vec2 uvA, uvB;
    float blend = 0.0;
    GE_ComputeHexBlendUV(uv, st, st2, Mat.uParams0.z, Mat.uParams0.w, Mat.uParams3.x, uvA, uvB, blend);
    return mix(textureGrad(map, uvA, shapeDx, shapeDy).a, textureGrad(map, uvB, shapeDx, shapeDy).a, blend);
#endif
}
#endif

// The crossfade (material keyword UV1Crossfade): the albedo, metallic-roughness, occlusion and normal
// maps also sample at uv1, and the vertex alpha is the weight of the uv1 samples, not an opacity.
#if defined(GE_UV1_CROSSFADE) && defined(HAS_UV1) && defined(HAS_COLOR) && !defined(GE_PARALLAX_MARCH)
#define GE_STANDARD_UV1_CROSSFADE
#endif

#if defined(FORWARD_PLUS) && defined(ALPHA_TEST) && !defined(GE_COMPAT_PROFILE) && !defined(GE_WGSL_COOK) \
    && !defined(GE_PARALLAX_MARCH) && !defined(GE_STANDARD_UV1_CROSSFADE)
#define GE_STANDARD_WHITE_MAP_SPECIALIZATION
layout(constant_id = 308) const uint GE_STANDARD_WHITE_MAPS = 0u;
layout(constant_id = 309) const uint GE_STANDARD_WHITE_METAL_ROUGH = 0u;
#endif

#if (defined(GE_STANDARD_UV1_CROSSFADE) || defined(GE_GLTF_PHYSICAL_TEXTURES)) && defined(HAS_TANGENT) \
    && !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
// The world normal of tangent-space `tn` in the frame of uv1: T is the rise of uv1.x from screen
// derivatives, B = cross(N, T) times the mesh's handedness. Where the derivatives read zero (the
// compat profile), the uv0 tangent stands in.
vec3 GE_StandardUV1NormalWS(SurfaceInput sIn, vec3 tn)
{
    vec3 N = sIn.TBN[2];
    vec3 dpdx = GE_DFDX(sIn.positionRelWS);
    vec3 dpdy = GE_DFDY(sIn.positionRelWS);
    vec2 duvdx = GE_DFDX(sIn.uv1);
    vec2 duvdy = GE_DFDY(sIn.uv1);
    // The gradient of uv1.x in the surface plane. The determinant's sign keeps it pointing up the
    // gradient on either winding of the screen.
    float determinant = dot(N, cross(dpdx, dpdy));
    vec3 T = (cross(dpdy, N) * duvdx.x + cross(N, dpdx) * duvdy.x) * (determinant < 0.0 ? -1.0 : 1.0);
    T -= N * dot(N, T);
    float lengthSquared = dot(T, T);
    T = lengthSquared > 1.0e-20 ? T * inversesqrt(lengthSquared) : sIn.TBN[0];
    vec3 B = cross(N, T) * (sIn.tangentWS.w < 0.0 ? -1.0 : 1.0);
    return normalize(mat3(T, B, N) * tn);
}
#endif

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

#if defined(GE_MASK_COVERAGE_SEED) && defined(GE_DEPTH_ONLY_FRAGMENT) && \
    !defined(GE_PARALLAX_MARCH) && !defined(GE_STANDARD_UV1_CROSSFADE) && !defined(GE_COMPAT_PROFILE)
    // Depth passes need only coverage. In the mip tail the bounded sample already provides it.
    // WGSL admits no implicit-derivative sample below a non-uniform return, so compat takes the full path.
    float maskTail = GE_StandardMaskTail(sIn);
    if (maskTail > 0.0)
    {
        float alpha = GE_StandardMaskShapeAlpha(albedoMap, sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
        float scale = Mat.uBaseColor.a * sIn.vertexColor.a;
        o.opacity = GE_MaskCoverageOpacity(alpha, scale, clamp(Props.alphaCutoff, 0.0, 1.0), maskTail,
                                           sIn.maskCoverageThreshold);
        return o;
    }
#define GE_STANDARD_DEPTH_MASK_TESTED
#endif

#ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    // Compute screen-space UV gradients outside the bundle branch so quad derivatives remain valid.
    vec2 vmUv = GE_TransformUV(sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
  #ifdef GE_SURFACE_UV_FOOTPRINT
    vec2 vmUvDx, vmUvDy;
    GE_StandardTiledFootprint(sIn.textureST[0], sIn.textureST2[0], sIn.uvFootprint, vmUvDx, vmUvDy);
  #else
    vec2 vmUvDx = GE_DFDX(vmUv);
    vec2 vmUvDy = GE_DFDY(vmUv);
  #endif
    bool vmResolved = false;
    GE_VirtualMaterialSample vmSample;
    vmSample.Color = vec4(1.0);
    vmSample.Normal = vec4(0.5, 0.5, 1.0, 1.0);
    vmSample.Orm = vec4(1.0, 1.0, 0.0, 1.0);
    vmSample.FineLayer = kGE_VirtualMaterialNoPage;
    vmSample.CoarseLayer = kGE_VirtualMaterialNoPage;
    vmSample.FineMip = 0xffu;
    vmSample.CoarseMip = 0xffu;
    vmSample.CollapsedSingleSample = false;
  #ifdef GE_STANDARD_UV1_CROSSFADE
    vec2 vmUv1 = GE_TransformUV(sIn.uv1, sIn.textureST[0], sIn.textureST2[0]);
    vec2 vmUv1Dx = GE_DFDX(vmUv1);
    vec2 vmUv1Dy = GE_DFDY(vmUv1);
    bool vmResolved1 = false;
    GE_VirtualMaterialSample vmSample1 = vmSample;
  #endif
#endif

#ifdef GE_PARALLAX_MARCH
    GE_StandardRelief relief = GE_StandardParallax(sIn);
    vec2 reliefUv0 = relief.uv0;
    o.primaryLightOcclusion = relief.primaryLightOcclusion;
  #ifdef GE_PARALLAX_STEPS_VIEW
    o.parallaxHeightSamples = relief.heightSamples;
  #endif
  #ifdef GE_PARALLAX_WRITES_DEPTH
    o.depthOffset = relief.depthMetres;
  #endif
  #if defined(GE_PARALLAX_WRITES_DEPTH) && defined(GE_PARALLAX_DEPTH_TOLERANCE)
    o.depthOffsetStep = relief.stepMetres;
  #endif
  #ifdef GE_PARALLAX_READS_DEPTH
    o.reliefHidden = relief.hidden;
  #endif
  #ifdef GE_PARALLAX_SILHOUETTE
    o.reliefClipped = relief.clipped;
  #endif
  #if defined(GE_PARALLAX_SILHOUETTE) && !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    GE_ParallaxCornerTriplanar triplanar = GE_ParallaxCornerTriplanarWeights(
        normalize(sIn.normalWS), sIn.parallaxMiterFactor, Mat.uParams4.z);
    vec3 triHitPosRel = sIn.positionRelWS - sIn.viewDirWS * relief.hitDepthMetres;
  #endif
  #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vmUv = GE_TransformUV(reliefUv0, sIn.textureST[0], sIn.textureST2[0]);
    if (Mat.VirtualMaterialBundleId != 0u)
    {
        vmSample = GE_VirtualMaterialSampleByBundleId(
            Mat.VirtualMaterialBundleId,
            vmUv,
            vmUvDx,
            vmUvDy,
            GE_MATERIAL_MIP_BIAS + GE_VirtualMaterialGetDirectoryMipBias(),
            vmResolved);
    }
    vec4 albedo = vmResolved
                      ? vmSample.Color
                      : GE_StandardSampleAt(albedoMap, sIn.textureST[0], sIn.textureST2[0], reliefUv0, sIn.uvFootprint);
  #else
    vec4 albedo = GE_StandardSampleAt(albedoMap, sIn.textureST[0], sIn.textureST2[0], reliefUv0, sIn.uvFootprint);
  #endif
  #if defined(GE_PARALLAX_SILHOUETTE) && !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    if (triplanar.blend > 0.001)
    {
        vec4 triAlbedo = GE_StandardSampleTriplanar(albedoMap, sIn.textureST[0], sIn.textureST2[0],
                                                     triHitPosRel, sIn.positionFootprintX, sIn.positionFootprintY,
                                                     relief.uvPerMetre, triplanar.axisWeights);
        albedo.rgb = mix(albedo.rgb, triAlbedo.rgb, triplanar.blend);
    }
  #endif
#else
    // Albedo: texture * UBO tint
#ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    if (Mat.VirtualMaterialBundleId != 0u)
    {
        vmSample = GE_VirtualMaterialSampleByBundleId(
            Mat.VirtualMaterialBundleId,
            vmUv,
            vmUvDx,
            vmUvDy,
            GE_MATERIAL_MIP_BIAS + GE_VirtualMaterialGetDirectoryMipBias(),
            vmResolved);
  #ifdef GE_STANDARD_UV1_CROSSFADE
        vmSample1 = GE_VirtualMaterialSampleByBundleId(
            Mat.VirtualMaterialBundleId,
            vmUv1,
            vmUv1Dx,
            vmUv1Dy,
            GE_MATERIAL_MIP_BIAS + GE_VirtualMaterialGetDirectoryMipBias(),
            vmResolved1);
  #endif
    }
    vec4 albedo = vmResolved
                      ? vmSample.Color
                      : GE_StandardSampleHex(albedoMap, sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
#else
    vec4 albedo = GE_StandardSampleHex(albedoMap, sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
#endif
  #ifdef GE_STANDARD_UV1_CROSSFADE
    float uv1Weight = sIn.vertexColor.a;
    #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec4 vmAlbedo1 = vmResolved1
                         ? vmSample1.Color
                         : GE_StandardSampleHex(albedoMap, sIn.uv1, sIn.textureST[0], sIn.textureST2[0]);
    albedo = mix(albedo, vmAlbedo1, uv1Weight);
    #else
    albedo = mix(albedo, GE_StandardSampleHex(albedoMap, sIn.uv1, sIn.textureST[0], sIn.textureST2[0]), uv1Weight);
    #endif
  #endif
#endif
#if !defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_MOTION_VECTORS)
    // custom0.rgb is the InstanceColor of a MeshRenderer instance: white unless one is set.
    o.baseColor = albedo.rgb * Mat.uBaseColor.rgb * sIn.vertexColor.rgb * sIn.custom0.rgb;
#ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    if (Mat.VirtualMaterialBundleId != 0u)
    {
        const uint vmDebugMode = GE_VirtualMaterialGetDirectoryDebugMode();
        if (vmDebugMode != 0u)
        {
            const uint vmBaseWord = GE_VirtualMaterialFindBundleBaseWord(Mat.VirtualMaterialBundleId);
            o.baseColor = GE_VirtualMaterialApplyDebugOverlay(vmSample, vmResolved, vmBaseWord, vmUv, o.baseColor);
        }
    }
#endif
#endif
#if defined(GE_PARALLAX_MARCH) && defined(ALPHA_TEST)
    // Coverage stays on the polygon in every pass (see GE_PARALLAX_MARCH): the cutout is read at
    // the undisplaced UV, exactly where the depth prepass and the cascades read it.
    o.opacity = GE_StandardSampleAt(albedoMap, sIn.textureST[0], sIn.textureST2[0], sIn.uv0, sIn.uvFootprint).a
              * Mat.uBaseColor.a * sIn.vertexColor.a;
#elif defined(GE_VIRTUAL_MATERIAL_TEXTURES) && (defined(ALPHA_TEST) || defined(GE_MASK_COVERAGE_SEED)) && !defined(GE_STANDARD_UV1_CROSSFADE)
    // Keep alpha-cutout silhouette identical across shadow, depth prepass, and forward passes by
    // reading alpha from the conventional albedoMap rather than quantized BC7 virtual page alpha.
    o.opacity = GE_StandardSampleHex(albedoMap, sIn.uv0, sIn.textureST[0], sIn.textureST2[0]).a
              * Mat.uBaseColor.a * sIn.vertexColor.a;
#elif defined(GE_STANDARD_UV1_CROSSFADE)
    o.opacity = albedo.a * Mat.uBaseColor.a;
#else
    o.opacity = albedo.a * Mat.uBaseColor.a * sIn.vertexColor.a;
#endif
#if defined(GE_MASK_COVERAGE_SEED) && !defined(GE_STANDARD_DEPTH_MASK_TESTED)
    // In the mip tail the far test keeps the coverage of the texture alpha on average (mask_coverage.glsl).
    float maskTail = GE_StandardMaskTail(sIn);
    if (maskTail > 0.0)
    {
        float maskAlpha = GE_StandardMaskShapeAlpha(albedoMap, sIn.uv0, sIn.textureST[0], sIn.textureST2[0]);
  #ifdef GE_STANDARD_UV1_CROSSFADE
        maskAlpha = mix(maskAlpha, GE_StandardMaskShapeAlpha(albedoMap, sIn.uv1, sIn.textureST[0], sIn.textureST2[0]),
                        uv1Weight);
        float maskScale = Mat.uBaseColor.a;
  #else
        float maskScale = Mat.uBaseColor.a * sIn.vertexColor.a;
  #endif
        o.opacity = GE_MaskCoverageOpacity(maskAlpha, maskScale, clamp(Props.alphaCutoff, 0.0, 1.0), maskTail,
                                           sIn.maskCoverageThreshold);
    }
#endif

#if defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS)
    return o;
#else

    // Metallic-roughness (glTF convention: G=roughness, B=metallic)
#ifdef GE_PARALLAX_MARCH
  #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec4 mr = vmResolved
                  ? vec4(1.0, vmSample.Orm.g, vmSample.Orm.b, 1.0)
                  : GE_StandardSampleAt(metallicRoughnessMap, sIn.textureST[2], sIn.textureST2[2], reliefUv0,
                                        sIn.uvFootprint);
  #else
    vec4 mr = GE_StandardSampleAt(metallicRoughnessMap, sIn.textureST[2], sIn.textureST2[2], reliefUv0,
                                  sIn.uvFootprint);
  #endif
  #ifdef GE_PARALLAX_SILHOUETTE
    if (triplanar.blend > 0.001)
    {
        vec4 triMr = GE_StandardSampleTriplanar(metallicRoughnessMap, sIn.textureST[2], sIn.textureST2[2],
                                                triHitPosRel, sIn.positionFootprintX, sIn.positionFootprintY,
                                                relief.uvPerMetre, triplanar.axisWeights);
        mr = mix(mr, triMr, triplanar.blend);
    }
  #endif
#else
#ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec4 mr = vmResolved
                  ? vec4(1.0, vmSample.Orm.g, vmSample.Orm.b, 1.0)
                  : (
  #ifdef GE_STANDARD_WHITE_MAP_SPECIALIZATION
                      GE_STANDARD_WHITE_METAL_ROUGH != 0u ? vec4(1.0) :
  #endif
                      GE_StandardSampleHex(metallicRoughnessMap, sIn.uv0, sIn.textureST[2], sIn.textureST2[2]));
  #ifdef GE_STANDARD_UV1_CROSSFADE
    vec4 vmMr1 = vmResolved1
                     ? vec4(1.0, vmSample1.Orm.g, vmSample1.Orm.b, 1.0)
                     : GE_StandardSampleHex(metallicRoughnessMap, sIn.uv1, sIn.textureST[2], sIn.textureST2[2]);
    mr = mix(mr, vmMr1, uv1Weight);
  #endif
#else
    vec4 mr =
  #ifdef GE_STANDARD_WHITE_MAP_SPECIALIZATION
        GE_STANDARD_WHITE_METAL_ROUGH != 0u ? vec4(1.0) :
  #endif
        GE_StandardSampleHex(metallicRoughnessMap, sIn.uv0, sIn.textureST[2], sIn.textureST2[2]);
  #ifdef GE_STANDARD_UV1_CROSSFADE
    mr = mix(mr, GE_StandardSampleHex(metallicRoughnessMap, sIn.uv1, sIn.textureST[2], sIn.textureST2[2]), uv1Weight);
  #endif
#endif
#endif
    o.roughness = mr.g * Mat.uParams0.y;
    o.metallic = mr.b * Mat.uParams0.x;

#ifdef GE_DETAIL_ENABLED
    // Secondary detail UV: the primary surface UV (displaced when relief marches) scaled
    // by the material's detail setting, then composed with each detail map's own
    // affine transform. The four maps share the secondary UV and each strength is clamped to
    // [0, 1]. Unbound defaults are neutral: white albedo/roughness/cavity and flat normal.
  #ifdef GE_PARALLAX_MARCH
    vec2 detailBaseUv = reliefUv0;
  #else
    vec2 detailBaseUv = sIn.uv0;
  #endif
    vec2 detailUv = detailBaseUv * clamp(Mat.uParams9.w, 0.01, 64.0);
    float detailAlbedoStrength = clamp(Mat.uParams11.z, 0.0, 1.0);
    float detailNormalStrength = clamp(Mat.uParams11.w, 0.0, 1.0);
    float detailRoughnessStrength = clamp(Mat.uParams14.w, 0.0, 1.0);
    float detailCavityStrength = clamp(Mat.uParams16.w, 0.0, 1.0);
    vec4 detailAlbedoTex = texture(
        detailAlbedoMap, GE_TransformUV(detailUv, sIn.textureST[8], sIn.textureST2[8]));
    o.baseColor *= mix(vec3(1.0), detailAlbedoTex.rgb, detailAlbedoStrength);
    float detailRoughnessValue = texture(
        detailRoughnessMap, GE_TransformUV(detailUv, sIn.textureST[10], sIn.textureST2[10])).r;
    o.roughness = clamp(o.roughness * mix(1.0, detailRoughnessValue, detailRoughnessStrength), 0.0, 1.0);
    float detailCavityValue = texture(
        detailCavityMap, GE_TransformUV(detailUv, sIn.textureST[11], sIn.textureST2[11])).r;
#endif

#ifdef GE_RUNTIME_VIRTUAL_TEXTURE_ENABLED
    // Project the world position through the published runtime virtual texture bounds.
    // Derivatives are taken in uniform control flow so quads crossing the volume edge stay valid.
    vec2 runtimeVirtualTextureUv = vec2(0.0);
    const bool runtimeVirtualTextureInside =
        GE_RuntimeVirtualTextureWorldToUV(sIn.positionWS, runtimeVirtualTextureUv);
    const vec2 runtimeVirtualTextureDx = dFdx(runtimeVirtualTextureUv);
    const vec2 runtimeVirtualTextureDy = dFdy(runtimeVirtualTextureUv);
    if (runtimeVirtualTextureInside)
    {
        const GE_RuntimeVirtualTextureSample runtimeVirtualTextureSample = GE_RuntimeVirtualTextureSampleGrad(
            ge_runtimeVirtualTextureCacheTex, ge_linearClampSampler,
            runtimeVirtualTextureUv, runtimeVirtualTextureDx, runtimeVirtualTextureDy, 0.0);
        if (runtimeVirtualTextureSample.Valid)
        {
            const float runtimeVirtualTextureBlend = clamp(Mat.uParams16.z, 0.0, 1.0);
            o.baseColor = mix(o.baseColor, runtimeVirtualTextureSample.Color.rgb, runtimeVirtualTextureBlend);
        }
    }
#endif

    // OpenPBR base specular control: F0 from IOR, tinted + weighted (always-on;
    // neutral defaults white/1/1.5 reproduce the legacy fixed 0.04 dielectric).
    o.specularColor    = Mat.uParams13.rgb;
    o.specularWeight   = Mat.uParams13.w;
    o.microshadowStrength = Mat.uParams17.w;
    o.specularIor      = Mat.uParams14.x;
    o.diffuseRoughness = Mat.uParams14.z; // OpenPBR diffuse roughness (Oren-Nayar; 0 = Lambert)

    // Ambient occlusion (slot 4, R channel) + emissive (slot 3, RGB). Both 1x1 defaults are
    // white: AO -> 1.0 (no occlusion) and emissive -> the colour alone, so a material without
    // these maps is driven by its parameters; the adapter consumes o.ao (ambient) and adds
    // o.emissive.
#ifdef GE_PARALLAX_MARCH
  #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    o.ao = vmResolved
               ? vmSample.Orm.r
               : GE_StandardSampleAt(aoMap, sIn.textureST[4], sIn.textureST2[4], reliefUv0, sIn.uvFootprint).r;
  #else
    o.ao = GE_StandardSampleAt(aoMap, sIn.textureST[4], sIn.textureST2[4], reliefUv0, sIn.uvFootprint).r;
  #endif
  #ifdef GE_PARALLAX_SILHOUETTE
    if (triplanar.blend > 0.001)
    {
        float triAo = GE_StandardSampleTriplanar(aoMap, sIn.textureST[4], sIn.textureST2[4],
                                                 triHitPosRel, sIn.positionFootprintX, sIn.positionFootprintY,
                                                 relief.uvPerMetre, triplanar.axisWeights).r;
        o.ao = mix(o.ao, triAo, triplanar.blend);
    }
  #endif
    vec3 emissiveTex =
        GE_StandardSampleAt(emissiveMap, sIn.textureST[3], sIn.textureST2[3], reliefUv0, sIn.uvFootprint).rgb;
#else
    vec3 emissiveTex;
  #ifdef GE_STANDARD_WHITE_MAP_SPECIALIZATION
    if (GE_STANDARD_WHITE_MAPS != 0u)
    {
        o.ao = 1.0;
        emissiveTex = vec3(1.0);
    }
    else
  #endif
    {
#ifdef GE_VIRTUAL_MATERIAL_TEXTURES
        o.ao = vmResolved
                   ? vmSample.Orm.r
                   : GE_StandardSampleHex(aoMap, sIn.uv0, sIn.textureST[4], sIn.textureST2[4]).r;
  #ifdef GE_STANDARD_UV1_CROSSFADE
        float vmAo1 = vmResolved1
                          ? vmSample1.Orm.r
                          : GE_StandardSampleHex(aoMap, sIn.uv1, sIn.textureST[4], sIn.textureST2[4]).r;
        o.ao = mix(o.ao, vmAo1, uv1Weight);
  #endif
#else
        o.ao = GE_StandardSampleHex(aoMap, sIn.uv0, sIn.textureST[4], sIn.textureST2[4]).r;
  #ifdef GE_STANDARD_UV1_CROSSFADE
        o.ao = mix(o.ao, GE_StandardSampleHex(aoMap, sIn.uv1, sIn.textureST[4], sIn.textureST2[4]).r, uv1Weight);
  #endif
#endif
        emissiveTex = GE_StandardSampleHex(emissiveMap, sIn.uv0, sIn.textureST[3], sIn.textureST2[3]).rgb;
    }
#endif
    // Emission authored in nits: texture x colour x luminance, scaled into scene-linear by the
    // reference-white anchor (OpenPBR emission_color x emission_luminance; an unbound texture
    // samples white). Luminance 0, the default, emits nothing. Stays inside the tonemap, so SDR
    // clamps bright emitters and HDR headroom lifts them.
    o.emissive = emissiveTex * Mat.uParams18.rgb * (Mat.uParams18.w * (1.0 / GE_EMISSION_PAPERWHITE_NITS));

#ifdef GE_DETAIL_ENABLED
    o.ao = clamp(o.ao * mix(1.0, detailCavityValue, detailCavityStrength), 0.0, 1.0);
#endif

    // Normal mapping (Z reconstructed — see GE_DecodeTangentNormal)
#ifdef HAS_TANGENT
  #ifdef GE_PARALLAX_MARCH
    #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec3 tn = vmResolved
                  ? GE_DecodeTangentNormal(vmSample.Normal)
                  : GE_DecodeTangentNormal(
                        GE_StandardSampleAt(normalMap, sIn.textureST[1], sIn.textureST2[1], reliefUv0,
                                            sIn.uvFootprint));
    #else
    vec3 tn = GE_DecodeTangentNormal(
        GE_StandardSampleAt(normalMap, sIn.textureST[1], sIn.textureST2[1], reliefUv0, sIn.uvFootprint));
    #endif
    #ifdef GE_PARALLAX_SILHOUETTE
    if (triplanar.blend > 0.001)
    {
        vec3 triTn = GE_DecodeTangentNormal(
            GE_StandardSampleTriplanar(normalMap, sIn.textureST[1], sIn.textureST2[1],
                                       triHitPosRel, sIn.positionFootprintX, sIn.positionFootprintY,
                                       relief.uvPerMetre, triplanar.axisWeights));
        tn = normalize(mix(tn, triTn, triplanar.blend));
    }
    #endif
  #else
    #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec3 tn = vmResolved
                  ? GE_DecodeTangentNormal(vmSample.Normal)
                  : GE_StandardSampleHexNormal(normalMap, sIn.uv0, sIn.textureST[1], sIn.textureST2[1]);
    #else
    vec3 tn = GE_StandardSampleHexNormal(normalMap, sIn.uv0, sIn.textureST[1], sIn.textureST2[1]);
    #endif
  #endif
  #ifdef GE_DETAIL_ENABLED
    {
        vec3 detailN = GE_DecodeTangentNormal(texture(
            detailNormalMap, GE_TransformUV(detailUv, sIn.textureST[9], sIn.textureST2[9])));
        tn = normalize(vec3(tn.xy + detailN.xy * detailNormalStrength, tn.z));
    }
  #endif
    o.normalWS = normalize(sIn.TBN * tn);
  #ifdef GE_STANDARD_UV1_CROSSFADE
    #ifdef GE_VIRTUAL_MATERIAL_TEXTURES
    vec3 uv1Tn = vmResolved1
                     ? GE_DecodeTangentNormal(vmSample1.Normal)
                     : GE_StandardSampleHexNormal(normalMap, sIn.uv1, sIn.textureST[1], sIn.textureST2[1]);
    vec3 uv1Normal = GE_StandardUV1NormalWS(sIn, uv1Tn);
    #else
    vec3 uv1Normal = GE_StandardUV1NormalWS(
        sIn, GE_StandardSampleHexNormal(normalMap, sIn.uv1, sIn.textureST[1], sIn.textureST2[1]));
    #endif
    o.normalWS = normalize(mix(o.normalWS, uv1Normal, uv1Weight));
  #endif
#else
    o.normalWS = normalize(sIn.normalWS);
#endif
#if defined(GE_PARALLAX_MARCH) && defined(GE_PARALLAX_SILHOUETTE)
    if (relief.hasSlopeNormal)
        o.normalWS = GE_ParallaxOrientNormal(relief.slopeNormalWS, normalize(sIn.normalWS), o.normalWS);
    o.normalWS = normalize(GE_ParallaxRotateVector(o.normalWS, relief.rotAxisN, relief.rotAxisT, relief.rotAngle));
#endif

    // Clear-coat normal mapping (slot 5): shade the coat lobe about its own normal so the
    // coat can carry microstructure (orange-peel, brushed lacquer) the base does not. Reuses
    // the base normal without a tangent frame (or the keyword), so the swap is a no-op there.
#if defined(GE_COAT_NORMAL_ENABLED) && !defined(GE_GLTF_PHYSICAL_TEXTURES)
  #ifdef HAS_TANGENT
    #ifdef GE_PARALLAX_MARCH
    vec3 ctn = GE_DecodeTangentNormal(
        GE_StandardSampleAt(coatNormalMap, sIn.textureST[5], sIn.textureST2[5], reliefUv0, sIn.uvFootprint));
    #else
    vec3 ctn = GE_StandardSampleHexNormal(coatNormalMap, sIn.uv0, sIn.textureST[5], sIn.textureST2[5]);
    #endif
    o.coatNormalWS = normalize(sIn.TBN * ctn);
  #else
    o.coatNormalWS = o.normalWS;
  #endif
#else
    o.coatNormalWS = o.normalWS;
#endif
#if defined(GE_PARALLAX_MARCH) && defined(GE_PARALLAX_SILHOUETTE) && defined(GE_COAT_NORMAL_ENABLED) && !defined(GE_GLTF_PHYSICAL_TEXTURES) && defined(HAS_TANGENT)
    o.coatNormalWS = normalize(GE_ParallaxRotateVector(o.coatNormalWS, relief.rotAxisN, relief.rotAxisT, relief.rotAngle));
#endif

#ifdef GE_CLEARCOAT_ENABLED
    o.clearCoat = Mat.uParams9.x;
    o.clearCoatRoughness = Mat.uParams9.y; // GE_MIN_GGX_ALPHA floors the lobe; the full 0..1 slider is live
    o.clearCoatIor = Mat.uParams14.y;      // OpenPBR coat IOR; neutral 1.5 -> F0 0.04
    o.coatDarkening = Mat.uParams9.z;      // wet-look darkening weight (0 = inert)
    o.coatColor = Mat.uParams19.rgb;       // OpenPBR coat medium tint (white = colourless)
#endif

#ifdef GE_SHEEN_ENABLED
    o.sheenColor     = Mat.uParams10.rgb;
    o.sheenRoughness = Mat.uParams10.w; // floored in the BRDF (GE_MIN_SHEEN_ROUGHNESS)
#endif

#ifdef GE_ANISOTROPY_ENABLED
    o.anisotropy = Mat.uParams11.x; // signed [-1..1]; 0 = isotropic
    o.anisotropyRotation = Mat.uParams11.y; // radians; revolves the tangent frame in-plane (0 = aligned with the geometric tangent)
    #ifdef HAS_TANGENT
    o.tangentWS   = sIn.TBN[0]; // T (normalized in the adapter)
    o.bitangentWS = sIn.TBN[1]; // B = cross(N,T)*handedness, sign folded in by the adapter
      #if defined(GE_PARALLAX_MARCH) && defined(GE_PARALLAX_SILHOUETTE)
    o.tangentWS = normalize(GE_ParallaxRotateVector(o.tangentWS, relief.rotAxisN, relief.rotAxisT, relief.rotAngle));
    o.bitangentWS = normalize(GE_ParallaxRotateVector(o.bitangentWS, relief.rotAxisN, relief.rotAxisT, relief.rotAngle));
      #endif
    #endif
#endif

#ifdef GE_SUBSURFACE_ENABLED
    o.subsurfaceColor = Mat.uParams12.rgb;
    o.thickness       = Mat.uParams12.w;
#endif

#ifdef GE_TRANSMISSION_ENABLED
    o.transmissionColor  = Mat.uParams15.rgb;
    o.transmissionWeight = Mat.uParams15.w;
    o.refractionDistance = Mat.uParams16.x; // world-unit path length for the thick (two-surface) lens
    o.attenuationColor    = Mat.uParams21.rgb; // Beer–Lambert volume colour (thick path only)
    o.attenuationDistance = Mat.uParams21.w;   // reference distance in world units (0 = inert)
#endif

#ifdef GE_IRIDESCENCE_ENABLED
    o.thinFilmThickness = Mat.uParams17.x; // nm
    o.thinFilmIor       = Mat.uParams17.y;
    o.thinFilmWeight    = Mat.uParams17.z;
#endif

#ifdef GE_FUZZ_ENABLED
    o.fuzzColor     = Mat.uParams20.rgb;
    o.fuzzRoughness = Mat.uParams20.w; // floored in the BRDF (GE_MIN_SHEEN_ROUGHNESS)
#endif

    return o;
#endif
}
