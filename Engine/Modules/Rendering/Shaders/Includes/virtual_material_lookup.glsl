#ifndef GE_VIRTUAL_MATERIAL_LOOKUP_GLSL
#define GE_VIRTUAL_MATERIAL_LOOKUP_GLSL

// Virtual material page-table lookup and physical tile UV mapping matching
// `VirtualMaterialPageTableRing::PackBundleTableWords` and
// `docs/development/virtual-material-textures.mdx`.
//
// Includers define the storage buffer binding BEFORE including this file, or set
// `GE_VIRTUAL_MATERIAL_TABLE_BUFFER_DEFINED` if supplying `ge_virtualMaterialTable[]`:
//   layout(std430, set = 0, binding = ...) readonly buffer VirtualMaterialPageTables {
//       uint ge_virtualMaterialTable[];
//   };

const uint kGE_VirtualMaterialNoPage = 0xffffffffu;
const uint kGE_VirtualMaterialSlotMask = 0x00ffffffu;
const uint kGE_VirtualMaterialLevelShift = 24u;

#ifndef GE_VIRTUAL_MATERIAL_TABLE_BUFFER_DEFINED
#ifndef GE_VIRTUAL_MATERIAL_TABLE_BINDING
#define GE_VIRTUAL_MATERIAL_TABLE_BINDING 73
#endif
layout(std430, set = 0, binding = GE_VIRTUAL_MATERIAL_TABLE_BINDING) readonly buffer VirtualMaterialPageTableBuffer
{
    uint ge_virtualMaterialTable[];
};
#endif

#if defined(GE_VIRTUAL_MATERIAL_TEXTURES) && !defined(GE_VIRTUAL_MATERIAL_POOL_TEXTURES_DEFINED)
#ifndef GE_VIRTUAL_MATERIAL_COLOR_POOL_BINDING
#define GE_VIRTUAL_MATERIAL_COLOR_POOL_BINDING 74
#endif
#ifndef GE_VIRTUAL_MATERIAL_NORMAL_POOL_BINDING
#define GE_VIRTUAL_MATERIAL_NORMAL_POOL_BINDING 75
#endif
#ifndef GE_VIRTUAL_MATERIAL_ORM_POOL_BINDING
#define GE_VIRTUAL_MATERIAL_ORM_POOL_BINDING 76
#endif
#ifndef GE_VIRTUAL_MATERIAL_SAMPLER_BINDING
#define GE_VIRTUAL_MATERIAL_SAMPLER_BINDING 77
#endif

layout(set = 0, binding = GE_VIRTUAL_MATERIAL_COLOR_POOL_BINDING) uniform texture2DArray ge_virtualMaterialColorPoolTex;
layout(set = 0, binding = GE_VIRTUAL_MATERIAL_NORMAL_POOL_BINDING) uniform texture2DArray ge_virtualMaterialNormalPoolTex;
layout(set = 0, binding = GE_VIRTUAL_MATERIAL_ORM_POOL_BINDING) uniform texture2DArray ge_virtualMaterialOrmPoolTex;
layout(set = 0, binding = GE_VIRTUAL_MATERIAL_SAMPLER_BINDING) uniform sampler ge_virtualMaterialSampler;
#endif

struct GE_VirtualMaterialResolved
{
    uint PhysicalLayer;
    uint ResidentMip;
    bool IsFallback;
    bool Valid;
};

struct GE_VirtualMaterialSample
{
    vec4 Color;
    vec4 Normal;
    vec4 Orm;
    uint FineLayer;
    uint CoarseLayer;
    uint FineMip;
    uint CoarseMip;
    bool CollapsedSingleSample;
};

uint GE_VirtualMaterialClampU32(uint v, uint lo, uint hi)
{
    return min(max(v, lo), hi);
}

