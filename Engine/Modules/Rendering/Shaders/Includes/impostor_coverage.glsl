// Shared by the card surface and its selection mask inside the fragment function.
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
