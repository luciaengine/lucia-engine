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
const uint kGE_VirtualMaterialDirectoryMagic = 0x564D5444u;
const uint kGE_VirtualMaterialDirectoryMagicV2 = 0x564D5445u;
const uint kGE_VirtualMaterialDirectoryMagicV3 = 0x564D5446u;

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

uint GE_VirtualMaterialFindBundleBaseWord(uint bundleId)
{
    if (bundleId == 0u || ge_virtualMaterialTable.length() < 4u)
        return kGE_VirtualMaterialNoPage;

    const uint magic = ge_virtualMaterialTable[0u];
    const uint bundleCount = ge_virtualMaterialTable[1u];
    if (bundleCount == 0u)
        return kGE_VirtualMaterialNoPage;

    if (magic == kGE_VirtualMaterialDirectoryMagicV2 ||
        magic == kGE_VirtualMaterialDirectoryMagicV3)
    {
        const uint lutBase = (magic == kGE_VirtualMaterialDirectoryMagicV3) ? 7u : 5u;
        if (ge_virtualMaterialTable.length() < lutBase)
            return kGE_VirtualMaterialNoPage;
        const uint directLutSize = ge_virtualMaterialTable[4u];
        if (ge_virtualMaterialTable.length() < lutBase + directLutSize + bundleCount * 2u)
            return kGE_VirtualMaterialNoPage;
        if (bundleId < directLutSize)
            return ge_virtualMaterialTable[lutBase + bundleId];

        const uint pairBase = lutBase + directLutSize;
        uint lo = 0u;
        uint hi = bundleCount;
        while (lo < hi)
        {
            const uint mid = lo + (hi - lo) / 2u;
            const uint dirWord = pairBase + mid * 2u;
            const uint entryId = ge_virtualMaterialTable[dirWord + 0u];
            if (entryId == bundleId)
                return ge_virtualMaterialTable[dirWord + 1u];
            if (entryId < bundleId)
                lo = mid + 1u;
            else
                hi = mid;
        }
        return kGE_VirtualMaterialNoPage;
    }

    if (magic != kGE_VirtualMaterialDirectoryMagic ||
        ge_virtualMaterialTable.length() < 4u + bundleCount * 2u)
    {
        return kGE_VirtualMaterialNoPage;
    }

    uint lo = 0u;
    uint hi = bundleCount;
    while (lo < hi)
    {
        const uint mid = lo + (hi - lo) / 2u;
        const uint dirWord = 4u + mid * 2u;
        const uint entryId = ge_virtualMaterialTable[dirWord + 0u];
        if (entryId == bundleId)
            return ge_virtualMaterialTable[dirWord + 1u];
        if (entryId < bundleId)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return kGE_VirtualMaterialNoPage;
}

bool GE_VirtualMaterialIsValidDirectoryHeader()
{
    if (ge_virtualMaterialTable.length() < 4u)
        return false;
    const uint magic = ge_virtualMaterialTable[0u];
    return magic == kGE_VirtualMaterialDirectoryMagic ||
           magic == kGE_VirtualMaterialDirectoryMagicV2 ||
           magic == kGE_VirtualMaterialDirectoryMagicV3;
}

float GE_VirtualMaterialGetLayerFade(uint physicalLayer)
{
    if (physicalLayer == kGE_VirtualMaterialNoPage || ge_virtualMaterialTable.length() < 7u)
        return 1.0;
    if (ge_virtualMaterialTable[0u] != kGE_VirtualMaterialDirectoryMagicV3)
        return 1.0;
    const uint fadeBase = ge_virtualMaterialTable[5u];
    const uint fadeCount = ge_virtualMaterialTable[6u];
    if (physicalLayer >= fadeCount)
        return 1.0;
    const uint wordIdx = fadeBase + (physicalLayer >> 2u);
    if (wordIdx >= ge_virtualMaterialTable.length())
        return 1.0;
    const uint byteVal = (ge_virtualMaterialTable[wordIdx] >> ((physicalLayer & 3u) * 8u)) & 0xFFu;
    return float(byteVal) * (1.0 / 255.0);
}

uint GE_VirtualMaterialGetDirectoryDebugMode()
{
    return GE_VirtualMaterialIsValidDirectoryHeader() ? ge_virtualMaterialTable[2u] : 0u;
}

float GE_VirtualMaterialGetDirectoryMipBias()
{
    return GE_VirtualMaterialIsValidDirectoryHeader()
               ? uintBitsToFloat(ge_virtualMaterialTable[3u])
               : 0.0;
}

vec2 GE_VirtualMaterialWrapUV(uint baseWord, vec2 uv)
{
    const bool isRepeat = (ge_virtualMaterialTable[baseWord + 3u] >> 16u) != 0u;
    return isRepeat ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));
}

