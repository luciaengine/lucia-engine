// Surface shader: Anisotropic Footprint-Conditioned Neural Texture Compression (AF-NTC).
// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).
//
// Texture slots:
//   albedoMap            -> primary neural feature pyramid pyr0 (RGBA8_UNORM, linear)
//   normalMap            -> optional aux neural feature pyramid pyr1 (RGBA8_UNORM, linear)
//   metallicRoughnessMap -> packed MLP weight table (R16G16B16A16_FLOAT, width 256)
//
// @texture albedoMap linear
// @texture normalMap linear
// @texture metallicRoughnessMap linear
//
// @property vec4 afntcUvParams "UV Params" default=1,1,0,0 group=AFNTC
// @property vec4 afntcArch0 "Architecture 0" default=1024,512,4,0 hidden
// @property vec4 afntcArch1 "Architecture 1" default=0,2,0,0 hidden
// @property vec4 afntcDims0 "Dimensions 0" default=0,3,32,0 hidden
// @property vec4 afntcDims1 "Dimensions 1" default=0,0,0,0 hidden
// @property vec4 afntcWeightLayout0 "Weight Layout 0" default=-1,-1,-1,-1 hidden
// @property vec4 afntcWeightLayout1 "Weight Layout 1" default=-1,-1,-1,-1 hidden
// @property vec4 afntcWeightLayout2 "Weight Layout 2" default=-1,-1,-1,-1 hidden
// @property vec4 afntcPyrMeta "Pyramid Meta" default=0,0,0.85,0 hidden
// @property vec4 afntcExtra0 "Extra Params" default=0,0,0,0 hidden
// @property vec4 afntcTapOffsets "Tap Offsets" default=-0.5,0.5,0,0 hidden
// @property vec4 afntcTapWeights "Tap Weights" default=0.5,0.5,0,0 hidden
// @property vec4 afntcAuxTapOffsets "Aux Tap Offsets" default=-0.5,0.5,0,0 hidden
// @property vec4 afntcAuxTapWeights "Aux Tap Weights" default=0.5,0.5,0,0 hidden

#include "Includes/afntc_decode.glsl"

float afntc_tanh_safe(float x)
{
    float e2 = exp2(clamp(2.0 * x * 1.4426950408889634, -30.0, 30.0));
    return (e2 - 1.0) / (e2 + 1.0);
}

vec4 afntc_fetch_weight(int col, int row)
{
#if defined(GE_COMPAT_PROFILE)
    vec2 invSize = vec2(1.0 / 256.0, 1.0 / max(Props.afntcWeightLayout2.w, 1.0));
    return textureLod(metallicRoughnessMap, (vec2(float(col), float(row)) + 0.5) * invSize, 0.0);
#else
    return texelFetch(GE_SLOT_TEX(2), ivec2(col, row), 0);
#endif
}

vec4 afntc_sample_pyr_tex(bool isAux, vec2 uv, float lod)
{
    if (isAux)
        return textureLod(normalMap, uv, lod);
    return textureLod(albedoMap, uv, lod);
}

vec4 afntc_sample_pyr_line(
    bool isAux,
    vec2 uv,
    float minorLod,
    float aspect,
    float theta,
    float baseRes,
    float pyrRes,
    float spanScale,
    int spanMode,
    float lodBiasShift,
    float maxMipLevel,
    int tapCount,
    vec4 tapOffsets,
    vec4 tapWeights,
    int aggMode,
    out vec4 spreadOut
) {
    float lodBias = log2(max(baseRes / max(pyrRes, 1.0), 1e-4));
    float aspEff = afntc_compute_span_factor(aspect, spanMode);
    float span = exp2(minorLod) * aspEff * (spanScale / max(baseRes, 1.0));
    vec2 dir = vec2(cos(theta), sin(theta)) * span;
    float lodPyr = clamp(minorLod - lodBias + lodBiasShift, 0.0, maxMipLevel);

    vec4 s0 = afntc_sample_pyr_tex(isAux, fract(uv + dir * tapOffsets.x), lodPyr) * 2.0 - 1.0;
    vec4 s1 = afntc_sample_pyr_tex(isAux, fract(uv + dir * tapOffsets.y), lodPyr) * 2.0 - 1.0;
    vec4 s2 = afntc_sample_pyr_tex(isAux, fract(uv + dir * tapOffsets.z), lodPyr) * 2.0 - 1.0;
    vec4 s3 = afntc_sample_pyr_tex(isAux, fract(uv + dir * tapOffsets.w), lodPyr) * 2.0 - 1.0;

    float w0 = tapCount >= 1 ? tapWeights.x : 0.0;
    float w1 = tapCount >= 2 ? tapWeights.y : 0.0;
    float w2 = tapCount >= 3 ? tapWeights.z : 0.0;
    float w3 = tapCount >= 4 ? tapWeights.w : 0.0;

    vec4 mean = s0 * w0 + s1 * w1 + s2 * w2 + s3 * w3;
    spreadOut = vec4(0.0);
    if (aggMode == 1)
    {
        vec4 d0 = s0 - mean;
        vec4 d1 = s1 - mean;
        vec4 d2 = s2 - mean;
        vec4 d3 = s3 - mean;
        vec4 varAcc = vec4(1e-4) + d0 * d0 * w0 + d1 * d1 * w1 + d2 * d2 * w2 + d3 * d3 * w3;
        spreadOut = sqrt(varAcc);
    }
    return mean;
}