GE_VirtualMaterialResolved GE_VirtualMaterialResolvePage(uint baseWord, uint requestedMip, uvec2 page)
{
    GE_VirtualMaterialResolved outVal;
    outVal.PhysicalLayer = kGE_VirtualMaterialNoPage;
    outVal.ResidentMip = 0xffu;
    outVal.IsFallback = false;
    outVal.Valid = false;

    const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
    if (mipCount == 0u)
        return outVal;

    const uint logicalSize = max(1u, ge_virtualMaterialTable[baseWord + 2u]);
    const uint clampedReqMip = min(requestedMip, mipCount - 1u);

    uint mip = clampedReqMip;
    uvec2 p = page;
    while (mip < mipCount)
    {
        const uint descWord = baseWord + 4u + mip * 4u;
        const uint mipW = ge_virtualMaterialTable[descWord + 0u];
        const uint mipH = ge_virtualMaterialTable[descWord + 1u];
        const uint pagesX = max(1u, ge_virtualMaterialTable[descWord + 2u]);
        const uint pagesY = max(1u, (mipH + logicalSize - 1u) / logicalSize);
        const uint entryBase = baseWord + ge_virtualMaterialTable[descWord + 3u];

        const uint cx = GE_VirtualMaterialClampU32(p.x, 0u, pagesX - 1u);
        const uint cy = GE_VirtualMaterialClampU32(p.y, 0u, pagesY - 1u);
        const uint entry = ge_virtualMaterialTable[entryBase + cy * pagesX + cx];
        if (entry != kGE_VirtualMaterialNoPage)
        {
            outVal.PhysicalLayer = entry & kGE_VirtualMaterialSlotMask;
            outVal.ResidentMip = entry >> kGE_VirtualMaterialLevelShift;
            outVal.IsFallback = (mip != clampedReqMip);
            outVal.Valid = true;
            return outVal;
        }
        if (mip + 1u >= mipCount || mipW == 0u)
            break;
        ++mip;
        p >>= 1u;
    }

    return outVal;
}

vec2 GE_VirtualMaterialPhysicalUV(uint baseWord, vec2 uv, uint residentMip)
{
    const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
    if (mipCount == 0u)
        return vec2(0.0);

    const uint logicalSize = max(1u, ge_virtualMaterialTable[baseWord + 2u]);
    const uint gutter = ge_virtualMaterialTable[baseWord + 3u];
    const uint physSize = logicalSize + 2u * gutter;

    const uint mip = min(residentMip, mipCount - 1u);
    const uint descWord = baseWord + 4u + mip * 4u;
    const uint mipW = max(1u, ge_virtualMaterialTable[descWord + 0u]);
    const uint mipH = max(1u, ge_virtualMaterialTable[descWord + 1u]);
    const uint pagesX = max(1u, ge_virtualMaterialTable[descWord + 2u]);
    const uint pagesY = max(1u, (mipH + logicalSize - 1u) / logicalSize);

    const vec2 uvc = clamp(uv, vec2(0.0), vec2(1.0));
    const vec2 resTex = uvc * vec2(float(mipW), float(mipH));
    const uint px = GE_VirtualMaterialClampU32(uint(floor(resTex.x)) / logicalSize, 0u, pagesX - 1u);
    const uint py = GE_VirtualMaterialClampU32(uint(floor(resTex.y)) / logicalSize, 0u, pagesY - 1u);

    const float startX = float(px * logicalSize);
    const float startY = float(py * logicalSize);
    const float validW = float(min(logicalSize, mipW - px * logicalSize));
    const float validH = float(min(logicalSize, mipH - py * logicalSize));

    const float localX = clamp(resTex.x - startX, 0.5, max(0.5, validW - 0.5));
    const float localY = clamp(resTex.y - startY, 0.5, max(0.5, validH - 0.5));

    const float invPhys = 1.0 / float(physSize);
    return vec2(float(gutter) + localX, float(gutter) + localY) * invPhys;
}