vec3 GE_VirtualMaterialApplyDebugOverlay(GE_VirtualMaterialSample s, bool resolved, uint baseWord,
                                         vec2 uv, vec3 baseColor)
{
    const uint mode = GE_VirtualMaterialGetDirectoryDebugMode();
    if (mode == 0u)
        return baseColor;

    if (mode == 1u)
    {
        vec3 tint = vec3(0.95, 0.1, 0.95);
        if (resolved)
        {
            if (s.FineMip == 0u)
                tint = vec3(0.1, 0.95, 0.2);
            else if (s.FineMip == 1u)
                tint = vec3(0.65, 0.95, 0.1);
            else if (s.FineMip == 2u)
                tint = vec3(1.0, 0.55, 0.05);
            else
                tint = vec3(0.95, 0.12, 0.12);
        }
        return mix(baseColor, tint, 0.75);
    }

    if (mode == 2u)
    {
        if (resolved && baseWord != kGE_VirtualMaterialNoPage)
        {
            const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
            if (mipCount > 0u)
            {
                const uint logicalSize = max(1u, ge_virtualMaterialTable[baseWord + 2u]);
                const uint mip = min(s.FineMip, mipCount - 1u);
                const uint descWord = baseWord + 4u + mip * 4u;
                const uint mipH = ge_virtualMaterialTable[descWord + 1u];
                const uint pagesX = max(1u, ge_virtualMaterialTable[descWord + 2u]);
                const uint pagesY = max(1u, (mipH + logicalSize - 1u) / logicalSize);
                const vec2 wrappedUv = GE_VirtualMaterialWrapUV(baseWord, uv);
                const vec2 pageUv = fract(wrappedUv * vec2(float(pagesX), float(pagesY)));
                const float edge = min(min(pageUv.x, 1.0 - pageUv.x), min(pageUv.y, 1.0 - pageUv.y));
                if (edge < 0.03)
                    return vec3(0.1, 0.95, 0.95);
            }
        }
        return mix(baseColor, vec3(0.05, 0.2, 0.25), 0.15);
    }

    if (mode == 3u)
    {
        if (!resolved || baseWord == kGE_VirtualMaterialNoPage)
            return mix(baseColor, vec3(0.95, 0.15, 0.15), 0.7);
        const uint tailStartMip = ge_virtualMaterialTable[baseWord + 1u];
        const vec3 tint = (s.FineMip >= tailStartMip) ? vec3(0.95, 0.15, 0.15) : vec3(0.15, 0.9, 0.3);
        return mix(baseColor, tint, (s.FineMip >= tailStartMip) ? 0.7 : 0.55);
    }

    if (mode == 4u)
    {
        const vec3 layerCol = resolved
                                  ? fract(vec3(float(s.FineLayer) * 0.37,
                                               float(s.FineLayer) * 0.61 + 0.17,
                                               float(s.FineLayer) * 0.83 + 0.31))
                                  : vec3(1.0, 0.0, 1.0);
        return mix(baseColor, layerCol, 0.75);
    }

    return baseColor;
}

