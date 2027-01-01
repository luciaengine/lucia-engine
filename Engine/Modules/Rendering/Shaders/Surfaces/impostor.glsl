// Surface shader: an impostor card that samples its baked atlas (Engine/Rendering/Impostors).
// albedoMap holds base color and opacity, normalMap the object normal * 0.5 + 0.5 and the depth
// along the frame axis, and metallicRoughnessMap (when impostorHasSurface > 0.5) holds roughness,
// metallic, AO, and transmission/subsurface share premultiplied by coverage.
// custom0.xy holds the octahedral code of the view direction. World-space normals and primary
// light directions use the full 3D card frame from impostor_depth.glsl (vCardAxisX/Y/Z).
//
// @property vec4 impostorAtlas "Impostor Atlas" default=8,0,0,0 group=Impostor
// impostorAtlas.y selects the layout: -1 packed hemisphere, 0 hemisphere, 1 sphere.
// impostorAtlas.z enables the debug tint. impostorAtlas.w is the highest ready mip.
// @property float impostorSilhouetteFrameSize default=0 hidden
// @property float impostorNormalCoherenceWeight "Normal Coherence Weight" default=1 group=Impostor
// @property float impostorHasSurface default=0 hidden
//
// The card shades its crown's own shadow toward the primary light:
// @primaryLightOcclusion

#include "Includes/impostor_frame.glsl"
#include "Includes/impostor_depth.glsl"
#include "Includes/mask_coverage.glsl"
#ifdef GE_MATERIAL_TEXTURE_DEFINED
#include "Includes/interleaved_gradient_noise.glsl"
#endif

// Front-plane impostor cards guarantee every baked hit lies at or behind the card plane in
// reverse-Z (depth <= gl_FragCoord.z), allowing conservative hardware Early-Z/HiZ culling.
#if defined(GE_STAGE_FRAGMENT) && !defined(GE_COMPAT_PROFILE) && !defined(GE_WGSL_COOK) \
    && !defined(GE_IMPOSTOR_BAKE) && !defined(GE_SURFACE_CAPTURE) && !defined(GE_PARALLAX_RELIEF_DEPTH)
#define GE_IMPOSTOR_DEPTH_LESS 1
layout(depth_less) out float gl_FragDepth;
#endif

vec2 GE_ImpostorClampTile(vec2 uv, vec4 rect, float gridSize, vec2 inset)
{
    vec2 tile = clamp(uv * gridSize - rect.xy, inset, rect.zw - inset);
    return (rect.xy + tile) / gridSize;
}

// Project the card's position gradients onto this atlas frame. The frame choice can
// vary across a quad, so only take screen derivatives before selecting frames.
void GE_ImpostorFrameGradients(vec4 rect, vec3 direction, vec3 offsetDx, vec3 offsetDy, float gridSize,
                               out vec2 gradX, out vec2 gradY)
{
    vec3 right;
    vec3 up;
    GE_ImpostorFrameAxes(direction, right, up);
    vec2 scale = (0.5 * rect.zw) / gridSize;
    gradX = vec2(dot(offsetDx, right), -dot(offsetDx, up)) * scale;
    gradY = vec2(dot(offsetDy, right), -dot(offsetDy, up)) * scale;
}

