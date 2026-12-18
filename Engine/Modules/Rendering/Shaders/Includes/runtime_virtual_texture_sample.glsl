#ifndef GE_RUNTIME_VIRTUAL_TEXTURE_SAMPLE_GLSL
#define GE_RUNTIME_VIRTUAL_TEXTURE_SAMPLE_GLSL

// Runtime virtual texture page-table lookup and physical cache sampling. The page-table layout
// matches `RuntimeVirtualTexturePageCache::PackPageTableWords`:
//   0 magic, 1 version, 2 pageSize, 3 gutter, 4 physicalSize, 5 mipCount, 6 physicalPages,
//   7 pagesX0, 8 pagesY0, 9 projectionAxis, 10..12 world origin bits, 13..15 world extent bits,
//   then three words per mip (pagesX, pagesY, entryBase), then one physical-layer word per page
//   with 0xffffffff marking a missing or dirty page.
//
// Includers either declare `ge_runtimeVirtualTextureTable[]` and define
// GE_RUNTIME_VIRTUAL_TEXTURE_TABLE_BUFFER_DEFINED, or use the default set-0 binding 83.
// Bindings 80 and 81 belong to the water ripple pool and light profiles.

const uint kGE_RuntimeVirtualTextureTableMagic = 0x52565454u;
const uint kGE_RuntimeVirtualTextureInvalidLayer = 0xffffffffu;
const uint kGE_RuntimeVirtualTextureLayerMask = 0x00ffffffu;
const uint kGE_RuntimeVirtualTextureHeaderWords = 16u;
const uint kGE_RuntimeVirtualTextureMipDirectoryWords = 3u;

#ifndef GE_RUNTIME_VIRTUAL_TEXTURE_TABLE_BUFFER_DEFINED
#ifndef GE_RUNTIME_VIRTUAL_TEXTURE_TABLE_BINDING
#define GE_RUNTIME_VIRTUAL_TEXTURE_TABLE_BINDING 83
#endif
layout(std430, set = 0, binding = GE_RUNTIME_VIRTUAL_TEXTURE_TABLE_BINDING) readonly buffer RuntimeVirtualTextureTableBuffer
{
    uint ge_runtimeVirtualTextureTable[];
};
#endif

struct GE_RuntimeVirtualTextureSample
{
    vec4 Color;
    uint PhysicalLayer;
    uint ResidentMip;
    bool Valid;
    bool Fallback;
};

uint GE_RuntimeVirtualTextureMipDimension(uint dim0, uint mip)
{
    const uint scale = 1u << mip;
    return max(1u, (dim0 + scale - 1u) / scale);
}

/// Maps a world position through the published projection axis and bounds. False outside the volume.
bool GE_RuntimeVirtualTextureWorldToUV(vec3 world, out vec2 outUv)
{
    outUv = vec2(0.0);
    if (ge_runtimeVirtualTextureTable.length() < kGE_RuntimeVirtualTextureHeaderWords ||
        ge_runtimeVirtualTextureTable[0] != kGE_RuntimeVirtualTextureTableMagic)
        return false;
    const vec3 origin = vec3(uintBitsToFloat(ge_runtimeVirtualTextureTable[10]),
                             uintBitsToFloat(ge_runtimeVirtualTextureTable[11]),
                             uintBitsToFloat(ge_runtimeVirtualTextureTable[12]));
    const vec3 extent = vec3(uintBitsToFloat(ge_runtimeVirtualTextureTable[13]),
                             uintBitsToFloat(ge_runtimeVirtualTextureTable[14]),
                             uintBitsToFloat(ge_runtimeVirtualTextureTable[15]));
    if (extent.x <= 0.0 || extent.y <= 0.0 || extent.z <= 0.0)
        return false;
    const vec3 relative = world - origin;
    const uint axis = ge_runtimeVirtualTextureTable[9];
    if (axis == 0u)
        outUv = vec2(relative.x / extent.x, relative.z / extent.z);
    else if (axis == 1u)
        outUv = vec2(relative.x / extent.x, relative.y / extent.y);
    else if (axis == 2u)
        outUv = vec2(relative.y / extent.y, relative.z / extent.z);
    else
        return false;
    return all(greaterThanEqual(relative, vec3(0.0))) && all(lessThanEqual(relative, extent));
}

