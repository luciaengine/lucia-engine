// cbt_hole_mask.glsl: opt-in terrain hole / cutout mask sampling helper.
// Included from cbt_surface.glsl only when GE_CBT_HOLE_MASK is defined so
// existing scenes without a hole mask add zero bindings and behave identically.
#ifndef GE_CBT_HOLE_MASK_GLSL
#define GE_CBT_HOLE_MASK_GLSL

// GE_SHARED_CBT_HOLE_MASK_BEGIN
// Returns true when `uv` lies inside the planar terrain domain [0, 1]^2.
bool CBT_HoleMaskIsValidUV(vec2 uv)
{
    return uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f;
}

// Returns true when a normalized hole-mask sample should discard the fragment.
// Mirrors TerrainHoleMask::IsHoleAtWorldXZ threshold clamping exactly.
bool CBT_HoleMaskShouldDiscard(float maskValue, float threshold, uint enabled)
{
    if (enabled == 0u)
        return false;
    float cutoff = clamp(threshold, 0.001f, 0.999f);
    return maskValue >= cutoff;
}

// Combined domain + threshold discard check shared with host unit tests.
bool CBT_HoleMaskShouldDiscardAtUV(vec2 uv, float maskValue, float threshold, uint enabled)
{
    if (enabled == 0u || !CBT_HoleMaskIsValidUV(uv))
        return false;
    return CBT_HoleMaskShouldDiscard(maskValue, threshold, enabled);
}
// GE_SHARED_CBT_HOLE_MASK_END

#ifdef GE_CBT_HOLE_MASK
// Mirror of CBTHoleMaskParams (CBTTerrain/TerrainHoleMask.h), 32B std140.
struct CBTHoleMaskParamsData
{
    float Threshold;
    uint Enabled;
    uint Width;
    uint Height;
    float WorldOriginX;
    float WorldOriginZ;
    float InvSizeX;
    float InvSizeZ;
};

#if defined(GE_COMPAT_PROFILE)
// Reuse cbt_MapSampler on compat targets to stay within the per-stage sampler budget.
layout(set = 2, binding = 38) uniform texture2D cbt_HoleMask;
#else
layout(set = 2, binding = 38) uniform sampler2D cbt_HoleMask;
#endif

layout(std140, set = 2, binding = 39) uniform CBTHoleMaskParamsBuffer
{
    CBTHoleMaskParamsData Params;
} gCbtHoleMask;

// Samples the bound R8_UNORM cutout mask at LOD 0 (safe in any control flow)
// and returns true when the fragment should be discarded.
bool CBT_SampleHoleMaskDiscard(vec2 uv)
{
    if (gCbtHoleMask.Params.Enabled == 0u || !CBT_HoleMaskIsValidUV(uv))
        return false;
    vec2 clampedUv = clamp(uv, 0.0, 1.0);
#if defined(GE_COMPAT_PROFILE)
    float maskValue = textureLod(sampler2D(cbt_HoleMask, cbt_MapSampler), clampedUv, 0.0).r;
#else
    float maskValue = textureLod(cbt_HoleMask, clampedUv, 0.0).r;
#endif
    return CBT_HoleMaskShouldDiscardAtUV(uv, maskValue, gCbtHoleMask.Params.Threshold,
                                         gCbtHoleMask.Params.Enabled);
}
#endif // GE_CBT_HOLE_MASK

#endif // GE_CBT_HOLE_MASK_GLSL