// How much of the primary light reaches object-space point `surface` through the object itself. The
// frames around the light direction see the object from the light: where their stored surface lies
// in front of the point, toward the light, the crown shadows it. lightWS: unit, surface to light,
// world space, zero without a light. (c, s): the cosine and sine of the object's yaw. The lookups
// read mip 0 inside each tile: a reprojected UV has no screen derivatives to pick a mip from.
float GE_ImpostorCrownLight(vec3 surface, vec3 lightWS, vec4 impostorAtlas, vec2 halfTexel, float mip)
{
    if (dot(lightWS, lightWS) <= 0.0)
        return 1.0;
    vec3 lightObject = GE_ImpostorWorldToObjectDirection(lightWS);
    vec2 code = impostorAtlas.y < 0.5 ? GE_HemiOctEncode(lightObject) : GE_OctEncode(lightObject);
    vec2 frames[3];
    vec3 weights;
    GE_ImpostorBlendFrames(code, impostorAtlas, frames, weights);
    const float kShadowDepth = 0.02;  // Window depth: 0.04 sphere radii.
    const float kShadowFade = 0.05;
    float gridSize = max(impostorAtlas.x, 1.0);
    if (mip >= 0.25)
    {
        int dom = (weights.x >= weights.y && weights.x >= weights.z) ? 0 : (weights.y >= weights.z ? 1 : 2);
        vec2 chosen = dom == 0 ? frames[0] : (dom == 1 ? frames[1] : frames[2]);
        vec4 rect = GE_ImpostorFrameRect(chosen, impostorAtlas);
        vec3 direction = GE_ImpostorFrameDirection(chosen, impostorAtlas);
        vec2 uv = GE_ImpostorFrameUv(rect, direction, surface, gridSize);
        uv = GE_ImpostorClampTile(uv, rect, gridSize, halfTexel);
        vec4 sampleColor = textureLod(albedoMap, uv, 0.0);
        float storedNormalDepth = textureLod(normalMap, uv, 0.0).w;
        float storedDepth = storedNormalDepth / max(sampleColor.a, 0.0001);
        float expectedDepth = dot(surface, direction) * 0.5 + 0.5;
        float shadowed = smoothstep(kShadowDepth, kShadowDepth + kShadowFade, storedDepth - expectedDepth) *
                         smoothstep(0.25, 0.75, sampleColor.a);
        return 1.0 - shadowed;
    }
    float light = 0.0;
    float weightSum = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        if (weights[i] < 0.15)
            continue;
        vec4 rect = GE_ImpostorFrameRect(frames[i], impostorAtlas);
        vec3 direction = GE_ImpostorFrameDirection(frames[i], impostorAtlas);
        vec2 uv = GE_ImpostorFrameUv(rect, direction, surface, gridSize);
        bool filtered = impostorAtlas.w > 0.0 || rect.z < 1.0;
        if (filtered)
            uv = GE_ImpostorClampTile(uv, rect, gridSize, halfTexel);
#if defined(GE_COMPAT_PROFILE)
        vec4 sampleColor = textureLod(albedoMap, uv, 0.0);
        float storedNormalDepth = textureLod(normalMap, uv, 0.0).w;
#else
        vec4 sampleColor = filtered ? textureLod(albedoMap, uv, 0.0) : texture(albedoMap, uv);
        float storedNormalDepth = filtered ? textureLod(normalMap, uv, 0.0).w : texture(normalMap, uv).w;
#endif
        float storedDepth = storedNormalDepth / max(sampleColor.a, 0.0001);
        float expectedDepth = dot(surface, direction) * 0.5 + 0.5;
        float shadowed = smoothstep(kShadowDepth, kShadowDepth + kShadowFade, storedDepth - expectedDepth) *
                         smoothstep(0.25, 0.75, sampleColor.a);
        light += weights[i] * (1.0 - shadowed);
        weightSum += weights[i];
    }
    return weightSum > 0.0 ? light / weightSum : 1.0;
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

    // The card point, from the sphere center in sphere radii, in object space.
    vec3 viewDir = GE_ImpostorDecode(sIn.custom0.xy, Props.impostorAtlas);
    vec3 right;
    vec3 up;
    GE_ImpostorFrameAxes(viewDir, right, up);
    vec2 corner = vec2(sIn.uv0.x * 2.0 - 1.0, 1.0 - sIn.uv0.y * 2.0);
    vec3 offset = right * corner.x + up * corner.y;

    vec2 frames[3];
    vec3 weights;
    GE_ImpostorBlendFrames(sIn.custom0.xy, Props.impostorAtlas, frames, weights);

    bool filtered = Props.impostorAtlas.w > 0.0;
    bool silhouette = Props.impostorSilhouetteFrameSize > 0.0;
    float gridSize = max(Props.impostorAtlas.x, 1.0);
    vec2 uvDx = dFdx(sIn.uv0);
    vec2 uvDy = dFdy(sIn.uv0);
    vec3 offsetDx = dFdx(offset);
    vec3 offsetDy = dFdy(offset);
    float mip = 0.0;
    vec2 halfTexel = vec2(0.0);
    if (filtered)
    {
        vec2 tileTexels = vec2(textureSize(albedoMap, 0)) / gridSize;
        vec2 dx = uvDx * tileTexels;
        vec2 dy = uvDy * tileTexels;
        float footprint = max(dot(dx, dx), dot(dy, dy));
        mip = min(Props.impostorAtlas.w, 0.5 * log2(max(1.0, footprint)));
        halfTexel = 0.5 / tileTexels;
    }
    else if (silhouette)
        halfTexel = vec2(0.5 / Props.impostorSilhouetteFrameSize);
    else if (Props.impostorAtlas.y < 0.0)
    {
        // The packed layout is used only for atlases with 128-pixel tiles.
        halfTexel = vec2(0.5 / 128.0);
    }
    // Clamp both trilinear samples inside each view. The packed rectangles are aligned
    // to 32 pixels, so their boundaries also hold through the final baked mip.
    vec2 shadingInset = halfTexel * exp2(ceil(mip));

    // Under jittered TAA, pick one deterministic frame per pixel (shared by prepass and color)
    // using analytic derivatives so sampling stays valid across 2x2 quads while cutting fetches 3x.
    bool taaSingleFrame = false;
    int singleSlot = 0;