float GE_VirtualMaterialComputeMipLod(uint baseWord, vec2 uvDx, vec2 uvDy, float mipBias)
{
    const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
    if (mipCount == 0u)
        return 0.0;

    const float topWidth = float(max(1u, ge_virtualMaterialTable[baseWord + 4u]));
    const float topHeight = float(max(1u, ge_virtualMaterialTable[baseWord + 5u]));
    const vec2 dxTexels = uvDx * vec2(topWidth, topHeight);
    const vec2 dyTexels = uvDy * vec2(topWidth, topHeight);
    const float pxSq = dot(dxTexels, dxTexels);
    const float pySq = dot(dyTexels, dyTexels);
    const float maxLen = sqrt(max(max(pxSq, pySq), 1.0e-10));
    const float minLen = sqrt(max(min(pxSq, pySq), 1.0e-10));
    // Bounded 4x anisotropic footprint matching maxAnisotropy <= 4.0f on pool samplers.
    const float aniso = min(maxLen / max(minLen, 1.0e-5), 4.0);
    const float footprint = maxLen / max(aniso, 1.0);
    return max(0.0, log2(max(footprint, 1.0e-4)) + mipBias);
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
    const uint packedGutter = ge_virtualMaterialTable[baseWord + 3u];
    const uint gutter = packedGutter & 0xffffu;
    const bool isRepeat = (packedGutter >> 16u) != 0u;
    const uint physSize = logicalSize + 2u * gutter;

    const uint mip = min(residentMip, mipCount - 1u);
    const uint descWord = baseWord + 4u + mip * 4u;
    const uint mipW = max(1u, ge_virtualMaterialTable[descWord + 0u]);
    const uint mipH = max(1u, ge_virtualMaterialTable[descWord + 1u]);
    const uint pagesX = max(1u, ge_virtualMaterialTable[descWord + 2u]);
    const uint pagesY = max(1u, (mipH + logicalSize - 1u) / logicalSize);

    const vec2 uvc = isRepeat ? fract(uv) : clamp(uv, vec2(0.0), vec2(1.0));
    const vec2 resTex = uvc * vec2(float(mipW), float(mipH));
    const uint px = GE_VirtualMaterialClampU32(uint(floor(resTex.x)) / logicalSize, 0u, pagesX - 1u);
    const uint py = GE_VirtualMaterialClampU32(uint(floor(resTex.y)) / logicalSize, 0u, pagesY - 1u);

    const float startX = float(px * logicalSize);
    const float startY = float(py * logicalSize);
    const float validW = float(min(logicalSize, mipW - px * logicalSize));
    const float validH = float(min(logicalSize, mipH - py * logicalSize));

    const float edgePad = isRepeat ? 0.0 : 0.5;
    const float localX = clamp(resTex.x - startX, edgePad, max(edgePad, validW - edgePad));
    const float localY = clamp(resTex.y - startY, edgePad, max(edgePad, validH - edgePad));

    const float invPhys = 1.0 / float(physSize);
    return vec2(float(gutter) + localX, float(gutter) + localY) * invPhys;
}

vec2 GE_VirtualMaterialGradientScale(uint baseWord, uint residentMip)
{
    const uint mipCount = ge_virtualMaterialTable[baseWord + 0u];
    if (mipCount == 0u)
        return vec2(0.0);

    const uint logicalSize = max(1u, ge_virtualMaterialTable[baseWord + 2u]);
    const uint gutter = ge_virtualMaterialTable[baseWord + 3u] & 0xffffu;
    const float physSize = max(1.0, float(logicalSize + 2u * gutter));
    const uint mip = min(residentMip, mipCount - 1u);
    const uint descWord = baseWord + 4u + mip * 4u;
    const float mipW = float(max(1u, ge_virtualMaterialTable[descWord + 0u]));
    const float mipH = float(max(1u, ge_virtualMaterialTable[descWord + 1u]));
    return vec2(mipW, mipH) / physSize;
}