/// Resolves the page covering `uv` at the mip chosen from the projected footprint, climbing to a
/// coarser resident ancestor on a miss, and samples the physical layer with explicit gradients.
GE_RuntimeVirtualTextureSample GE_RuntimeVirtualTextureSampleGrad(
    texture2DArray cacheTex, sampler cacheSampler, vec2 uv, vec2 uvDx, vec2 uvDy, float mipBias)
{
    GE_RuntimeVirtualTextureSample result;
    result.Color = vec4(0.0);
    result.PhysicalLayer = kGE_RuntimeVirtualTextureInvalidLayer;
    result.ResidentMip = 0xffu;
    result.Valid = false;
    result.Fallback = false;

    if (ge_runtimeVirtualTextureTable.length() < kGE_RuntimeVirtualTextureHeaderWords)
        return result;
    if (ge_runtimeVirtualTextureTable[0] != kGE_RuntimeVirtualTextureTableMagic)
        return result;

    const uint pageSize = ge_runtimeVirtualTextureTable[2];
    const uint gutter = ge_runtimeVirtualTextureTable[3];
    const uint physicalSize = ge_runtimeVirtualTextureTable[4];
    const uint mipCount = ge_runtimeVirtualTextureTable[5];
    const uint pagesX0 = ge_runtimeVirtualTextureTable[7];
    const uint pagesY0 = ge_runtimeVirtualTextureTable[8];
    if (pageSize == 0u || mipCount == 0u || pagesX0 == 0u || pagesY0 == 0u ||
        physicalSize < pageSize + 2u * gutter)
        return result;

    const vec2 clampedUv = clamp(uv, vec2(0.0), vec2(1.0));
    const vec2 texSize0 = vec2(pagesX0 * pageSize, pagesY0 * pageSize);
    const vec2 footprint = max(abs(uvDx * texSize0), abs(uvDy * texSize0));
    const float rho = max(footprint.x, footprint.y);
    const float lod = log2(max(rho, 1.0)) + mipBias;
    uint mip = uint(clamp(int(floor(lod + 0.5)), 0, int(mipCount) - 1));
    const uint requestedMip = mip;

    uint physicalLayer = kGE_RuntimeVirtualTextureInvalidLayer;
    uvec2 mipSize;
    uvec2 page;
    for (; mip < mipCount; ++mip)
    {
        const uint directory = kGE_RuntimeVirtualTextureHeaderWords + mip * kGE_RuntimeVirtualTextureMipDirectoryWords;
        if (directory + 2u >= ge_runtimeVirtualTextureTable.length())
            return result;
        const uint pagesX = ge_runtimeVirtualTextureTable[directory];
        const uint entryBase = ge_runtimeVirtualTextureTable[directory + 2u];
        mipSize = uvec2(GE_RuntimeVirtualTextureMipDimension(pagesX0 * pageSize, mip),
                        GE_RuntimeVirtualTextureMipDimension(pagesY0 * pageSize, mip));
        // A partial last page covers fewer texels. Match PageForUV at every mip.
        page = min(uvec2(clampedUv * vec2(mipSize)), mipSize - 1u) / pageSize;
        const uint entryIndex = entryBase + page.y * pagesX + page.x;
        if (entryIndex >= ge_runtimeVirtualTextureTable.length())
            return result;
        const uint entry = ge_runtimeVirtualTextureTable[entryIndex];
        if (entry != kGE_RuntimeVirtualTextureInvalidLayer)
        {
            physicalLayer = entry & kGE_RuntimeVirtualTextureLayerMask;
            break;
        }
    }
    if (physicalLayer >= ge_runtimeVirtualTextureTable[6])
        return result;

    // Projection already samples texel centers. Normalized UVs include that offset.
    const vec2 localTexel = clampedUv * vec2(mipSize) - vec2(page * pageSize);
    const vec2 physicalUv = (vec2(gutter) + localTexel) / float(physicalSize);
    const vec2 gradientScale = vec2(mipSize) / float(physicalSize);

    result.Color = textureGrad(sampler2DArray(cacheTex, cacheSampler),
                               vec3(physicalUv, float(physicalLayer)), uvDx * gradientScale,
                               uvDy * gradientScale);
    result.PhysicalLayer = physicalLayer;
    result.ResidentMip = mip;
    result.Valid = true;
    result.Fallback = mip != requestedMip;
    return result;
}

#endif // GE_RUNTIME_VIRTUAL_TEXTURE_SAMPLE_GLSL