#if defined(GE_MATERIAL_TEXTURE_DEFINED) && !defined(GE_COMPAT_PROFILE) && !defined(GE_DIRECTIONAL_CASCADE)
    if (any(notEqual(ge_taaJitter, vec4(0.0))) || ge_mipBiasParams.y != 0.0)
    {
        float framePick = GE_CoverageThreshold(floor(gl_FragCoord.xy) + vec2(37.5, 17.5), ge_mipBiasParams.y);
        singleSlot = framePick < weights.x ? 0 : (framePick < weights.x + weights.y ? 1 : 2);
        taaSingleFrame = true;
    }
#endif

    // Under jittered TAA, pick one deterministic frame per pixel (shared by prepass and color).
    // For distant filtered cards (mip >= 1.0, <= 64 px), deterministically pick the dominant frame.
    bool useSingleFrame = taaSingleFrame;
    if (!useSingleFrame && filtered && mip >= 1.0)
    {
        singleSlot = (weights.x >= weights.y && weights.x >= weights.z) ? 0 : (weights.y >= weights.z ? 1 : 2);
        useSingleFrame = true;
    }

    // Atlas texels outside the tree hold 0 in every channel, so a filtered sample at a leaf edge is
    // already premultiplied by its coverage. Divide by the summed coverage; never multiply by it.
    // Coverage comes from the frames at the card point. Every pass reads the same coverage, so the
    // depth prepass and the colour pass keep the same pixels, including the filtered leaf edges.
    vec4 frameRect[3];
    vec3 frameDirection[3];
    vec2 cardUv[3];
    vec2 cardDx[3];
    vec2 cardDy[3];
    vec4 frameColor[3];
    vec4 frameNormalDepth[3];
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE)
    float cardDepth[3];
#endif
    vec4 cardColor = vec4(0.0);
    float coverageWeightSum = 0.0;
    vec4 singleFrameRect = vec4(0.0);
    vec3 singleFrameDir = vec3(0.0, 1.0, 0.0);
    vec2 singleCardUv = vec2(0.0);
    vec2 singleGradX = vec2(0.0);
    vec2 singleGradY = vec2(0.0);
    vec4 singleCardColor = vec4(0.0);
    vec4 singleNormalDepth = vec4(0.0);
    float singleCardDepth = 0.0;
    if (useSingleFrame)
    {
        vec2 chosenFrame = singleSlot == 0 ? frames[0] : (singleSlot == 1 ? frames[1] : frames[2]);
        singleFrameRect = GE_ImpostorFrameRect(chosenFrame, Props.impostorAtlas);
        singleFrameDir = GE_ImpostorFrameDirection(chosenFrame, Props.impostorAtlas);
        GE_ImpostorFrameGradients(singleFrameRect, singleFrameDir, offsetDx, offsetDy, gridSize,
                                  singleGradX, singleGradY);
        singleCardUv = GE_ImpostorFrameUv(singleFrameRect, singleFrameDir, offset, gridSize);
        bool explicitLod = filtered || singleFrameRect.z < 1.0;
        vec2 clampedUv = GE_ImpostorClampTile(singleCardUv, singleFrameRect, gridSize, shadingInset);
        singleCardUv = (explicitLod || silhouette) ? clampedUv : singleCardUv;
        singleCardColor = explicitLod
            ? textureLod(albedoMap, singleCardUv, mip)
            : textureGrad(albedoMap, singleCardUv, singleGradX, singleGradY);
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE)
        if (!filtered)
            singleCardDepth = explicitLod
                ? textureLod(normalMap, singleCardUv, mip).w
                : textureGrad(normalMap, singleCardUv, singleGradX, singleGradY).w;