float afntc_get_scalar(vec4 arr[16], int idx)
{
    int g = idx >> 2;
    int r = idx & 3;
    vec4 v = arr[g];
    if (r == 0) return v.x;
    if (r == 1) return v.y;
    if (r == 2) return v.z;
    return v.w;
}

void afntc_set_scalar(inout vec4 arr[16], int idx, float val)
{
    int g = idx >> 2;
    int r = idx & 3;
    if (r == 0) arr[g].x = val;
    else if (r == 1) arr[g].y = val;
    else if (r == 2) arr[g].z = val;
    else arr[g].w = val;
}

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();

#if defined(GE_DEPTH_ONLY_FRAGMENT) || defined(GE_MOTION_VECTORS)
    o.opacity = 1.0;
    return o;
#endif

    vec2 uv = sIn.uv0 * Props.afntcUvParams.xy + Props.afntcUvParams.zw;
    float baseRes = max(Props.afntcArch0.x, 1.0);
    float pyrRes = max(Props.afntcArch0.y, 1.0);
    int pyrChannels = int(Props.afntcArch0.z + 0.5);
    float auxRes = Props.afntcArch0.w;

    int auxChannels = int(Props.afntcArch1.x + 0.5);
    int tapCount = clamp(int(Props.afntcArch1.y + 0.5), 1, 4);
    int auxTapCount = clamp(int(Props.afntcArch1.z + 0.5), 0, 4);
    int spanMode = int(Props.afntcArch1.w + 0.5);

    int condMode = int(Props.afntcDims0.x + 0.5);
    int mlpLayers = clamp(int(Props.afntcDims0.y + 0.5), 0, 4);
    int mlpHidden = clamp(int(Props.afntcDims0.z + 0.5), 0, 64);
    int actMode = int(Props.afntcDims0.w + 0.5);

    bool useFilm = Props.afntcDims1.x > 0.5;
    bool useSkip = Props.afntcDims1.y > 0.5;
    bool directSkip = Props.afntcDims1.z > 0.5;
    int normalMode = int(Props.afntcDims1.w + 0.5);

    float pyrMaxMip = max(Props.afntcPyrMeta.x, 0.0);
    float auxMaxMip = max(Props.afntcPyrMeta.y, 0.0);
    float spanScale = Props.afntcPyrMeta.z;
    float auxSpanScale = Props.afntcPyrMeta.w > 0.0 ? Props.afntcPyrMeta.w : spanScale;

    float lodBiasShift = Props.afntcExtra0.x;
    int aggMode = int(Props.afntcExtra0.y + 0.5);
    int levelBlendMode = int(Props.afntcExtra0.z + 0.5);
    bool hasAux = Props.afntcExtra0.w > 0.5 && auxRes > 0.0 && auxChannels > 0 && auxTapCount > 0;

    // Unconditional derivative extraction before any branching (WGSL/Tint-safe).
    float minorLod;
    float aspect;
    float theta;
    afntc_compute_footprint(uv, baseRes, minorLod, aspect, theta);

    // Encode footprint conditioning vector (3, 4, or 6 dims).
    vec4 cond0 = vec4(0.0);
    vec2 cond1 = vec2(0.0);
    int condDim = 3;
    if (condMode == 1)
    {
        cond0 = afntc_encode_footprint_trig4(minorLod, aspect, theta);
        condDim = 4;
    }
    else if (condMode == 2)
    {
        cond0 = afntc_encode_footprint_jacobian4(minorLod, aspect, theta);
        condDim = 4;
    }
    else if (condMode == 3)
    {
        afntc_encode_footprint_trig6(minorLod, aspect, theta, cond0, cond1);
        condDim = 6;
    }
    else
    {
        cond0.xyz = afntc_encode_footprint_raw3(minorLod, aspect, theta);
        condDim = 3;
    }

    // Optional Learned2Lvl blend adjustment for primary pyramid.
    float pyrLodBias = lodBiasShift;
    int blend0Row = int(floor(Props.afntcWeightLayout1.w + 0.5));
    if (levelBlendMode == 1 && blend0Row >= 0)
    {
        vec4 bh = afntc_fetch_weight(0, blend0Row);
        for (int c = 0; c < 6; ++c)
        {
            if (c >= condDim) break;
            float cv = c < 4 ? cond0[c] : cond1[c - 4];
            bh += afntc_fetch_weight(1 + c, blend0Row) * cv;
        }
        bh = max(bh, vec4(0.0));
        int blend1Row = blend0Row + 1;
        float bo = afntc_fetch_weight(0, blend1Row).x;
        for (int c = 0; c < 4; ++c)
        {
            bo += afntc_fetch_weight(1 + c, blend1Row).x * bh[c];
        }
        float blendDelta = afntc_tanh_safe(bo) * 0.35;
        float lodBase = log2(max(baseRes / pyrRes, 1e-4));
        float lodRaw = clamp(minorLod - lodBase + lodBiasShift, 0.0, pyrMaxMip);
        float fracLod = lodRaw - floor(lodRaw);
        float targetFrac = clamp(fracLod + blendDelta, 0.0, 1.0);
        pyrLodBias = lodBiasShift + (targetFrac - fracLod);
    }

    vec4 pyrSpread;
    vec4 pyrMean = afntc_sample_pyr_line(
        false, uv, minorLod, aspect, theta, baseRes, pyrRes, spanScale, spanMode,
        pyrLodBias, pyrMaxMip, tapCount, Props.afntcTapOffsets, Props.afntcTapWeights, aggMode, pyrSpread);

    vec4 feat[16];
    vec4 h[16];
    vec4 nextH[16];
    for (int i = 0; i < 16; ++i)
    {
        feat[i] = vec4(0.0);
        h[i] = vec4(0.0);
        nextH[i] = vec4(0.0);
    }

    int featDim = 0;
    for (int c = 0; c < 4; ++c)
    {
        if (c >= pyrChannels) break;
        afntc_set_scalar(feat, featDim, pyrMean[c]);
        featDim++;
    }
    if (aggMode == 1)
    {
        for (int c = 0; c < 4; ++c)
        {
            if (c >= pyrChannels) break;
            afntc_set_scalar(feat, featDim, pyrSpread[c]);
            featDim++;
        }
    }

    if (hasAux)
    {
        vec4 auxSpread;
        vec4 auxMean = afntc_sample_pyr_line(
            true, uv, minorLod, aspect, theta, baseRes, auxRes, auxSpanScale, spanMode,
            lodBiasShift, auxMaxMip, auxTapCount, Props.afntcAuxTapOffsets, Props.afntcAuxTapWeights, aggMode, auxSpread);
        for (int c = 0; c < 4; ++c)
        {
            if (c >= auxChannels) break;
            afntc_set_scalar(feat, featDim, auxMean[c]);
            featDim++;
        }
        if (aggMode == 1)
        {
            for (int c = 0; c < 4; ++c)
            {
                if (c >= auxChannels) break;
                afntc_set_scalar(feat, featDim, auxSpread[c]);
                featDim++;
            }
        }
    }

    // Assemble initial hidden input: [allFeats, cond].
    int curDim = 0;
    for (int i = 0; i < 24; ++i)
    {
        if (i >= featDim) break;
        afntc_set_scalar(h, curDim, afntc_get_scalar(feat, i));
        curDim++;
    }
    for (int c = 0; c < 6; ++c)
    {
        if (c >= condDim) break;
        float cv = c < 4 ? cond0[c] : cond1[c - 4];
        afntc_set_scalar(h, curDim, cv);
        curDim++;
    }

    int hiddenRows[4];
    hiddenRows[0] = int(floor(Props.afntcWeightLayout0.x + 0.5));
    hiddenRows[1] = int(floor(Props.afntcWeightLayout0.y + 0.5));
    hiddenRows[2] = int(floor(Props.afntcWeightLayout0.z + 0.5));
    hiddenRows[3] = int(floor(Props.afntcWeightLayout0.w + 0.5));

    int filmRows[4];
    filmRows[0] = int(floor(Props.afntcWeightLayout1.y + 0.5));
    filmRows[1] = int(floor(Props.afntcWeightLayout2.x + 0.5));
    filmRows[2] = int(floor(Props.afntcWeightLayout2.y + 0.5));
    filmRows[3] = int(floor(Props.afntcWeightLayout2.z + 0.5));

    int outGroups = (mlpHidden + 3) >> 2;
    for (int layer = 0; layer < 4; ++layer)
    {
        if (layer >= mlpLayers) break;
        int baseRow = hiddenRows[layer];
        if (baseRow < 0) break;

        for (int og = 0; og < 16; ++og)
        {
            if (og >= outGroups) break;
            vec4 acc = afntc_fetch_weight(0, baseRow + og);
            for (int c = 0; c < 64; ++c)
            {
                if (c >= curDim) break;
                acc += afntc_fetch_weight(1 + c, baseRow + og) * afntc_get_scalar(h, c);
            }

            if (useFilm && filmRows[layer] >= 0)
            {
                int gammaRow = filmRows[layer] + og;
                int betaRow = filmRows[layer] + outGroups + og;
                vec4 gamma = afntc_fetch_weight(0, gammaRow);
                vec4 beta = afntc_fetch_weight(0, betaRow);
                for (int c = 0; c < 6; ++c)
                {
                    if (c >= condDim) break;
                    float cv = c < 4 ? cond0[c] : cond1[c - 4];
                    gamma += afntc_fetch_weight(1 + c, gammaRow) * cv;
                    beta += afntc_fetch_weight(1 + c, betaRow) * cv;
                }
                acc = acc * gamma + beta;
            }

            acc.x = afntc_activation(acc.x, actMode);
            acc.y = afntc_activation(acc.y, actMode);
            acc.z = afntc_activation(acc.z, actMode);
            acc.w = afntc_activation(acc.w, actMode);

            if (useSkip && layer > 0 && curDim == mlpHidden)
                acc += h[og];

            nextH[og] = acc;
        }

        for (int og = 0; og < 16; ++og)
            h[og] = nextH[og];
        curDim = mlpHidden;
    }

    int outRow = int(floor(Props.afntcWeightLayout1.x + 0.5));
    vec4 raw0 = vec4(0.0);
    vec4 raw1 = vec4(0.0);
    if (outRow >= 0)
    {
        raw0 = afntc_fetch_weight(0, outRow);
        raw1 = afntc_fetch_weight(0, outRow + 1);
        for (int c = 0; c < 64; ++c)
        {
            if (c >= curDim) break;
            float hv = afntc_get_scalar(h, c);
            raw0 += afntc_fetch_weight(1 + c, outRow) * hv;
            raw1 += afntc_fetch_weight(1 + c, outRow + 1) * hv;
        }
    }

    int directRow = int(floor(Props.afntcWeightLayout1.z + 0.5));
    if (directSkip && directRow >= 0)
    {
        for (int c = 0; c < 24; ++c)
        {
            if (c >= featDim) break;
            float fv = afntc_get_scalar(feat, c);
            raw0 += afntc_fetch_weight(1 + c, directRow) * fv;
            raw1 += afntc_fetch_weight(1 + c, directRow + 1) * fv;
        }
    }

    o.baseColor = vec3(afntc_sigmoid(raw0.x), afntc_sigmoid(raw0.y), afntc_sigmoid(raw0.z));
    o.roughness = clamp(afntc_sigmoid(raw0.w), 0.04, 1.0);
    o.metallic = clamp(afntc_sigmoid(raw1.x), 0.0, 1.0);
    o.ao = clamp(afntc_sigmoid(raw1.w), 0.0, 1.0);
    o.opacity = 1.0;

    vec2 nEnc;
    if (normalMode == 1)
    {
        nEnc = afntc_decode_oct_to_nxny(vec2(raw1.y, raw1.z));
    }
    else
    {
        nEnc = vec2(afntc_sigmoid(raw1.y), afntc_sigmoid(raw1.z));
    }
    vec3 tn = normalize(vec3(nEnc * 2.0 - 1.0, sqrt(max(1.0 - dot(nEnc * 2.0 - 1.0, nEnc * 2.0 - 1.0), 1e-4))));
#ifdef HAS_TANGENT
    o.normalWS = normalize(sIn.TBN * tn);
#else
    o.normalWS = normalize(sIn.normalWS);
#endif

    return o;
}