GE_VirtualMaterialSample GE_VirtualMaterialSampleTrilinearGrad(
    texture2DArray colorPool,
    texture2DArray normalPool,
    texture2DArray ormPool,
    sampler poolSampler,
    uint baseWord,
    vec2 uv,
    vec2 uvDx,
    vec2 uvDy,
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

    const vec2 uvc = GE_VirtualMaterialWrapUV(baseWord, uv);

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
    const vec2 fineScale = GE_VirtualMaterialGradientScale(baseWord, effFine.ResidentMip);
    const vec2 fineDx = uvDx * fineScale;
    const vec2 fineDy = uvDy * fineScale;
    vec4 c0 = textureGrad(sampler2DArray(colorPool, poolSampler), vec3(finePhysUV, float(effFine.PhysicalLayer)), fineDx, fineDy);
    vec4 n0 = textureGrad(sampler2DArray(normalPool, poolSampler), vec3(finePhysUV, float(effFine.PhysicalLayer)), fineDx, fineDy);
    vec4 o0 = textureGrad(sampler2DArray(ormPool, poolSampler), vec3(finePhysUV, float(effFine.PhysicalLayer)), fineDx, fineDy);

    const float fineFade = GE_VirtualMaterialGetLayerFade(effFine.PhysicalLayer);
    bool sampledCoarseAlready = false;
    vec4 c1 = vec4(0.0);
    vec4 n1 = vec4(0.5, 0.5, 1.0, 1.0);
    vec4 o1 = vec4(1.0, 0.5, 0.0, 1.0);

    if (fineFade < 0.999 && (effFine.ResidentMip + 1u) < mipCount)
    {
        const uint resDesc = baseWord + 4u + effFine.ResidentMip * 4u;
        const uint resW = max(1u, ge_virtualMaterialTable[resDesc + 0u]);
        const uint resH = max(1u, ge_virtualMaterialTable[resDesc + 1u]);
        const uint resPagesX = max(1u, ge_virtualMaterialTable[resDesc + 2u]);
        const uint resPagesY = max(1u, (resH + logicalSize - 1u) / logicalSize);
        const uvec2 resPage = uvec2(
            GE_VirtualMaterialClampU32(uint(floor(uvc.x * float(resW))) / logicalSize, 0u, resPagesX - 1u),
            GE_VirtualMaterialClampU32(uint(floor(uvc.y * float(resH))) / logicalSize, 0u, resPagesY - 1u));
        const GE_VirtualMaterialResolved ancestorRes =
            GE_VirtualMaterialResolvePage(baseWord, effFine.ResidentMip + 1u, resPage >> 1u);
        if (ancestorRes.Valid &&
            (ancestorRes.PhysicalLayer != effFine.PhysicalLayer ||
             ancestorRes.ResidentMip != effFine.ResidentMip))
        {
            const vec2 ancPhysUV = GE_VirtualMaterialPhysicalUV(baseWord, uvc, ancestorRes.ResidentMip);
            const vec2 ancScale = GE_VirtualMaterialGradientScale(baseWord, ancestorRes.ResidentMip);
            const vec4 ca = textureGrad(sampler2DArray(colorPool, poolSampler), vec3(ancPhysUV, float(ancestorRes.PhysicalLayer)), uvDx * ancScale, uvDy * ancScale);
            const vec4 na = textureGrad(sampler2DArray(normalPool, poolSampler), vec3(ancPhysUV, float(ancestorRes.PhysicalLayer)), uvDx * ancScale, uvDy * ancScale);
            const vec4 oa = textureGrad(sampler2DArray(ormPool, poolSampler), vec3(ancPhysUV, float(ancestorRes.PhysicalLayer)), uvDx * ancScale, uvDy * ancScale);
            c0 = mix(ca, c0, fineFade);
            n0 = mix(na, n0, fineFade);
            o0 = mix(oa, o0, fineFade);
            if (ancestorRes.PhysicalLayer == effCoarse.PhysicalLayer &&
                ancestorRes.ResidentMip == effCoarse.ResidentMip)
            {
                c1 = ca;
                n1 = na;
                o1 = oa;
                sampledCoarseAlready = true;
            }
        }
    }

    if (effFine.PhysicalLayer == effCoarse.PhysicalLayer &&
        effFine.ResidentMip == effCoarse.ResidentMip)
    {
        result.CollapsedSingleSample = (fineFade >= 0.999);
        result.Color = c0;
        result.Normal = n0;
        result.Orm = o0;
        return result;
    }

    if (!sampledCoarseAlready)
    {
        const vec2 coarsePhysUV = GE_VirtualMaterialPhysicalUV(baseWord, uvc, effCoarse.ResidentMip);
        const vec2 coarseScale = GE_VirtualMaterialGradientScale(baseWord, effCoarse.ResidentMip);
        const vec2 coarseDx = uvDx * coarseScale;
        const vec2 coarseDy = uvDy * coarseScale;
        c1 = textureGrad(sampler2DArray(colorPool, poolSampler), vec3(coarsePhysUV, float(effCoarse.PhysicalLayer)), coarseDx, coarseDy);
        n1 = textureGrad(sampler2DArray(normalPool, poolSampler), vec3(coarsePhysUV, float(effCoarse.PhysicalLayer)), coarseDx, coarseDy);
        o1 = textureGrad(sampler2DArray(ormPool, poolSampler), vec3(coarsePhysUV, float(effCoarse.PhysicalLayer)), coarseDx, coarseDy);
    }

    result.Color = mix(c0, c1, blend);
    result.Normal = mix(n0, n1, blend);
    result.Orm = mix(o0, o1, blend);
    return result;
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
    return GE_VirtualMaterialSampleTrilinearGrad(
        colorPool, normalPool, ormPool, poolSampler, baseWord, uv, vec2(0.0), vec2(0.0), mipLod);
}