#endif
        cardColor = singleCardColor;
    }
    else
    {
        for (int i = 0; i < 3; ++i)
        {
            frameRect[i] = vec4(0.0);
            frameDirection[i] = vec3(0.0, 1.0, 0.0);
            cardUv[i] = vec2(0.0);
            cardDx[i] = vec2(0.0);
            cardDy[i] = vec2(0.0);
            frameColor[i] = vec4(0.0);
            frameNormalDepth[i] = vec4(0.0);
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE)
            cardDepth[i] = 0.0;
#endif
            if (weights[i] < 0.08)
                continue;
            frameRect[i] = GE_ImpostorFrameRect(frames[i], Props.impostorAtlas);
            frameDirection[i] = GE_ImpostorFrameDirection(frames[i], Props.impostorAtlas);
            cardUv[i] = GE_ImpostorFrameUv(frameRect[i], frameDirection[i], offset, gridSize);
            bool explicitLod = filtered || frameRect[i].z < 1.0;
            vec2 clampedUv = GE_ImpostorClampTile(cardUv[i], frameRect[i], gridSize, shadingInset);
            cardUv[i] = (explicitLod || silhouette) ? clampedUv : cardUv[i];
#if defined(GE_COMPAT_PROFILE)
            GE_ImpostorFrameGradients(frameRect[i], frameDirection[i], offsetDx, offsetDy, gridSize,
                                      cardDx[i], cardDy[i]);
            frameColor[i] = explicitLod
                ? textureLod(albedoMap, cardUv[i], mip)
                : textureGrad(albedoMap, cardUv[i], cardDx[i], cardDy[i]);
#else
            cardDx[i] = dFdx(cardUv[i]);
            cardDy[i] = dFdy(cardUv[i]);
            frameColor[i] = explicitLod ? textureLod(albedoMap, cardUv[i], mip) : texture(albedoMap, cardUv[i]);
#endif
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE)
            // Base-level cards need implicit derivatives. Issue both reads together before the cutout.
            if (!filtered)
                cardDepth[i] = explicitLod ? textureLod(normalMap, cardUv[i], mip).w : texture(normalMap, cardUv[i]).w;
#endif
            cardColor += frameColor[i] * weights[i];
            coverageWeightSum += weights[i];
        }
        if (coverageWeightSum > 0.0)
            cardColor /= coverageWeightSum;
    }
    o.opacity = cardColor.a;
    if (mip > 0.5)
    {
        float cutout = step(clamp(Props.alphaCutoff, 0.0, 1.0), cardColor.a);
        float coverage = mix(cutout, cardColor.a, smoothstep(0.5, 2.0, mip));
        o.opacity = coverage > GE_MaskCoverageScreenThreshold(gl_FragCoord.xy) ? 1.0 : 0.0;
    }
#if defined(GE_FORWARD_EARLY_ALPHA_TEST) && !defined(GE_USER_CUSTOM_LIGHTING)
    // Early reject transparent pixels on filtered cards (explicit LOD needs no helper lanes).
    if (filtered && o.opacity < clamp(Props.alphaCutoff, 0.0, 1.0)
    #ifdef HAS_SHADOWS
        && GE_ShadowDebugMode() == 0
    #endif
        )
    {
        gl_FragDepth = gl_FragCoord.z;
#if defined(GE_READS_PREPASS_RECEIVER_MASK)
        ge_prepassReceiverDepth = gl_FragDepth;
#endif
        return o;
    }
#endif
#if defined(GE_FRAGMENT_DEMOTE) && defined(GE_FORWARD_EARLY_ALPHA_TEST) && !defined(GE_USER_CUSTOM_LIGHTING)
    // A base-mip card uses implicit anisotropic samples below. Demoted fragments continue as
    // helpers for their neighbors; returning here would invalidate their texture derivatives.
    if (!filtered && o.opacity < clamp(Props.alphaCutoff, 0.0, 1.0)
    #ifdef HAS_SHADOWS
        && GE_ShadowDebugMode() == 0
    #endif
        )
        discard;