GE_VirtualMaterialSample GE_VirtualMaterialSampleTrilinear(
    texture2DArray colorPool,
    texture2DArray normalPool,
    texture2DArray ormPool,
    sampler poolSampler,
    uint baseWord,
    vec2 uv,
    float mipLod)
{
    GE_VirtualMaterialSample result;
    result.Color = vec4(0.0);
    result.Normal = vec4(0.5, 0.5, 1.0, 1.0);
    result.Orm = vec4(1.0, 0.5, 0.0, 1.0);
    result.FineLayer = kGE_VirtualMaterialNoPage;
    result.CoarseLayer = kGE_VirtualMaterialNoPage;
    result.FineMip = 0xffu;
    result.CoarseMip = 0xffu;
    result.CollapsedSingleSample = false;

    const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
    if (mipCount == 0u)
        return result;

    const uint logicalSize = max(1u, ge_virtualMaterialTable[baseWord + 2u]);
    const float maxMip = float(mipCount - 1u);
    const float clampedLod = clamp(mipLod, 0.0, maxMip);
    const uint fineReqMip = uint(floor(clampedLod));
    const uint coarseReqMip = min(fineReqMip + 1u, mipCount - 1u);
    const float blend = clampedLod - float(fineReqMip);

    const vec2 uvc = clamp(uv, vec2(0.0), vec2(1.0));

    // Resolve fine page coordinate and walk up to resident ancestor if missing.
    const uint fineDesc = baseWord + 4u + fineReqMip * 4u;
    const uint fineW = max(1u, ge_virtualMaterialTable[fineDesc + 0u]);
    const uint fineH = max(1u, ge_virtualMaterialTable[fineDesc + 1u]);
    const uint finePagesX = max(1u, ge_virtualMaterialTable[fineDesc + 2u]);
    const uint finePagesY = max(1u, (fineH + logicalSize - 1u) / logicalSize);
    const uvec2 finePage = uvec2(
        GE_VirtualMaterialClampU32(uint(floor(uvc.x * float(fineW))) / logicalSize, 0u, finePagesX - 1u),
        GE_VirtualMaterialClampU32(uint(floor(uvc.y * float(fineH))) / logicalSize, 0u, finePagesY - 1u));
    const GE_VirtualMaterialResolved fineRes =
        GE_VirtualMaterialResolvePage(baseWord, fineReqMip, finePage);

    const uint coarseDesc = baseWord + 4u + coarseReqMip * 4u;
    const uint coarseW = max(1u, ge_virtualMaterialTable[coarseDesc + 0u]);
    const uint coarseH = max(1u, ge_virtualMaterialTable[coarseDesc + 1u]);
    const uint coarsePagesX = max(1u, ge_virtualMaterialTable[coarseDesc + 2u]);
    const uint coarsePagesY = max(1u, (coarseH + logicalSize - 1u) / logicalSize);
    const uvec2 coarsePage = uvec2(
        GE_VirtualMaterialClampU32(uint(floor(uvc.x * float(coarseW))) / logicalSize, 0u, coarsePagesX - 1u),
        GE_VirtualMaterialClampU32(uint(floor(uvc.y * float(coarseH))) / logicalSize, 0u, coarsePagesY - 1u));
    const GE_VirtualMaterialResolved coarseRes =
        GE_VirtualMaterialResolvePage(baseWord, coarseReqMip, coarsePage);

    if (!fineRes.Valid && !coarseRes.Valid)
        return result;

    const GE_VirtualMaterialResolved effFine = fineRes.Valid ? fineRes : coarseRes;
    const GE_VirtualMaterialResolved effCoarse = coarseRes.Valid ? coarseRes : fineRes;

    result.FineLayer = effFine.PhysicalLayer;
    result.FineMip = effFine.ResidentMip;
    result.CoarseLayer = effCoarse.PhysicalLayer;
    result.CoarseMip = effCoarse.ResidentMip;

    const vec2 finePhysUV = GE_VirtualMaterialPhysicalUV(baseWord, uvc, effFine.ResidentMip);
    const vec4 c0 = textureLod(sampler2DArray(colorPool, poolSampler), vec3(finePhysUV, float(effFine.PhysicalLayer)), 0.0);
    const vec4 n0 = textureLod(sampler2DArray(normalPool, poolSampler), vec3(finePhysUV, float(effFine.PhysicalLayer)), 0.0);
    const vec4 o0 = textureLod(sampler2DArray(ormPool, poolSampler), vec3(finePhysUV, float(effFine.PhysicalLayer)), 0.0);

    if (effFine.PhysicalLayer == effCoarse.PhysicalLayer &&
        effFine.ResidentMip == effCoarse.ResidentMip)
    {
        result.CollapsedSingleSample = true;
        result.Color = c0;
        result.Normal = n0;
        result.Orm = o0;
        return result;
    }

    const vec2 coarsePhysUV = GE_VirtualMaterialPhysicalUV(baseWord, uvc, effCoarse.ResidentMip);
    const vec4 c1 = textureLod(sampler2DArray(colorPool, poolSampler), vec3(coarsePhysUV, float(effCoarse.PhysicalLayer)), 0.0);
    const vec4 n1 = textureLod(sampler2DArray(normalPool, poolSampler), vec3(coarsePhysUV, float(effCoarse.PhysicalLayer)), 0.0);
    const vec4 o1 = textureLod(sampler2DArray(ormPool, poolSampler), vec3(coarsePhysUV, float(effCoarse.PhysicalLayer)), 0.0);

    result.Color = mix(c0, c1, blend);
    result.Normal = mix(n0, n1, blend);
    result.Orm = mix(o0, o1, blend);
    return result;
}

#if defined(GE_VIRTUAL_MATERIAL_TEXTURES) && !defined(GE_VIRTUAL_MATERIAL_POOL_TEXTURES_DEFINED)
GE_VirtualMaterialSample GE_VirtualMaterialSampleBound(uint baseWord, vec2 uv, float mipLod)
{
    return GE_VirtualMaterialSampleTrilinear(
        ge_virtualMaterialColorPoolTex,
        ge_virtualMaterialNormalPoolTex,
        ge_virtualMaterialOrmPoolTex,
        ge_virtualMaterialSampler,
        baseWord,
        uv,
        mipLod);
}
#endif

#endif // GE_VIRTUAL_MATERIAL_LOOKUP_GLSL