#if defined(GE_VIRTUAL_MATERIAL_TEXTURES) && !defined(GE_VIRTUAL_MATERIAL_POOL_TEXTURES_DEFINED)
GE_VirtualMaterialSample GE_VirtualMaterialSampleBoundGrad(uint baseWord, vec2 uv, vec2 uvDx,
                                                            vec2 uvDy, float mipLod)
{
    return GE_VirtualMaterialSampleTrilinearGrad(
        ge_virtualMaterialColorPoolTex,
        ge_virtualMaterialNormalPoolTex,
        ge_virtualMaterialOrmPoolTex,
        ge_virtualMaterialSampler,
        baseWord,
        uv,
        uvDx,
        uvDy,
        mipLod);
}

GE_VirtualMaterialSample GE_VirtualMaterialSampleBound(uint baseWord, vec2 uv, float mipLod)
{
    return GE_VirtualMaterialSampleBoundGrad(baseWord, uv, vec2(0.0), vec2(0.0), mipLod);
}

GE_VirtualMaterialSample GE_VirtualMaterialSampleByBundleId(uint bundleId, vec2 uv, vec2 uvDx,
                                                            vec2 uvDy, float mipBias,
                                                            out bool resolved)
{
    resolved = false;
    GE_VirtualMaterialSample emptySample;
    emptySample.Color = vec4(1.0);
    emptySample.Normal = vec4(0.5, 0.5, 1.0, 1.0);
    emptySample.Orm = vec4(1.0, 1.0, 0.0, 1.0);
    emptySample.FineLayer = kGE_VirtualMaterialNoPage;
    emptySample.CoarseLayer = kGE_VirtualMaterialNoPage;
    emptySample.FineMip = 0xffu;
    emptySample.CoarseMip = 0xffu;
    emptySample.CollapsedSingleSample = false;

    const uint baseWord = GE_VirtualMaterialFindBundleBaseWord(bundleId);
    if (baseWord == kGE_VirtualMaterialNoPage)
        return emptySample;

    const float mipLod = GE_VirtualMaterialComputeMipLod(baseWord, uvDx, uvDy, mipBias);
    const GE_VirtualMaterialSample sampled =
        GE_VirtualMaterialSampleBoundGrad(baseWord, uv, uvDx, uvDy, mipLod);
    resolved = (sampled.FineLayer != kGE_VirtualMaterialNoPage);
    return sampled;
}
#endif

// Compute-only feedback write helper (never include in fragment stages because
// fragmentStoresAndAtomics is not enabled on the device).
#ifdef GE_VIRTUAL_MATERIAL_FEEDBACK_WRITE
#ifndef GE_VIRTUAL_MATERIAL_FEEDBACK_BINDING
#define GE_VIRTUAL_MATERIAL_FEEDBACK_BINDING 78
#endif
layout(std430, set = 0, binding = GE_VIRTUAL_MATERIAL_FEEDBACK_BINDING) buffer VirtualMaterialFeedbackBuffer
{
    uint ge_virtualMaterialFeedbackCount;
    uint ge_virtualMaterialFeedbackCapacity;
    uint ge_virtualMaterialFeedbackPad0;
    uint ge_virtualMaterialFeedbackPad1;
    uvec4 ge_virtualMaterialFeedbackEntries[];
};

void GE_VirtualMaterialRecordFeedback(uint bundleId, uint mipLevel, uint pageX, uint pageY)
{
    if (bundleId == 0u)
        return;
    const uint slot = atomicAdd(ge_virtualMaterialFeedbackCount, 1u);
    if (slot < ge_virtualMaterialFeedbackCapacity)
        ge_virtualMaterialFeedbackEntries[slot] = uvec4(bundleId, mipLevel, pageX, pageY);
}
#endif

#endif // GE_VIRTUAL_MATERIAL_LOOKUP_GLSL