#endif
#if defined(ALPHA_TEST) && (defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS))
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE)
    if (o.opacity < clamp(Props.alphaCutoff, 0.0, 1.0))
#else
    if (filtered && o.opacity < clamp(Props.alphaCutoff, 0.0, 1.0))
#endif
        discard;
#endif

    // The surface point (in sphere radii from the center, object space): each frame's depth under
    // the card point, blended by the frame weights, so the point moves smoothly when the view
    // crosses from one frame to the next. The frames then sample that point, so their texels line
    // up instead of each showing the card plane. The bake camera is orthographic and reverse-Z, with
    // near 1 radius in front of the center and far 1 radius behind it, so window depth d is at
    // 2d - 1 radii along the frame direction. A texel with no surface keeps the card point.
    vec3 surface = vec3(0.0);
    if (useSingleFrame)
    {
#if defined(GE_DEPTH_ONLY_FRAGMENT) && !defined(GE_COMPAT_PROFILE)
        float storedDepth = filtered ? textureLod(normalMap, singleCardUv, mip).w : singleCardDepth;
#else
        singleNormalDepth = (filtered || singleFrameRect.z < 1.0)
            ? textureLod(normalMap, singleCardUv, mip)
            : textureGrad(normalMap, singleCardUv, singleGradX, singleGradY);
        float storedDepth = singleNormalDepth.w;
#endif
        float coverage = singleCardColor.a;
        float depth = storedDepth / max(coverage, 0.0001);
        vec3 framePoint = offset - singleFrameDir * dot(offset, singleFrameDir) + singleFrameDir * (2.0 * depth - 1.0);
        surface = mix(offset, framePoint, smoothstep(0.25, 0.75, coverage));
    }
    else
    {
        for (int i = 0; i < 3; ++i)
        {
            if (weights[i] < 0.08)
                continue;
#if defined(GE_COMPAT_PROFILE)
            frameNormalDepth[i] = (filtered || frameRect[i].z < 1.0)
                ? textureLod(normalMap, cardUv[i], mip)
                : textureGrad(normalMap, cardUv[i], cardDx[i], cardDy[i]);
            float storedDepth = frameNormalDepth[i].w;
#elif defined(GE_DEPTH_ONLY_FRAGMENT)
            float storedDepth = filtered ? textureLod(normalMap, cardUv[i], mip).w : cardDepth[i];
#else
            frameNormalDepth[i] = filtered || frameRect[i].z < 1.0
                ? textureLod(normalMap, cardUv[i], mip) : texture(normalMap, cardUv[i]);
            float storedDepth = frameNormalDepth[i].w;
#endif
            float coverage = frameColor[i].a;
            vec3 direction = frameDirection[i];
            float depth = storedDepth / max(coverage, 0.0001);
            vec3 framePoint = offset - direction * dot(offset, direction) + direction * (2.0 * depth - 1.0);
            surface += mix(offset, framePoint, smoothstep(0.25, 0.75, coverage)) * weights[i];
        }
        if (coverageWeightSum > 0.0)
            surface /= coverageWeightSum;
    }

    vec2 frontParams = GE_ImpostorFrontPlaneParams();
    float impostorDepth = GE_ImpostorAttachmentDepth(
        sIn.positionRelWS, surface - (offset * frontParams.y + viewDir * frontParams.x));
#ifdef GE_IMPOSTOR_DEPTH_LESS
    gl_FragDepth = min(impostorDepth, gl_FragCoord.z);
#else
    gl_FragDepth = impostorDepth;
#endif
#if defined(GE_READS_PREPASS_RECEIVER_MASK)
    ge_prepassReceiverDepth = gl_FragDepth;
#endif
#if defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS)
    return o;
