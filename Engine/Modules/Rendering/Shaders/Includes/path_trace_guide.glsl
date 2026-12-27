#ifndef GE_PATH_TRACE_GUIDE_GLSL
#define GE_PATH_TRACE_GUIDE_GLSL

// Only bounded reflectances use RGB10. History validation and glass receiver
// markers require the original precision of the surface and hit metadata.
struct GE_PTMaterialGuide
{
    uvec2 Albedo;
    vec2 HitAndRoughness;
};

struct GE_PTGuide
{
    vec4 Surface; // world normal, camera distance (nonpositive for sky)
    GE_PTMaterialGuide Material;
};

uint PtPackAlbedo(vec3 color)
{
    uvec3 rgb = uvec3(round(clamp(color, 0.0, 1.0) * 1023.0));
    return rgb.x | (rgb.y << 10u) | (rgb.z << 20u);
}

vec3 PtUnpackAlbedo(uint packed)
{
    uvec3 rgb = uvec3(packed, packed >> 10u, packed >> 20u) & 1023u;
    return vec3(rgb) / 1023.0;
}

const uint kWfStateMirrorPsr = 1u << 20;

// A pixel uses nine vec4 values plus two when training the radiance cache. Keep frequently
// accessed fields together without loading bounce data for deferred hits.
const uint kWfSampleDiff = 0u; // rgb = sampleDiff, w = gBounce1Dist
const uint kWfSampleSpec = 1u; // rgb = sampleSpec, w = first primary hit x
const uint kWfFrameDiff = 2u; // rgb = frameDiff, w = first primary hit y or direct HDR depth
const uint kWfFrameSpec = 3u; // rgb = frameSpec, w = first primary hit z
const uint kWfPrevHitAndFlags = 4u; // xyz = gPrevHitPos, w = uintBitsToFloat(stateFlags)
const uint kWfB0StartDiff = 5u; // xyz = initial diffuse or glass light, w = diffuse PDF
const uint kWfB0AfterTp = 6u; // xyz = b0AfterTp, w = glass IOR or zero
const uint kWfB1Pos = 7u; // xyz = b1FirstPos, w = moving glass receiver or PSR roughness
const uint kWfB1Norm = 8u; // xyz = b1FirstNorm, w = packed path tint or zero
const uint kWfCacheTp = 9u; // xyz = b1CacheTp or PSR prev hit pos, w = PSR bounce-1 hitT
const uint kWfCacheStart = 10u; // xyz = b1CacheStartSum or PSR diffuse albedo, w = PSR packed spec albedo

uint PtWfStateIndex(uint pixel, uint totalPx, uint field)
{
    // Keep the two frame lobes adjacent across pixels. Resolve can then read
    // a contiguous span without pulling in the sample guides.
    // Use the exact trace dimensions so odd resolutions need no padding.
    if (field < kWfFrameDiff)
        return pixel * 2u + field;
    if (field < kWfPrevHitAndFlags)
        return (totalPx + pixel) * 2u + (field - kWfFrameDiff);
    if (field == kWfPrevHitAndFlags)
        return totalPx * 4u + pixel;
    if (field < kWfCacheTp)
        return totalPx * kWfB0StartDiff + pixel * 4u + (field - kWfB0StartDiff);
    return totalPx * kWfCacheTp + pixel * 2u + (field - kWfCacheTp);
}

GE_PTMaterialGuide PtPackMaterial(vec3 diffuse, vec3 specular, float hit, float roughness)
{
    return GE_PTMaterialGuide(uvec2(PtPackAlbedo(diffuse), PtPackAlbedo(specular)), vec2(hit, roughness));
}

vec4 PtMaterialLobe(GE_PTMaterialGuide material, uint lobe)
{
    uint color = material.Albedo[lobe];
    uvec3 rgb = uvec3(color, color >> 10u, color >> 20u) & 1023u;
    return vec4(vec3(rgb) / 1023.0, material.HitAndRoughness[lobe]);
}

// Moving radiance is nonnegative. Preserve all eight exponent bits and
// round to thirteen fraction bits. Blue spans the two remaining fields.
// Clamp before shifting so the largest finite value stays finite.
uvec2 PtPackMotionRgb(vec3 color)
{
    uvec3 positive = uvec3(max(floatBitsToInt(color), ivec3(0)));
    uvec3 bits = min(positive + 512u, uvec3(0x7f7fffffu)) >> 10u;
    return bits.xy | (uvec2(bits.z, bits.z >> 11u) << 21u);
}

vec3 PtMotionRgb(uvec4 record, uint lobe)
{
    uvec2 bits = lobe == 0u ? record.xy : record.zw;
    uint blue = (bits.x >> 21u) | ((bits.y >> 21u) << 11u);
    return uintBitsToFloat(uvec3(bits & 0x1fffffu, blue) << 10u);
}

// Keep the full exponent for both nonnegative quantities. Store variance
// directly so rounding the mean cannot turn a constant signal into noise.
uint PtPackStatistics(vec2 moments)
{
    float variance = max(0.0, moments.y - moments.x * moments.x);
    uint mean = min(floatBitsToUint(max(0.0, moments.x)) + 4096u, 0x7f7fffffu);
    uint spread = min(floatBitsToUint(variance) + 65536u, 0x7f7fffffu);
    return (mean >> 13u) | ((spread >> 17u) << 18u);
}

float PtMotionVariance(uint packedStats)
{
    return uintBitsToFloat((packedStats >> 18u) << 17u);
}

vec2 PtMotionMoments(uint packedStats)
{
    float mean = uintBitsToFloat((packedStats & 0x3ffffu) << 13u);
    return vec2(mean, mean * mean + PtMotionVariance(packedStats));
}

#endif