#endif

    // A frame that has a surface in front of the surface point sees an occluder there (the leaves
    // above a trunk, seen from a higher frame). Its weight fades out over kOccluderFade, down to
    // kOccludedWeight, so no frame drops out in one step and the weights never sum to 0.
    const float kOccluderDepth = 0.05;  // Window depth: 0.1 sphere radii.
    const float kOccluderFade = 0.05;
    const float kOccludedWeight = 0.02;
    vec4 color = vec4(0.0);
    vec3 objectNormal = vec3(0.0);
    vec4 surfacePbr = vec4(0.0);
    float weightSum = 0.0;
    if (useSingleFrame)
    {
        if (filtered && mip >= 0.4)
        {
            color = singleCardColor;
            objectNormal = singleNormalDepth.xyz * 2.0 - singleCardColor.a;
            weightSum = 1.0;
#ifdef GE_MATERIAL_TEXTURE_DEFINED
            if (Props.impostorHasSurface > 0.5)
                surfacePbr = textureLod(metallicRoughnessMap, singleCardUv, mip);
#endif
        }
        else
        {
            vec2 uv = GE_ImpostorFrameUv(singleFrameRect, singleFrameDir, surface, gridSize);
            bool explicitLod = filtered || singleFrameRect.z < 1.0;
            if (explicitLod || silhouette)
                uv = GE_ImpostorClampTile(uv, singleFrameRect, gridSize, shadingInset);
            vec4 sampleColor = explicitLod
                ? textureLod(albedoMap, uv, mip)
                : textureGrad(albedoMap, uv, singleGradX, singleGradY);
            vec4 sampleNormalDepth = explicitLod
                ? textureLod(normalMap, uv, mip)
                : textureGrad(normalMap, uv, singleGradX, singleGradY);
            color = sampleColor;
            objectNormal = sampleNormalDepth.xyz * 2.0 - sampleColor.a;
            weightSum = 1.0;
#ifdef GE_MATERIAL_TEXTURE_DEFINED
            if (Props.impostorHasSurface > 0.5)
            {
                surfacePbr = explicitLod
                    ? textureLod(metallicRoughnessMap, uv, mip)
                    : textureGrad(metallicRoughnessMap, uv, singleGradX, singleGradY);
            }
#endif
        }
    }
    else if (filtered && mip >= 0.4)
    {
        // Reuse the coverage/depth samples directly at mip >= 0.4 instead of re-fetching.
        for (int i = 0; i < 3; ++i)
        {
            if (weights[i] < 0.08)
                continue;
            color += frameColor[i] * weights[i];
            objectNormal += (frameNormalDepth[i].xyz * 2.0 - frameColor[i].a) * weights[i];
            weightSum += weights[i];
        }
#ifdef GE_MATERIAL_TEXTURE_DEFINED
        if (Props.impostorHasSurface > 0.5 && weightSum > 0.0)
        {
            int dom = (weights.x >= weights.y && weights.x >= weights.z) ? 0 : (weights.y >= weights.z ? 1 : 2);
            vec2 domUv = dom == 0 ? cardUv[0] : (dom == 1 ? cardUv[1] : cardUv[2]);
            surfacePbr = textureLod(metallicRoughnessMap, domUv, mip) * weightSum;
        }
#endif
    }
    else
    {
        vec2 domSurfaceUv = cardUv[0];
        vec2 domSurfaceDx = cardDx[0];
        vec2 domSurfaceDy = cardDy[0];
        bool domSurfaceExplicitLod = filtered;
        float domSurfaceWeight = -1.0;
        for (int i = 0; i < 3; ++i)
        {
            if (weights[i] < 0.08)
                continue;
            vec2 uv = GE_ImpostorFrameUv(frameRect[i], frameDirection[i], surface, gridSize);
            bool explicitLod = filtered || frameRect[i].z < 1.0;
            if (explicitLod || silhouette)
                uv = GE_ImpostorClampTile(uv, frameRect[i], gridSize, shadingInset);
#if defined(GE_COMPAT_PROFILE)
            vec4 sampleColor = explicitLod
                ? textureLod(albedoMap, uv, mip)
                : textureGrad(albedoMap, uv, cardDx[i], cardDy[i]);
            vec4 sampleNormalDepth = explicitLod
                ? textureLod(normalMap, uv, mip)
                : textureGrad(normalMap, uv, cardDx[i], cardDy[i]);
#else
            vec4 sampleColor = explicitLod ? textureLod(albedoMap, uv, mip) : texture(albedoMap, uv);
            vec4 sampleNormalDepth = explicitLod ? textureLod(normalMap, uv, mip) : texture(normalMap, uv);
#endif
            float expectedDepth = dot(surface, frameDirection[i]) * 0.5 + 0.5;
            float storedDepth = sampleNormalDepth.w / max(sampleColor.a, 0.0001);
            float occluded = smoothstep(kOccluderDepth, kOccluderDepth + kOccluderFade, storedDepth - expectedDepth) *
                             smoothstep(0.25, 0.75, sampleColor.a) * (1.0 - smoothstep(1.0, 3.0, mip));
            float weight = weights[i] * max(1.0 - occluded, kOccludedWeight);
            color += sampleColor * weight;
            objectNormal += (sampleNormalDepth.xyz * 2.0 - sampleColor.a) * weight;
            if (weight > domSurfaceWeight)
            {
                domSurfaceWeight = weight;
                domSurfaceUv = uv;
                domSurfaceDx = cardDx[i];
                domSurfaceDy = cardDy[i];
                domSurfaceExplicitLod = explicitLod;
            }
            weightSum += weight;
        }
#ifdef GE_MATERIAL_TEXTURE_DEFINED
        if (Props.impostorHasSurface > 0.5 && weightSum > 0.0)
        {
#if defined(GE_COMPAT_PROFILE)
            vec4 sampleSurface = domSurfaceExplicitLod
                ? textureLod(metallicRoughnessMap, domSurfaceUv, mip)
                : textureGrad(metallicRoughnessMap, domSurfaceUv, domSurfaceDx, domSurfaceDy);
#else
            vec4 sampleSurface = domSurfaceExplicitLod
                ? textureLod(metallicRoughnessMap, domSurfaceUv, mip)
                : texture(metallicRoughnessMap, domSurfaceUv);
#endif
            surfacePbr = sampleSurface * weightSum;
        }
#endif
    }
    if (weightSum > 0.0)
    {
        color /= weightSum;
        objectNormal /= weightSum;
    }
    // Where the aligned frames see no surface, the card point's own colour fills in.
    o.baseColor = color.a > 0.05 ? color.rgb / color.a : cardColor.rgb / max(cardColor.a, 0.0001);
    if (Props.impostorAtlas.z > 0.5)
        o.baseColor = mix(o.baseColor, vec3(1.0, 0.15, 0.1), 0.65);

    // The blend of leaf normals is shorter than 1 where the leaves face different ways. A pixel of
    // the mesh averages the sun over those leaves, so the sun on the card scales with this length.
    float normalCoherence = clamp(length(objectNormal) / max(color.a, 0.0001), 0.0, 1.0);
    objectNormal = normalize(objectNormal + vec3(0.0, 1e-4, 0.0));
    o.normalWS = normalize(GE_ImpostorNormalMatrix() * objectNormal);
    o.roughness = 0.9;
    o.metallic = 0.0;
#ifdef GE_MATERIAL_TEXTURE_DEFINED
    if (Props.impostorHasSurface > 0.5 && color.a > 0.05)
    {
        vec4 pbr = (surfacePbr / weightSum) / color.a;
        o.roughness = clamp(pbr.r, 0.04, 1.0);
        o.metallic = clamp(pbr.g, 0.0, 1.0);
        o.ao = clamp(pbr.b, 0.0, 1.0);
#ifdef GE_SUBSURFACE_ENABLED
        o.thickness = clamp(pbr.a, 0.0, 1.0);
        o.subsurfaceColor = o.baseColor;
#endif
    }
#endif
#ifdef GE_PRIMARY_LIGHT_OCCLUSION
  #if defined(GE_FORWARD_EARLY_ALPHA_TEST) && !defined(GE_USER_CUSTOM_LIGHTING)
    // Keep the reprojected normal in every lane: specular AA takes its derivatives in the
    // adapter. Only the mip-ready atlas uses explicit LOD for every crown-light tap.
    // Shadow diagnostics can display fragments that ordinary shading would cut out.
    if (filtered && o.opacity < clamp(Props.alphaCutoff, 0.0, 1.0)
    #ifdef HAS_SHADOWS
        && GE_ShadowDebugMode() == 0
    #endif
        )
        return o;
  #endif
    o.primaryLightOcclusion =
        GE_ImpostorCrownLight(surface, sIn.primaryLightDirectionWS, Props.impostorAtlas, halfTexel, mip) *
        mix(1.0, normalCoherence, Props.impostorNormalCoherenceWeight);
#endif
    return o;
}
