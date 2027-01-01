#include "NativeWebGpuBridge.h"

#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#ifdef GE_THREEJS_HAS_WGPU
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

std::mutex g_WebGpuRegistryMutex;
std::unordered_map<JSContext*, NativeWebGpuBridge*> g_WebGpuRegistry;

void RegisterWebGpuBridge(JSContext* ctx, NativeWebGpuBridge* inst)
{
    if (!ctx)
        return;
    std::lock_guard<std::mutex> lock(g_WebGpuRegistryMutex);
    g_WebGpuRegistry[ctx] = inst;
}

void UnregisterWebGpuBridge(JSContext* ctx, NativeWebGpuBridge* inst)
{
    if (!ctx)
        return;
    std::lock_guard<std::mutex> lock(g_WebGpuRegistryMutex);
    const auto it = g_WebGpuRegistry.find(ctx);
    if (it != g_WebGpuRegistry.end() && it->second == inst)
        g_WebGpuRegistry.erase(it);
}

NativeWebGpuBridge* LookupWebGpuBridge(JSContext* ctx)
{
    if (!ctx)
        return nullptr;
    std::lock_guard<std::mutex> lock(g_WebGpuRegistryMutex);
    const auto it = g_WebGpuRegistry.find(ctx);
    return (it != g_WebGpuRegistry.end()) ? it->second : nullptr;
}

bool JsHasProp(JSContext* ctx, JSValueConst obj, const char* key)
{
    if (!JS_IsObject(obj))
        return false;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    const bool has = !JS_IsUndefined(v) && !JS_IsNull(v);
    JS_FreeValue(ctx, v);
    return has;
}

std::string JsPropStr(JSContext* ctx, JSValueConst obj, const char* key, std::string_view fallback = {})
{
    if (!JS_IsObject(obj))
        return std::string(fallback);
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    std::string out(fallback);
    if (!JS_IsUndefined(v) && !JS_IsNull(v))
    {
        if (const char* s = JS_ToCString(ctx, v))
        {
            out = s;
            JS_FreeCString(ctx, s);
        }
    }
    JS_FreeValue(ctx, v);
    return out;
}

int64_t JsPropI64(JSContext* ctx, JSValueConst obj, const char* key, int64_t fallback = 0)
{
    if (!JS_IsObject(obj))
        return fallback;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    int64_t out = fallback;
    if (JS_IsNumber(v))
        JS_ToInt64(ctx, &out, v);
    JS_FreeValue(ctx, v);
    return out;
}

double JsPropF64(JSContext* ctx, JSValueConst obj, const char* key, double fallback = 0.0)
{
    if (!JS_IsObject(obj))
        return fallback;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    double out = fallback;
    if (JS_IsNumber(v))
        JS_ToFloat64(ctx, &out, v);
    JS_FreeValue(ctx, v);
    return out;
}

bool JsPropBool(JSContext* ctx, JSValueConst obj, const char* key, bool fallback = false)
{
    if (!JS_IsObject(obj))
        return fallback;
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    const bool out = (!JS_IsUndefined(v) && !JS_IsNull(v)) ? (JS_ToBool(ctx, v) > 0) : fallback;
    JS_FreeValue(ctx, v);
    return out;
}

uint32_t ExtractGpuId(JSContext* ctx, JSValueConst val)
{
    if (JS_IsNull(val) || JS_IsUndefined(val))
        return 0u;
    if (JS_IsNumber(val))
    {
        uint32_t id = 0u;
        JS_ToUint32(ctx, &id, val);
        return id;
    }
    if (JS_IsObject(val))
    {
        JSValue prop = JS_GetPropertyStr(ctx, val, "__wgpuId");
        uint32_t id = 0u;
        if (JS_IsNumber(prop))
            JS_ToUint32(ctx, &id, prop);
        JS_FreeValue(ctx, prop);
        return id;
    }
    return 0u;
}

JSValue MakeGpuHandle(JSContext* ctx, uint32_t id)
{
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__wgpuId", JS_NewUint32(ctx, id));
    return o;
}

bool ExtractRawBytes(JSContext* ctx, JSValueConst val, size_t elemOffset, size_t elemLen, bool hasLen,
                     std::vector<uint8_t>& out)
{
    out.clear();
    size_t abSz = 0;
    if (uint8_t* rawAb = JS_GetArrayBuffer(ctx, &abSz, val))
    {
        const size_t start = std::min(elemOffset, abSz);
        const size_t avail = abSz - start;
        const size_t len = hasLen ? std::min(elemLen, avail) : avail;
        out.assign(rawAb + start, rawAb + start + len);
        return true;
    }
    size_t bo = 0, bl = 0, bpe = 0;
    JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &bo, &bl, &bpe);
    if (JS_IsException(ab))
    {
        JSValue exc = JS_GetException(ctx);
        JS_FreeValue(ctx, exc);
        return false;
    }
    size_t backingSz = 0;
    uint8_t* raw = JS_GetArrayBuffer(ctx, &backingSz, ab);
    bool ok = false;
    if (raw && bo + bl <= backingSz)
    {
        const size_t esz = std::max<size_t>(1u, bpe);
        const size_t start = std::min(elemOffset * esz, bl);
        const size_t avail = bl - start;
        const size_t len = hasLen ? std::min(elemLen * esz, avail) : avail;
        out.assign(raw + bo + start, raw + bo + start + len);
        ok = true;
    }
    JS_FreeValue(ctx, ab);
    return ok;
}

#ifdef GE_THREEJS_HAS_WGPU
WGPUStringView ToSv(std::string_view s)
{
    if (s.empty())
        return WGPU_STRING_VIEW_INIT;
    return WGPUStringView{s.data(), s.size()};
}

const char* FeatureNameToStr(WGPUFeatureName f)
{
    switch (f)
    {
    case WGPUFeatureName_DepthClipControl: return "depth-clip-control";
    case WGPUFeatureName_Depth32FloatStencil8: return "depth32float-stencil8";
    case WGPUFeatureName_TextureCompressionBC: return "texture-compression-bc";
    case WGPUFeatureName_TextureCompressionBCSliced3D: return "texture-compression-bc-sliced-3d";
    case WGPUFeatureName_TextureCompressionETC2: return "texture-compression-etc2";
    case WGPUFeatureName_TextureCompressionASTC: return "texture-compression-astc";
    case WGPUFeatureName_TextureCompressionASTCSliced3D: return "texture-compression-astc-sliced-3d";
    case WGPUFeatureName_TimestampQuery: return "timestamp-query";
    case WGPUFeatureName_IndirectFirstInstance: return "indirect-first-instance";
    case WGPUFeatureName_ShaderF16: return "shader-f16";
    case WGPUFeatureName_RG11B10UfloatRenderable: return "rg11b10ufloat-renderable";
    case WGPUFeatureName_BGRA8UnormStorage: return "bgra8unorm-storage";
    case WGPUFeatureName_Float32Filterable: return "float32-filterable";
    case WGPUFeatureName_Float32Blendable: return "float32-blendable";
    case WGPUFeatureName_ClipDistances: return "clip-distances";
    case WGPUFeatureName_DualSourceBlending: return "dual-source-blending";
    case WGPUFeatureName_Subgroups: return "subgroups";
    default: return nullptr;
    }
}

WGPUFeatureName ParseFeatureName(std::string_view s)
{
    if (s == "depth-clip-control") return WGPUFeatureName_DepthClipControl;
    if (s == "depth32float-stencil8") return WGPUFeatureName_Depth32FloatStencil8;
    if (s == "texture-compression-bc") return WGPUFeatureName_TextureCompressionBC;
    if (s == "texture-compression-bc-sliced-3d") return WGPUFeatureName_TextureCompressionBCSliced3D;
    if (s == "texture-compression-etc2") return WGPUFeatureName_TextureCompressionETC2;
    if (s == "texture-compression-astc") return WGPUFeatureName_TextureCompressionASTC;
    if (s == "texture-compression-astc-sliced-3d") return WGPUFeatureName_TextureCompressionASTCSliced3D;
    if (s == "timestamp-query") return WGPUFeatureName_TimestampQuery;
    if (s == "indirect-first-instance") return WGPUFeatureName_IndirectFirstInstance;
    if (s == "shader-f16") return WGPUFeatureName_ShaderF16;
    if (s == "rg11b10ufloat-renderable") return WGPUFeatureName_RG11B10UfloatRenderable;
    if (s == "bgra8unorm-storage") return WGPUFeatureName_BGRA8UnormStorage;
    if (s == "float32-filterable") return WGPUFeatureName_Float32Filterable;
    if (s == "float32-blendable") return WGPUFeatureName_Float32Blendable;
    if (s == "clip-distances") return WGPUFeatureName_ClipDistances;
    if (s == "dual-source-blending") return WGPUFeatureName_DualSourceBlending;
    if (s == "subgroups") return WGPUFeatureName_Subgroups;
    return WGPUFeatureName_Force32;
}

WGPUTextureFormat ParseTexFormat(std::string_view s)
{
    if (s == "rgba8unorm") return WGPUTextureFormat_RGBA8Unorm;
    if (s == "rgba8unorm-srgb") return WGPUTextureFormat_RGBA8UnormSrgb;
    if (s == "bgra8unorm") return WGPUTextureFormat_BGRA8Unorm;
    if (s == "bgra8unorm-srgb") return WGPUTextureFormat_BGRA8UnormSrgb;
    if (s == "rgba16float") return WGPUTextureFormat_RGBA16Float;
    if (s == "rgba32float") return WGPUTextureFormat_RGBA32Float;
    if (s == "rg16float") return WGPUTextureFormat_RG16Float;
    if (s == "rg32float") return WGPUTextureFormat_RG32Float;
    if (s == "r16float") return WGPUTextureFormat_R16Float;
    if (s == "r32float") return WGPUTextureFormat_R32Float;
    if (s == "r8unorm") return WGPUTextureFormat_R8Unorm;
    if (s == "rg8unorm") return WGPUTextureFormat_RG8Unorm;
    if (s == "r32uint") return WGPUTextureFormat_R32Uint;
    if (s == "rg32uint") return WGPUTextureFormat_RG32Uint;
    if (s == "rgba32uint") return WGPUTextureFormat_RGBA32Uint;
    if (s == "r32sint") return WGPUTextureFormat_R32Sint;
    if (s == "depth16unorm") return WGPUTextureFormat_Depth16Unorm;
    if (s == "depth24plus") return WGPUTextureFormat_Depth24Plus;
    if (s == "depth24plus-stencil8") return WGPUTextureFormat_Depth24PlusStencil8;
    if (s == "depth32float") return WGPUTextureFormat_Depth32Float;
    if (s == "depth32float-stencil8") return WGPUTextureFormat_Depth32FloatStencil8;
    if (s == "stencil8") return WGPUTextureFormat_Stencil8;
    if (s == "rgb10a2unorm") return WGPUTextureFormat_RGB10A2Unorm;
    if (s == "rg11b10ufloat") return WGPUTextureFormat_RG11B10Ufloat;
    if (s == "bc1-rgba-unorm") return WGPUTextureFormat_BC1RGBAUnorm;
    if (s == "bc3-rgba-unorm") return WGPUTextureFormat_BC3RGBAUnorm;
    if (s == "bc7-rgba-unorm") return WGPUTextureFormat_BC7RGBAUnorm;
    return WGPUTextureFormat_RGBA8Unorm;
}

WGPUTextureDimension ParseTexDimension(std::string_view s)
{
    if (s == "1d") return WGPUTextureDimension_1D;
    if (s == "3d") return WGPUTextureDimension_3D;
    return WGPUTextureDimension_2D;
}

WGPUTextureViewDimension ParseViewDimension(std::string_view s)
{
    if (s == "1d") return WGPUTextureViewDimension_1D;
    if (s == "2d") return WGPUTextureViewDimension_2D;
    if (s == "2d-array") return WGPUTextureViewDimension_2DArray;
    if (s == "cube") return WGPUTextureViewDimension_Cube;
    if (s == "cube-array") return WGPUTextureViewDimension_CubeArray;
    if (s == "3d") return WGPUTextureViewDimension_3D;
    return WGPUTextureViewDimension_Undefined;
}

WGPUTextureAspect ParseTexAspect(std::string_view s)
{
    if (s == "depth-only") return WGPUTextureAspect_DepthOnly;
    if (s == "stencil-only") return WGPUTextureAspect_StencilOnly;
    return WGPUTextureAspect_All;
}

WGPUAddressMode ParseAddressMode(std::string_view s)
{
    if (s == "repeat") return WGPUAddressMode_Repeat;
    if (s == "mirror-repeat") return WGPUAddressMode_MirrorRepeat;
    return WGPUAddressMode_ClampToEdge;
}

WGPUFilterMode ParseFilterMode(std::string_view s)
{
    return (s == "linear") ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
}

WGPUMipmapFilterMode ParseMipmapFilter(std::string_view s)
{
    return (s == "linear") ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
}

WGPUVertexFormat ParseVertexFormat(std::string_view s)
{
    if (s == "float32x2") return WGPUVertexFormat_Float32x2;
    if (s == "float32x3") return WGPUVertexFormat_Float32x3;
    if (s == "float32x4") return WGPUVertexFormat_Float32x4;
    if (s == "float32") return WGPUVertexFormat_Float32;
    if (s == "float16x2") return WGPUVertexFormat_Float16x2;
    if (s == "float16x4") return WGPUVertexFormat_Float16x4;
    if (s == "uint32x2") return WGPUVertexFormat_Uint32x2;
    if (s == "uint32x3") return WGPUVertexFormat_Uint32x3;
    if (s == "uint32x4") return WGPUVertexFormat_Uint32x4;
    if (s == "uint32") return WGPUVertexFormat_Uint32;
    if (s == "sint32x2") return WGPUVertexFormat_Sint32x2;
    if (s == "sint32x3") return WGPUVertexFormat_Sint32x3;
    if (s == "sint32x4") return WGPUVertexFormat_Sint32x4;
    if (s == "sint32") return WGPUVertexFormat_Sint32;
    if (s == "uint16x2") return WGPUVertexFormat_Uint16x2;
    if (s == "uint16x4") return WGPUVertexFormat_Uint16x4;
    if (s == "sint16x2") return WGPUVertexFormat_Sint16x2;
    if (s == "sint16x4") return WGPUVertexFormat_Sint16x4;
    if (s == "unorm16x2") return WGPUVertexFormat_Unorm16x2;
    if (s == "unorm16x4") return WGPUVertexFormat_Unorm16x4;
    if (s == "snorm16x2") return WGPUVertexFormat_Snorm16x2;
    if (s == "snorm16x4") return WGPUVertexFormat_Snorm16x4;
    if (s == "uint8x2") return WGPUVertexFormat_Uint8x2;
    if (s == "uint8x4") return WGPUVertexFormat_Uint8x4;
    if (s == "sint8x2") return WGPUVertexFormat_Sint8x2;
    if (s == "sint8x4") return WGPUVertexFormat_Sint8x4;
    if (s == "unorm8x2") return WGPUVertexFormat_Unorm8x2;
    if (s == "unorm8x4") return WGPUVertexFormat_Unorm8x4;
    if (s == "snorm8x2") return WGPUVertexFormat_Snorm8x2;
    if (s == "snorm8x4") return WGPUVertexFormat_Snorm8x4;
    return WGPUVertexFormat_Float32x3;
}

WGPUPrimitiveTopology ParseTopology(std::string_view s)
{
    if (s == "point-list") return WGPUPrimitiveTopology_PointList;
    if (s == "line-list") return WGPUPrimitiveTopology_LineList;
    if (s == "line-strip") return WGPUPrimitiveTopology_LineStrip;
    if (s == "triangle-strip") return WGPUPrimitiveTopology_TriangleStrip;
    return WGPUPrimitiveTopology_TriangleList;
}

WGPULoadOp ParseLoadOp(std::string_view s)
{
    if (s == "load") return WGPULoadOp_Load;
    if (s == "clear") return WGPULoadOp_Clear;
    return WGPULoadOp_Undefined;
}

WGPUStoreOp ParseStoreOp(std::string_view s)
{
    if (s == "discard") return WGPUStoreOp_Discard;
    if (s == "store") return WGPUStoreOp_Store;
    return WGPUStoreOp_Undefined;
}

WGPUCompareFunction ParseCompare(std::string_view s)
{
    if (s == "never") return WGPUCompareFunction_Never;
    if (s == "equal") return WGPUCompareFunction_Equal;
    if (s == "less-equal") return WGPUCompareFunction_LessEqual;
    if (s == "greater") return WGPUCompareFunction_Greater;
    if (s == "not-equal") return WGPUCompareFunction_NotEqual;
    if (s == "greater-equal") return WGPUCompareFunction_GreaterEqual;
    if (s == "always") return WGPUCompareFunction_Always;
    if (s == "less") return WGPUCompareFunction_Less;
    return WGPUCompareFunction_Undefined;
}

WGPUStencilOperation ParseStencilOp(std::string_view s)
{
    if (s == "zero") return WGPUStencilOperation_Zero;
    if (s == "replace") return WGPUStencilOperation_Replace;
    if (s == "invert") return WGPUStencilOperation_Invert;
    if (s == "increment-clamp") return WGPUStencilOperation_IncrementClamp;
    if (s == "decrement-clamp") return WGPUStencilOperation_DecrementClamp;
    if (s == "increment-wrap") return WGPUStencilOperation_IncrementWrap;
    if (s == "decrement-wrap") return WGPUStencilOperation_DecrementWrap;
    return WGPUStencilOperation_Keep;
}

WGPUBlendFactor ParseBlendFactor(std::string_view s)
{
    if (s == "zero") return WGPUBlendFactor_Zero;
    if (s == "one") return WGPUBlendFactor_One;
    if (s == "src") return WGPUBlendFactor_Src;
    if (s == "one-minus-src") return WGPUBlendFactor_OneMinusSrc;
    if (s == "src-alpha") return WGPUBlendFactor_SrcAlpha;
    if (s == "one-minus-src-alpha") return WGPUBlendFactor_OneMinusSrcAlpha;
    if (s == "dst") return WGPUBlendFactor_Dst;
    if (s == "one-minus-dst") return WGPUBlendFactor_OneMinusDst;
    if (s == "dst-alpha") return WGPUBlendFactor_DstAlpha;
    if (s == "one-minus-dst-alpha") return WGPUBlendFactor_OneMinusDstAlpha;
    if (s == "src-alpha-saturated") return WGPUBlendFactor_SrcAlphaSaturated;
    if (s == "constant") return WGPUBlendFactor_Constant;
    if (s == "one-minus-constant") return WGPUBlendFactor_OneMinusConstant;
    return WGPUBlendFactor_One;
}

WGPUBlendOperation ParseBlendOp(std::string_view s)
{
    if (s == "subtract") return WGPUBlendOperation_Subtract;
    if (s == "reverse-subtract") return WGPUBlendOperation_ReverseSubtract;
    if (s == "min") return WGPUBlendOperation_Min;
    if (s == "max") return WGPUBlendOperation_Max;
    return WGPUBlendOperation_Add;
}

WGPUBufferBindingType ParseBufBindType(std::string_view s)
{
    if (s == "storage") return WGPUBufferBindingType_Storage;
    if (s == "read-only-storage") return WGPUBufferBindingType_ReadOnlyStorage;
    return WGPUBufferBindingType_Uniform;
}

WGPUSamplerBindingType ParseSamplerBindType(std::string_view s)
{
    if (s == "non-filtering") return WGPUSamplerBindingType_NonFiltering;
    if (s == "comparison") return WGPUSamplerBindingType_Comparison;
    return WGPUSamplerBindingType_Filtering;
}

WGPUTextureSampleType ParseSampleType(std::string_view s)
{
    if (s == "unfilterable-float") return WGPUTextureSampleType_UnfilterableFloat;
    if (s == "depth") return WGPUTextureSampleType_Depth;
    if (s == "sint") return WGPUTextureSampleType_Sint;
    if (s == "uint") return WGPUTextureSampleType_Uint;
    return WGPUTextureSampleType_Float;
}

WGPUStorageTextureAccess ParseStorageAccess(std::string_view s)
{
    if (s == "read-only") return WGPUStorageTextureAccess_ReadOnly;
    if (s == "read-write") return WGPUStorageTextureAccess_ReadWrite;
    return WGPUStorageTextureAccess_WriteOnly;
}

WGPUTexelCopyTextureInfo ParseTexCopyTarget(JSContext* ctx, JSValueConst obj,
                                            const std::unordered_map<uint32_t, WGPUTexture>& textures)
{
    WGPUTexelCopyTextureInfo info = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    if (!JS_IsObject(obj))
        return info;
    JSValue texVal = JS_GetPropertyStr(ctx, obj, "texture");
    if (auto it = textures.find(ExtractGpuId(ctx, texVal)); it != textures.end())
        info.texture = it->second;
    JS_FreeValue(ctx, texVal);
    info.mipLevel = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, obj, "mipLevel", 0)));
    info.aspect = ParseTexAspect(JsPropStr(ctx, obj, "aspect", "all"));
    JSValue origVal = JS_GetPropertyStr(ctx, obj, "origin");
    if (JS_IsArrayCtx(ctx, origVal))
    {
        JSValue x = JS_GetPropertyUint32(ctx, origVal, 0);
        JSValue y = JS_GetPropertyUint32(ctx, origVal, 1);
        JSValue z = JS_GetPropertyUint32(ctx, origVal, 2);
        if (JS_IsNumber(x)) JS_ToUint32(ctx, &info.origin.x, x);
        if (JS_IsNumber(y)) JS_ToUint32(ctx, &info.origin.y, y);
        if (JS_IsNumber(z)) JS_ToUint32(ctx, &info.origin.z, z);
        JS_FreeValue(ctx, x); JS_FreeValue(ctx, y); JS_FreeValue(ctx, z);
    }
    else if (JS_IsObject(origVal))
    {
        info.origin.x = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, origVal, "x", 0)));
        info.origin.y = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, origVal, "y", 0)));
        info.origin.z = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, origVal, "z", 0)));
    }
    JS_FreeValue(ctx, origVal);
    return info;
}

WGPUExtent3D ParseExtent3D(JSContext* ctx, JSValueConst obj)
{
    WGPUExtent3D ext{1u, 1u, 1u};
    if (JS_IsArrayCtx(ctx, obj))
    {
        JSValue v0 = JS_GetPropertyUint32(ctx, obj, 0);
        JSValue v1 = JS_GetPropertyUint32(ctx, obj, 1);
        JSValue v2 = JS_GetPropertyUint32(ctx, obj, 2);
        if (JS_IsNumber(v0)) JS_ToUint32(ctx, &ext.width, v0);
        if (JS_IsNumber(v1)) JS_ToUint32(ctx, &ext.height, v1);
        if (JS_IsNumber(v2)) JS_ToUint32(ctx, &ext.depthOrArrayLayers, v2);
        JS_FreeValue(ctx, v0); JS_FreeValue(ctx, v1); JS_FreeValue(ctx, v2);
    }
    else if (JS_IsObject(obj))
    {
        ext.width = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, obj, "width", 1)));
        ext.height = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, obj, "height", 1)));
        ext.depthOrArrayLayers = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, obj, "depthOrArrayLayers", 1)));
    }
    return ext;
}

void ParseStencilFace(JSContext* ctx, JSValueConst obj, const char* key, WGPUStencilFaceState& face)
{
    JSValue fv = JS_GetPropertyStr(ctx, obj, key);
    if (JS_IsObject(fv))
    {
        if (JsHasProp(ctx, fv, "compare")) face.compare = ParseCompare(JsPropStr(ctx, fv, "compare", "always"));
        if (JsHasProp(ctx, fv, "failOp")) face.failOp = ParseStencilOp(JsPropStr(ctx, fv, "failOp", "keep"));
        if (JsHasProp(ctx, fv, "depthFailOp")) face.depthFailOp = ParseStencilOp(JsPropStr(ctx, fv, "depthFailOp", "keep"));
        if (JsHasProp(ctx, fv, "passOp")) face.passOp = ParseStencilOp(JsPropStr(ctx, fv, "passOp", "keep"));
    }
    JS_FreeValue(ctx, fv);
}

void ParseDynOffsets(JSContext* ctx, JSValueConst val, std::vector<uint32_t>& outDyn)
{
    if (!JS_IsObject(val))
        return;
    std::vector<uint8_t> raw;
    if (ExtractRawBytes(ctx, val, 0, 0, false, raw) && raw.size() >= 4u)
    {
        outDyn.resize(raw.size() / 4u);
        std::memcpy(outDyn.data(), raw.data(), outDyn.size() * 4u);
    }
    else if (JS_IsArrayCtx(ctx, val))
    {
        const uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, val, "length", 0)));
        outDyn.resize(n, 0u);
        for (uint32_t i = 0; i < n; ++i)
        {
            JSValue el = JS_GetPropertyUint32(ctx, val, i);
            JS_ToUint32(ctx, &outDyn[i], el);
            JS_FreeValue(ctx, el);
        }
    }
}
#endif

} // namespace

struct NativeWebGpuBridge::Impl
{
#ifdef GE_THREEJS_HAS_WGPU
    WGPUInstance Instance = nullptr;
    WGPUAdapter Adapter = nullptr;
    WGPUDevice Device = nullptr;
    WGPUQueue Queue = nullptr;
    WGPULimits AdapterLimits = WGPU_LIMITS_INIT;

    uint32_t NextId = 1;
    size_t CompiledShaderCount = 0;
    std::unordered_map<uint32_t, WGPUBuffer> Buffers;
    std::unordered_map<uint32_t, std::pair<uint64_t, uint32_t>> BufferMeta; // size, usage
    std::unordered_map<uint32_t, uint64_t> BufferMapMode;
    std::unordered_map<uint32_t, std::vector<JSValue>> MappedWriteBuffers;
    std::unordered_map<uint32_t, WGPUTexture> Textures;
    std::unordered_map<uint32_t, WGPUTextureView> TextureViews;
    std::unordered_map<uint32_t, WGPUSampler> Samplers;
    std::unordered_map<uint32_t, WGPUShaderModule> ShaderModules;
    std::unordered_map<uint32_t, uint64_t> ShaderModuleHashes;
    std::unordered_map<uint32_t, WGPUBindGroupLayout> BindGroupLayouts;
    std::unordered_map<uint32_t, WGPUPipelineLayout> PipelineLayouts;
    std::unordered_map<uint32_t, WGPUBindGroup> BindGroups;
    std::unordered_map<uint32_t, WGPURenderPipeline> RenderPipelines;
    std::unordered_map<uint32_t, WGPUComputePipeline> ComputePipelines;
    std::unordered_map<uint32_t, WGPUCommandEncoder> Encoders;
    std::unordered_map<uint32_t, WGPURenderPassEncoder> RenderPasses;
    std::unordered_map<uint32_t, WGPUComputePassEncoder> ComputePasses;
    std::unordered_map<uint32_t, WGPUCommandBuffer> CommandBuffers;
    std::unordered_map<uint32_t, WGPUQuerySet> QuerySets;
    std::unordered_map<uint32_t, WGPURenderBundleEncoder> RenderBundleEncoders;
    std::unordered_map<uint32_t, WGPURenderBundle> RenderBundles;

    WGPUTexture CanvasTexture = nullptr;
    uint32_t CanvasTextureId = 0;
    uint64_t CanvasTextureGeneration = 0;
    WGPUTextureFormat CanvasFormat = WGPUTextureFormat_RGBA8Unorm;
    uint32_t CanvasWidth = 0;
    uint32_t CanvasHeight = 0;
    bool CanvasAcquiredSinceSubmit = false;
    bool FrameDirty = false;
    bool ZeroCopyPreferred = false;
    void* ExpectedNativeDevice = nullptr;
    WGPUSubmissionIndex LastSubmissionIndex = 0;
    bool HasSubmissionIndex = false;
    bool ZeroCopyFrameReady = false;
    bool ZeroCopyActive = false;
    uint64_t ZeroCopyFrames = 0;
    uint64_t CpuReadbackFrames = 0;
    std::unordered_map<uint32_t, uint32_t> DefaultTextureViews;

    bool CanZeroCopyPresent() const
    {
        if (!ZeroCopyPreferred || !Device || !Queue || !CanvasTexture || CanvasWidth == 0 || CanvasHeight == 0)
            return false;
        if (CanvasFormat != WGPUTextureFormat_RGBA8Unorm)
            return false;
        void* nativeDev = wgpuDeviceGetNativeMetalDevice(Device);
        void* nativeTex = wgpuTextureGetNativeMetalTexture(CanvasTexture);
        if (!nativeDev || !nativeTex)
            return false;
        if (ExpectedNativeDevice != nullptr && nativeDev != ExpectedNativeDevice)
            return false;
        return true;
    }
    struct ReadbackSlot
    {
        WGPUBuffer Buffer = nullptr;
        uint64_t BufferSize = 0;
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t RowPitch = 0;
        WGPUTextureFormat Format = WGPUTextureFormat_RGBA8Unorm;
        uint64_t SubmitSeq = 0;
        bool MapPending = false;
        bool MapReady = false;
        bool Mapped = false;
        WGPUMapAsyncStatus MapStatus = WGPUMapAsyncStatus_Success;
    };
    ReadbackSlot ReadbackSlots[2]{};
    uint64_t ReadbackSeq = 0;
    bool HasPresentedFrame = false;
    std::mutex ErrorMutex;
    std::vector<std::string> PendingUncapturedErrors;
    std::string LastError;

    struct ShaderCompilationMsg
    {
        std::string Type;
        std::string Message;
        uint64_t LineNum = 1;
        uint64_t LinePos = 1;
        uint64_t Offset = 0;
        uint64_t Length = 0;
    };
    struct UserErrorScopeEntry
    {
        WGPUErrorFilter Filter = WGPUErrorFilter_Validation;
        bool HasCaptured = false;
        WGPUErrorType CapturedType = WGPUErrorType_NoError;
        std::string CapturedMessage;
    };
    std::unordered_map<uint32_t, std::vector<ShaderCompilationMsg>> ShaderCompilationMessages;
    std::vector<UserErrorScopeEntry> UserErrorScopes;

    // Pipeline compile telemetry & descriptor metadata cache.
    std::filesystem::path PipelineCacheDir;
    std::filesystem::path StreamingRootDir;
    std::unordered_set<std::string> KnownPipelineHashes;
    bool PipelineCacheLoaded = false;
    bool FirstPipelinesLogged = false;
    uint64_t RenderPipelinesCompiled = 0;
    uint64_t ComputePipelinesCompiled = 0;
    uint64_t PipelineCacheHits = 0;
    double FirstPipelinesMs = 0.0;
    double TotalPipelineCompileMs = 0.0;

    static uint64_t Fnv1a64(std::string_view text)
    {
        uint64_t h = 14695981039346656037ull;
        for (unsigned char c : text)
        {
            h ^= c;
            h *= 1099511628211ull;
        }
        return h;
    }

    static std::string HashHex(uint64_t v)
    {
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out(16, '0');
        for (int i = 15; i >= 0; --i)
        {
            out[static_cast<size_t>(i)] = kHex[v & 0xFu];
            v >>= 4u;
        }
        return out;
    }

    void EnsurePipelineCacheLoaded()
    {
        if (PipelineCacheLoaded)
            return;
        PipelineCacheLoaded = true;
        if (PipelineCacheDir.empty())
        {
            if (const char* envDir = std::getenv("GE_WEBGPU_PIPELINE_CACHE"); envDir && envDir[0] != '\0')
                PipelineCacheDir = std::filesystem::path(envDir);
        }
        if (PipelineCacheDir.empty())
            return;
        const std::filesystem::path metaPath = PipelineCacheDir / "pipeline_index.json";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(metaPath, ec) || ec)
            return;
        std::ifstream in(metaPath, std::ios::binary);
        if (!in.is_open())
            return;
        try
        {
            nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
            if (doc.is_object() && doc.contains("hashes") && doc["hashes"].is_array())
            {
                for (const auto& entry : doc["hashes"])
                {
                    if (entry.is_string())
                        KnownPipelineHashes.insert(entry.get<std::string>());
                }
            }
        }
        catch (...)
        {
        }
    }

    void PersistPipelineCacheIndex() const
    {
        if (PipelineCacheDir.empty())
            return;
        std::error_code ec;
        std::filesystem::create_directories(PipelineCacheDir, ec);
        if (ec)
            return;
        nlohmann::json doc;
        doc["version"] = 1;
        nlohmann::json hashes = nlohmann::json::array();
        for (const std::string& h : KnownPipelineHashes)
            hashes.push_back(h);
        doc["hashes"] = std::move(hashes);
        const std::filesystem::path metaPath = PipelineCacheDir / "pipeline_index.json";
        std::ofstream out(metaPath, std::ios::binary | std::ios::trunc);
        if (out.is_open())
            out << doc.dump();
    }

    void RecordPipelineCompiled(bool isCompute, std::string_view keyText, double compileMs)
    {
        EnsurePipelineCacheLoaded();
        if (isCompute)
            ++ComputePipelinesCompiled;
        else
            ++RenderPipelinesCompiled;

        TotalPipelineCompileMs += compileMs;
        const std::string keyHash = HashHex(Fnv1a64(keyText));
        const bool hit = KnownPipelineHashes.contains(keyHash);
        if (hit)
        {
            ++PipelineCacheHits;
        }
        else
        {
            KnownPipelineHashes.insert(keyHash);
            PersistPipelineCacheIndex();
        }

        if (!FirstPipelinesLogged)
        {
            FirstPipelinesLogged = true;
            FirstPipelinesMs = compileMs;
            Logger::Log::Info(
                "[NativeWebGpu] [first-pipelines] kind={} compileMs={:.2f} cacheHit={} shaders={}",
                isCompute ? "compute" : "render", compileMs, hit ? 1 : 0, CompiledShaderCount);
        }
    }

    // Direct file-to-GPUBuffer native streaming manager.
    struct StreamHandle
    {
        std::filesystem::path Path;
        uint64_t FileSize = 0;
    };
    struct StreamReadResult
    {
        bool Ok = false;
        bool Cancelled = false;
        std::vector<uint8_t> Data;
        double IoMs = 0.0;
        std::string Error;
    };
    struct StreamOp
    {
        uint32_t BufferId = 0;
        uint64_t DstOffset = 0;
        std::shared_ptr<std::atomic_bool> Cancelled = std::make_shared<std::atomic_bool>(false);
        std::future<StreamReadResult> Future;
    };
    uint32_t NextStreamId = 1;
    uint32_t NextStreamOpId = 1;
    std::unordered_map<uint32_t, StreamHandle> OpenStreams;
    std::unordered_map<uint32_t, StreamOp> PendingStreamOps;
    uint64_t StreamTotalOps = 0;
    uint64_t StreamCancelledOps = 0;
    uint64_t StreamTotalBytes = 0;
    double StreamTotalIoMs = 0.0;
    double StreamTotalUploadMs = 0.0;

    static void ParseWgslLineCol(std::string_view msg, uint64_t& outLine, uint64_t& outCol)
    {
        outLine = 1;
        outCol = 1;
        auto parseDigitsAt = [&](size_t pos, uint64_t& outVal) -> size_t {
            if (pos >= msg.size() || msg[pos] < '0' || msg[pos] > '9')
                return pos;
            uint64_t v = 0;
            while (pos < msg.size() && msg[pos] >= '0' && msg[pos] <= '9')
            {
                v = v * 10u + static_cast<uint64_t>(msg[pos] - '0');
                ++pos;
            }
            outVal = v;
            return pos;
        };
        const size_t wgslPos = msg.find("wgsl:");
        size_t searchStart = (wgslPos != std::string_view::npos) ? (wgslPos + 4u) : 0u;
        for (size_t i = searchStart; i < msg.size(); ++i)
        {
            if (msg[i] != ':')
                continue;
            uint64_t line = 0;
            const size_t afterLine = parseDigitsAt(i + 1u, line);
            if (afterLine > i + 1u && afterLine < msg.size() && msg[afterLine] == ':')
            {
                uint64_t col = 0;
                const size_t afterCol = parseDigitsAt(afterLine + 1u, col);
                if (afterCol > afterLine + 1u && line >= 1u && col >= 1u)
                {
                    outLine = line;
                    outCol = col;
                    return;
                }
            }
        }
    }

    void ResetReadbackSlot(int slotIdx, bool unmapIfMapped)
    {
        auto& slot = ReadbackSlots[slotIdx];
        if (unmapIfMapped && slot.Mapped && slot.Buffer)
            wgpuBufferUnmap(slot.Buffer);
        slot.MapPending = false;
        slot.MapReady = false;
        slot.Mapped = false;
        slot.MapStatus = WGPUMapAsyncStatus_Success;
    }

    bool EnqueueCanvasReadback()
    {
        if (!Device || !Queue || !CanvasTexture || CanvasWidth == 0 || CanvasHeight == 0)
            return false;

        wgpuDevicePoll(Device, 0, nullptr);

        // Prefer an idle slot; if none is idle, recycle an already-completed slot rather than blocking.
        int chosen = -1;
        for (int i = 0; i < 2; ++i)
        {
            if (!ReadbackSlots[i].MapPending && !ReadbackSlots[i].MapReady && !ReadbackSlots[i].Mapped)
            {
                chosen = i;
                break;
            }
        }
        if (chosen < 0)
        {
            uint64_t oldestSeq = UINT64_MAX;
            for (int i = 0; i < 2; ++i)
            {
                if (ReadbackSlots[i].MapReady && ReadbackSlots[i].SubmitSeq < oldestSeq)
                {
                    oldestSeq = ReadbackSlots[i].SubmitSeq;
                    chosen = i;
                }
            }
            if (chosen < 0)
                return false;
            ResetReadbackSlot(chosen, true);
        }

        const uint32_t w = CanvasWidth;
        const uint32_t h = CanvasHeight;
        const uint32_t srcPitch = w * 4u;
        const uint32_t rowPitch = (srcPitch + 255u) & ~255u;
        const uint64_t totalBytes = static_cast<uint64_t>(rowPitch) * h;

        auto& slot = ReadbackSlots[chosen];
        if (!slot.Buffer || slot.BufferSize < totalBytes)
        {
            if (slot.Buffer)
            {
                wgpuBufferRelease(slot.Buffer);
                slot.Buffer = nullptr;
                slot.BufferSize = 0;
            }
            WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
            bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
            bd.size = totalBytes;
            slot.Buffer = wgpuDeviceCreateBuffer(Device, &bd);
            if (!slot.Buffer)
                return false;
            slot.BufferSize = totalBytes;
        }

        WGPUCommandEncoderDescriptor ed = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(Device, &ed);
        WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        src.texture = CanvasTexture;
        WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        dst.buffer = slot.Buffer;
        dst.layout.bytesPerRow = rowPitch;
        dst.layout.rowsPerImage = h;
        WGPUExtent3D copySz{w, h, 1u};
        wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &copySz);

        WGPUCommandBufferDescriptor cbd = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
        WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, &cbd);
        wgpuQueueSubmit(Queue, 1, &cb);
        wgpuCommandBufferRelease(cb);
        wgpuCommandEncoderRelease(enc);

        slot.Width = w;
        slot.Height = h;
        slot.RowPitch = rowPitch;
        slot.Format = CanvasFormat;
        slot.SubmitSeq = ++ReadbackSeq;
        slot.MapPending = true;
        slot.MapReady = false;
        slot.Mapped = false;
        slot.MapStatus = WGPUMapAsyncStatus_Success;

        WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        mci.mode = WGPUCallbackMode_AllowSpontaneous;
        mci.userdata1 = &slot;
        mci.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* ud1, void*) {
            auto* s = static_cast<ReadbackSlot*>(ud1);
            s->MapStatus = status;
            s->MapPending = false;
            s->MapReady = true;
            s->Mapped = (status == WGPUMapAsyncStatus_Success);
        };
        wgpuBufferMapAsync(slot.Buffer, WGPUMapMode_Read, 0, totalBytes, mci);
        return true;
    }
#endif
};

NativeWebGpuBridge::~NativeWebGpuBridge()
{
    Shutdown();
}

size_t NativeWebGpuBridge::CompiledShaderModuleCount() const
{
#ifdef GE_THREEJS_HAS_WGPU
    return m_Impl ? m_Impl->CompiledShaderCount : 0u;
#else
    return 0u;
#endif
}

std::vector<std::string> NativeWebGpuBridge::DrainUncapturedErrors()
{
    std::vector<std::string> out;
#ifdef GE_THREEJS_HAS_WGPU
    if (!m_Impl)
        return out;
    std::lock_guard<std::mutex> lock(m_Impl->ErrorMutex);
    out.swap(m_Impl->PendingUncapturedErrors);
#endif
    return out;
}

std::string NativeWebGpuBridge::LastError() const
{
#ifdef GE_THREEJS_HAS_WGPU
    if (!m_Impl)
        return {};
    std::lock_guard<std::mutex> lock(m_Impl->ErrorMutex);
    return m_Impl->LastError;
#else
    return {};
#endif
}

void NativeWebGpuBridge::SetPipelineCacheDirectory(const std::filesystem::path& dir)
{
    m_PipelineCacheDir = dir;
    if (m_Impl)
    {
        m_Impl->PipelineCacheDir = dir;
        m_Impl->PipelineCacheLoaded = false;
    }
}

void NativeWebGpuBridge::SetStreamingRootDirectory(const std::filesystem::path& dir)
{
    m_StreamingRootDir = dir;
    if (m_Impl)
        m_Impl->StreamingRootDir = dir;
}

WebGpuPipelineTelemetry NativeWebGpuBridge::GetPipelineTelemetry() const
{
    WebGpuPipelineTelemetry t{};
    if (!m_Impl)
    {
        t.CacheDirectory = m_PipelineCacheDir.string();
        return t;
    }
#ifdef GE_THREEJS_HAS_WGPU
    t.ShaderModules = m_Impl->CompiledShaderCount;
    t.RenderPipelines = m_Impl->RenderPipelinesCompiled;
    t.ComputePipelines = m_Impl->ComputePipelinesCompiled;
    t.FirstPipelinesMs = m_Impl->FirstPipelinesMs;
    t.TotalCompileMs = m_Impl->TotalPipelineCompileMs;
    t.CacheHits = m_Impl->PipelineCacheHits;
    t.CacheDirectory = m_Impl->PipelineCacheDir.string();
#endif
    return t;
}

void NativeWebGpuBridge::SetZeroCopyPreferred(bool enabled, void* expectedNativeDevice)
{
    if (!m_Impl)
        return;
#ifdef GE_THREEJS_HAS_WGPU
    m_Impl->ZeroCopyPreferred = enabled;
    m_Impl->ExpectedNativeDevice = expectedNativeDevice;
    if (!enabled)
    {
        m_Impl->ZeroCopyFrameReady = false;
        m_Impl->ZeroCopyActive = false;
    }
#else
    (void)enabled;
    (void)expectedNativeDevice;
#endif
}

bool NativeWebGpuBridge::IsZeroCopyActive() const
{
#ifdef GE_THREEJS_HAS_WGPU
    return m_Impl ? m_Impl->ZeroCopyActive : false;
#else
    return false;
#endif
}

uint64_t NativeWebGpuBridge::ZeroCopyFrameCount() const
{
#ifdef GE_THREEJS_HAS_WGPU
    return m_Impl ? m_Impl->ZeroCopyFrames : 0u;
#else
    return 0u;
#endif
}

uint64_t NativeWebGpuBridge::CpuReadbackFrameCount() const
{
#ifdef GE_THREEJS_HAS_WGPU
    return m_Impl ? m_Impl->CpuReadbackFrames : 0u;
#else
    return 0u;
#endif
}

bool NativeWebGpuBridge::TryConsumeDirtyFrameZeroCopy(WebGpuNativeTextureInfo& outInfo)
{
#ifdef GE_THREEJS_HAS_WGPU
    if (!m_Impl || !m_Impl->ZeroCopyFrameReady || !m_Impl->CanZeroCopyPresent())
        return false;

    outInfo.NativeDevice = wgpuDeviceGetNativeMetalDevice(m_Impl->Device);
    outInfo.NativeQueue = wgpuQueueGetNativeMetalCommandQueue(m_Impl->Queue);
    outInfo.NativeTexture = wgpuTextureGetNativeMetalTexture(m_Impl->CanvasTexture);
    if (!outInfo.NativeDevice || !outInfo.NativeTexture)
        return false;
    if (outInfo.NativeQueue == nullptr)
    {
        // wgpu-hal v29 returns nullptr for wgpuQueueGetNativeMetalCommandQueue; wait on
        // the WebGPU submission before handing the shared MTLTexture to MetalDevice.
        if (m_Impl->HasSubmissionIndex)
            wgpuDevicePoll(m_Impl->Device, 1, &m_Impl->LastSubmissionIndex);
        else
            wgpuDevicePoll(m_Impl->Device, 1, nullptr);
    }
    outInfo.Width = m_Impl->CanvasWidth;
    outInfo.Height = m_Impl->CanvasHeight;
    outInfo.IsBgra = (m_Impl->CanvasFormat == WGPUTextureFormat_BGRA8Unorm ||
                      m_Impl->CanvasFormat == WGPUTextureFormat_BGRA8UnormSrgb);
    outInfo.Generation = m_Impl->CanvasTextureGeneration;

    m_Impl->ZeroCopyFrameReady = false;
    m_Impl->FrameDirty = false;
    m_Impl->HasPresentedFrame = true;
    m_Impl->ZeroCopyActive = true;
    ++m_Impl->ZeroCopyFrames;
    return true;
#else
    (void)outInfo;
    return false;
#endif
}

bool NativeWebGpuBridge::ConsumeDirtyFrame(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight,
                                           bool forceSync)
{
#ifdef GE_THREEJS_HAS_WGPU
    if (!m_Impl || !m_Impl->Device || !m_Impl->Queue)
        return false;

    const bool needInitialOrSync = forceSync || !m_Impl->HasPresentedFrame;
    if (m_Impl->FrameDirty && needInitialOrSync)
    {
        const bool anyInFlight = m_Impl->ReadbackSlots[0].MapPending || m_Impl->ReadbackSlots[1].MapPending ||
                                 m_Impl->ReadbackSlots[0].MapReady || m_Impl->ReadbackSlots[1].MapReady;
        if (!anyInFlight)
            m_Impl->EnqueueCanvasReadback();
    }

    wgpuDevicePoll(m_Impl->Device, 0, nullptr);

    auto pickLatestReady = [this]() -> int {
        int best = -1;
        uint64_t bestSeq = 0;
        for (int i = 0; i < 2; ++i)
        {
            auto& slot = m_Impl->ReadbackSlots[i];
            if (!slot.MapReady)
                continue;
            if (slot.MapStatus != WGPUMapAsyncStatus_Success)
            {
                m_Impl->ResetReadbackSlot(i, false);
                continue;
            }
            if (best < 0 || slot.SubmitSeq > bestSeq)
            {
                best = i;
                bestSeq = slot.SubmitSeq;
            }
        }
        return best;
    };

    int readyIdx = pickLatestReady();
    if (readyIdx < 0 && needInitialOrSync)
    {
        for (int pass = 0; pass < 8; ++pass)
        {
            if (!m_Impl->ReadbackSlots[0].MapPending && !m_Impl->ReadbackSlots[1].MapPending)
                break;
            wgpuDevicePoll(m_Impl->Device, 1, nullptr);
            readyIdx = pickLatestReady();
            if (readyIdx >= 0)
                break;
        }
    }

    if (readyIdx < 0)
        return false;

    auto& slot = m_Impl->ReadbackSlots[readyIdx];
    const uint32_t w = slot.Width;
    const uint32_t h = slot.Height;
    const uint32_t srcPitch = w * 4u;
    const uint32_t rowPitch = slot.RowPitch;
    const uint64_t totalBytes = static_cast<uint64_t>(rowPitch) * h;

    bool ok = false;
    if (slot.Buffer && w > 0 && h > 0)
    {
        const void* mapped = wgpuBufferGetConstMappedRange(slot.Buffer, 0, totalBytes);
        if (mapped)
        {
            const auto* srcBytes = static_cast<const uint8_t*>(mapped);
            outWidth = w;
            outHeight = h;
            outRgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
            for (uint32_t y = 0; y < h; ++y)
            {
                const uint8_t* row = srcBytes + static_cast<size_t>(y) * rowPitch;
                uint8_t* dstRow = outRgba.data() + static_cast<size_t>(y) * srcPitch;
                std::memcpy(dstRow, row, srcPitch);
                if (slot.Format == WGPUTextureFormat_BGRA8Unorm ||
                    slot.Format == WGPUTextureFormat_BGRA8UnormSrgb)
                {
                    for (uint32_t x = 0; x < w; ++x)
                        std::swap(dstRow[x * 4u + 0u], dstRow[x * 4u + 2u]);
                }
            }
            ok = true;
            m_Impl->HasPresentedFrame = true;
            m_Impl->ZeroCopyActive = false;
            ++m_Impl->CpuReadbackFrames;
        }
    }

    m_Impl->ResetReadbackSlot(readyIdx, true);
    for (int i = 0; i < 2; ++i)
    {
        if (i != readyIdx && m_Impl->ReadbackSlots[i].MapReady)
            m_Impl->ResetReadbackSlot(i, true);
    }

    if (m_Impl->FrameDirty && !m_Impl->ReadbackSlots[0].MapPending && !m_Impl->ReadbackSlots[1].MapPending)
    {
        if (!m_Impl->EnqueueCanvasReadback())
            m_Impl->FrameDirty = false;
    }
    if (!m_Impl->ReadbackSlots[0].MapPending && !m_Impl->ReadbackSlots[1].MapPending)
        m_Impl->FrameDirty = false;

    return ok;
#else
    (void)outRgba;
    (void)outWidth;
    (void)outHeight;
    (void)forceSync;
    return false;
#endif
}

bool NativeWebGpuBridge::Install(QuickJsRuntime& runtime, std::string& outError)
{
    Shutdown();
    m_Runtime = &runtime;
    m_Context = runtime.Context();
    m_Impl = new Impl();
    RegisterWebGpuBridge(m_Context, this);

    JSValue global = JS_GetGlobalObject(m_Context);

#ifdef GE_THREEJS_HAS_WGPU
    auto addC = [this, global](const char* name, JSCFunction* fn, int nArgs) {
        JS_SetPropertyStr(m_Context, global, name, JS_NewCFunction(m_Context, fn, name, nArgs));
    };

    addC("__luciaWgpuInitAdapter", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl) return JS_NULL;
        auto* im = b->m_Impl;
        if (!im->Instance) {
            WGPUInstanceDescriptor idesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
            im->Instance = wgpuCreateInstance(&idesc);
            if (!im->Instance) return JS_NULL;
        }
        if (!im->Adapter) {
            struct AdapterRes { WGPUAdapter Adapter = nullptr; bool Done = false; } ares;
            WGPURequestAdapterOptions aopts = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
            aopts.featureLevel = WGPUFeatureLevel_Core;
            WGPURequestAdapterCallbackInfo aci = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
            aci.mode = WGPUCallbackMode_AllowSpontaneous;
            aci.userdata1 = &ares;
            aci.callback = [](WGPURequestAdapterStatus st, WGPUAdapter adapter, WGPUStringView, void* ud1, void*) {
                auto* r = static_cast<AdapterRes*>(ud1);
                if (st == WGPURequestAdapterStatus_Success) r->Adapter = adapter;
                r->Done = true;
            };
            wgpuInstanceRequestAdapter(im->Instance, &aopts, aci);
            if (!ares.Adapter) return JS_NULL;
            im->Adapter = ares.Adapter;
            im->AdapterLimits = WGPU_LIMITS_INIT;
            wgpuAdapterGetLimits(im->Adapter, &im->AdapterLimits);
        }

        JSValue info = JS_NewObject(ctx);
        JSValue featArr = JS_NewArray(ctx);
        WGPUSupportedFeatures feats{};
        wgpuAdapterGetFeatures(im->Adapter, &feats);
        uint32_t fi = 0;
        // The core profile is guaranteed by the adapter request. It is not an
        // optional native feature, but three.js checks for it before enabling MSAA.
        JS_SetPropertyUint32(ctx, featArr, fi++, JS_NewString(ctx, "core-features-and-limits"));
        for (size_t i = 0; i < feats.featureCount; ++i) {
            if (const char* s = FeatureNameToStr(feats.features[i])) {
                JS_SetPropertyUint32(ctx, featArr, fi++, JS_NewString(ctx, s));
            }
        }
        wgpuSupportedFeaturesFreeMembers(feats);
        JS_SetPropertyStr(ctx, info, "features", featArr);

        JSValue lim = JS_NewObject(ctx);
        const WGPULimits& l = im->AdapterLimits;
        JS_SetPropertyStr(ctx, lim, "maxTextureDimension1D", JS_NewUint32(ctx, l.maxTextureDimension1D));
        JS_SetPropertyStr(ctx, lim, "maxTextureDimension2D", JS_NewUint32(ctx, l.maxTextureDimension2D));
        JS_SetPropertyStr(ctx, lim, "maxTextureDimension3D", JS_NewUint32(ctx, l.maxTextureDimension3D));
        JS_SetPropertyStr(ctx, lim, "maxTextureArrayLayers", JS_NewUint32(ctx, l.maxTextureArrayLayers));
        JS_SetPropertyStr(ctx, lim, "maxBindGroups", JS_NewUint32(ctx, l.maxBindGroups));
        JS_SetPropertyStr(ctx, lim, "maxBindGroupsPlusVertexBuffers", JS_NewUint32(ctx, l.maxBindGroupsPlusVertexBuffers));
        JS_SetPropertyStr(ctx, lim, "maxBindingsPerBindGroup", JS_NewUint32(ctx, l.maxBindingsPerBindGroup));
        JS_SetPropertyStr(ctx, lim, "maxDynamicUniformBuffersPerPipelineLayout", JS_NewUint32(ctx, l.maxDynamicUniformBuffersPerPipelineLayout));
        JS_SetPropertyStr(ctx, lim, "maxDynamicStorageBuffersPerPipelineLayout", JS_NewUint32(ctx, l.maxDynamicStorageBuffersPerPipelineLayout));
        JS_SetPropertyStr(ctx, lim, "maxSampledTexturesPerShaderStage", JS_NewUint32(ctx, l.maxSampledTexturesPerShaderStage));
        JS_SetPropertyStr(ctx, lim, "maxSamplersPerShaderStage", JS_NewUint32(ctx, l.maxSamplersPerShaderStage));
        JS_SetPropertyStr(ctx, lim, "maxStorageBuffersPerShaderStage", JS_NewUint32(ctx, l.maxStorageBuffersPerShaderStage));
        JS_SetPropertyStr(ctx, lim, "maxStorageTexturesPerShaderStage", JS_NewUint32(ctx, l.maxStorageTexturesPerShaderStage));
        JS_SetPropertyStr(ctx, lim, "maxUniformBuffersPerShaderStage", JS_NewUint32(ctx, l.maxUniformBuffersPerShaderStage));
        JS_SetPropertyStr(ctx, lim, "maxUniformBufferBindingSize", JS_NewInt64(ctx, static_cast<int64_t>(l.maxUniformBufferBindingSize)));
        JS_SetPropertyStr(ctx, lim, "maxStorageBufferBindingSize", JS_NewInt64(ctx, static_cast<int64_t>(l.maxStorageBufferBindingSize)));
        JS_SetPropertyStr(ctx, lim, "minUniformBufferOffsetAlignment", JS_NewUint32(ctx, l.minUniformBufferOffsetAlignment));
        JS_SetPropertyStr(ctx, lim, "minStorageBufferOffsetAlignment", JS_NewUint32(ctx, l.minStorageBufferOffsetAlignment));
        JS_SetPropertyStr(ctx, lim, "maxVertexBuffers", JS_NewUint32(ctx, l.maxVertexBuffers));
        JS_SetPropertyStr(ctx, lim, "maxBufferSize", JS_NewInt64(ctx, static_cast<int64_t>(l.maxBufferSize)));
        JS_SetPropertyStr(ctx, lim, "maxVertexAttributes", JS_NewUint32(ctx, l.maxVertexAttributes));
        JS_SetPropertyStr(ctx, lim, "maxVertexBufferArrayStride", JS_NewUint32(ctx, l.maxVertexBufferArrayStride));
        JS_SetPropertyStr(ctx, lim, "maxInterStageShaderVariables", JS_NewUint32(ctx, l.maxInterStageShaderVariables));
        JS_SetPropertyStr(ctx, lim, "maxColorAttachments", JS_NewUint32(ctx, l.maxColorAttachments));
        JS_SetPropertyStr(ctx, lim, "maxColorAttachmentBytesPerSample", JS_NewUint32(ctx, l.maxColorAttachmentBytesPerSample));
        JS_SetPropertyStr(ctx, lim, "maxComputeWorkgroupStorageSize", JS_NewUint32(ctx, l.maxComputeWorkgroupStorageSize));
        JS_SetPropertyStr(ctx, lim, "maxComputeInvocationsPerWorkgroup", JS_NewUint32(ctx, l.maxComputeInvocationsPerWorkgroup));
        JS_SetPropertyStr(ctx, lim, "maxComputeWorkgroupSizeX", JS_NewUint32(ctx, l.maxComputeWorkgroupSizeX));
        JS_SetPropertyStr(ctx, lim, "maxComputeWorkgroupSizeY", JS_NewUint32(ctx, l.maxComputeWorkgroupSizeY));
        JS_SetPropertyStr(ctx, lim, "maxComputeWorkgroupSizeZ", JS_NewUint32(ctx, l.maxComputeWorkgroupSizeZ));
        JS_SetPropertyStr(ctx, lim, "maxComputeWorkgroupsPerDimension", JS_NewUint32(ctx, l.maxComputeWorkgroupsPerDimension));
        JS_SetPropertyStr(ctx, info, "limits", lim);
        return info;
    }, 0);

    addC("__luciaWgpuInitDevice", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl) return JS_FALSE;
        auto* im = b->m_Impl;
        if (im->Device) return JS_NewBool(ctx, true);
        if (!im->Adapter) return JS_FALSE;

        std::vector<WGPUFeatureName> reqFeatures;
        if (argc >= 1 && JS_IsObject(argv[0])) {
            JSValue rfVal = JS_GetPropertyStr(ctx, argv[0], "requiredFeatures");
            if (JS_IsArrayCtx(ctx, rfVal)) {
                const uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, rfVal, "length", 0)));
                for (uint32_t i = 0; i < n; ++i) {
                    JSValue el = JS_GetPropertyUint32(ctx, rfVal, i);
                    if (const char* s = JS_ToCString(ctx, el)) {
                        const WGPUFeatureName f = ParseFeatureName(s);
                        if (f != WGPUFeatureName_Force32) reqFeatures.push_back(f);
                        JS_FreeCString(ctx, s);
                    }
                    JS_FreeValue(ctx, el);
                }
            }
            JS_FreeValue(ctx, rfVal);
        }

        struct DeviceRes { WGPUDevice Device = nullptr; bool Done = false; } dres;
        WGPUDeviceDescriptor ddesc = WGPU_DEVICE_DESCRIPTOR_INIT;
        ddesc.requiredFeatureCount = reqFeatures.size();
        ddesc.requiredFeatures = reqFeatures.empty() ? nullptr : reqFeatures.data();
        WGPULimits devLimits = im->AdapterLimits;
        ddesc.requiredLimits = &devLimits;
        ddesc.uncapturedErrorCallbackInfo.userdata1 = im;
        ddesc.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType type, WGPUStringView msg, void* ud1, void*) {
            const std::string errMsg(msg.data ? msg.data : "", msg.length);
            if (auto* impl = static_cast<NativeWebGpuBridge::Impl*>(ud1))
            {
                std::lock_guard<std::mutex> lock(impl->ErrorMutex);
                impl->LastError = errMsg;
                impl->PendingUncapturedErrors.push_back(errMsg);
            }
            Logger::Log::Error("[NativeWebGpu] Error type={} msg='{}'", static_cast<int>(type), errMsg);
        };
        WGPURequestDeviceCallbackInfo dci = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
        dci.mode = WGPUCallbackMode_AllowSpontaneous;
        dci.userdata1 = &dres;
        dci.callback = [](WGPURequestDeviceStatus st, WGPUDevice dev, WGPUStringView msg, void* ud1, void*) {
            auto* r = static_cast<DeviceRes*>(ud1);
            if (st == WGPURequestDeviceStatus_Success) r->Device = dev;
            else Logger::Log::Warning("[NativeWebGpu] requestDevice failed: '{}'", std::string(msg.data ? msg.data : "", msg.length));
            r->Done = true;
        };
        wgpuAdapterRequestDevice(im->Adapter, &ddesc, dci);
        if (!dres.Device) return JS_FALSE;
        im->Device = dres.Device;
        im->Queue = wgpuDeviceGetQueue(im->Device);
        return JS_NewBool(ctx, im->Device != nullptr && im->Queue != nullptr);
    }, 1);

    addC("__luciaWgpuCreateBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
        const uint64_t rawSz = static_cast<uint64_t>(std::max<int64_t>(4, JsPropI64(ctx, argv[0], "size", 4)));
        desc.size = (rawSz + 3ull) & ~3ull;
        desc.usage = static_cast<WGPUBufferUsage>(JsPropI64(ctx, argv[0], "usage", 0));
        desc.mappedAtCreation = JsPropBool(ctx, argv[0], "mappedAtCreation", false) ? 1u : 0u;
        WGPUBuffer buf = wgpuDeviceCreateBuffer(b->m_Impl->Device, &desc);
        if (!buf) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->Buffers[id] = buf;
        b->m_Impl->BufferMeta[id] = {desc.size, static_cast<uint32_t>(desc.usage)};
        if (desc.mappedAtCreation != 0u)
            b->m_Impl->BufferMapMode[id] = static_cast<uint64_t>(WGPUMapMode_Write);
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuDestroyBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 1) {
            const uint32_t id = ExtractGpuId(ctx, argv[0]);
            if (auto mit = b->m_Impl->MappedWriteBuffers.find(id); mit != b->m_Impl->MappedWriteBuffers.end()) {
                for (JSValue& ab : mit->second) {
                    JS_DetachArrayBuffer(ctx, ab);
                    JS_FreeValue(ctx, ab);
                }
                b->m_Impl->MappedWriteBuffers.erase(mit);
            }
            b->m_Impl->BufferMapMode.erase(id);
            if (auto it = b->m_Impl->Buffers.find(id); it != b->m_Impl->Buffers.end()) {
                if (it->second) wgpuBufferRelease(it->second);
                b->m_Impl->Buffers.erase(it);
                b->m_Impl->BufferMeta.erase(id);
            }
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuBufferGetMappedRange", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1) return JS_NULL;
        const uint32_t id = ExtractGpuId(ctx, argv[0]);
        auto it = b->m_Impl->Buffers.find(id);
        if (it == b->m_Impl->Buffers.end()) return JS_NULL;
        const uint64_t total = b->m_Impl->BufferMeta[id].first;
        int64_t off = 0, sz = -1;
        if (argc >= 2 && !JS_IsUndefined(argv[1])) JS_ToInt64(ctx, &off, argv[1]);
        if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToInt64(ctx, &sz, argv[2]);
        const uint64_t safeOff = static_cast<uint64_t>(std::max<int64_t>(0, off));
        const uint64_t maxAvail = (safeOff < total) ? (total - safeOff) : 0ull;
        const size_t useSz = static_cast<size_t>(sz >= 0 ? std::min<uint64_t>(static_cast<uint64_t>(sz), maxAvail) : maxAvail);
        const uint64_t mapMode = b->m_Impl->BufferMapMode.count(id) ? b->m_Impl->BufferMapMode[id] : 0ull;
        if ((mapMode & WGPUMapMode_Read) != 0ull && (mapMode & WGPUMapMode_Write) == 0ull) {
            const void* ptr = wgpuBufferGetConstMappedRange(it->second, static_cast<size_t>(safeOff), useSz);
            if (!ptr) return JS_NULL;
            return JS_NewArrayBufferCopy(ctx, static_cast<const uint8_t*>(ptr), useSz);
        }
        void* ptr = wgpuBufferGetMappedRange(it->second, static_cast<size_t>(safeOff), useSz);
        if (!ptr) return JS_NULL;
        JSValue ab = JS_NewArrayBuffer(ctx, static_cast<uint8_t*>(ptr), useSz, 0, nullptr, nullptr, false);
        if (!JS_IsException(ab))
            b->m_Impl->MappedWriteBuffers[id].push_back(JS_DupValue(ctx, ab));
        return ab;
    }, 3);

    addC("__luciaWgpuBufferUnmap", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 1) {
            const uint32_t id = ExtractGpuId(ctx, argv[0]);
            if (auto mit = b->m_Impl->MappedWriteBuffers.find(id); mit != b->m_Impl->MappedWriteBuffers.end()) {
                for (JSValue& ab : mit->second) {
                    JS_DetachArrayBuffer(ctx, ab);
                    JS_FreeValue(ctx, ab);
                }
                b->m_Impl->MappedWriteBuffers.erase(mit);
            }
            b->m_Impl->BufferMapMode.erase(id);
            auto it = b->m_Impl->Buffers.find(id);
            if (it != b->m_Impl->Buffers.end()) wgpuBufferUnmap(it->second);
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuBufferMapSync", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 2) return JS_FALSE;
        const uint32_t id = ExtractGpuId(ctx, argv[0]);
        auto it = b->m_Impl->Buffers.find(id);
        if (it == b->m_Impl->Buffers.end()) return JS_FALSE;
        int64_t mode = 1; JS_ToInt64(ctx, &mode, argv[1]);
        const uint64_t total = b->m_Impl->BufferMeta[id].first;
        int64_t off = 0, sz = -1;
        if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToInt64(ctx, &off, argv[2]);
        if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToInt64(ctx, &sz, argv[3]);
        const uint64_t safeOff = static_cast<uint64_t>(std::max<int64_t>(0, off));
        const uint64_t maxAvail = (safeOff < total) ? (total - safeOff) : 0ull;
        const size_t useSz = static_cast<size_t>(sz >= 0 ? std::min<uint64_t>(static_cast<uint64_t>(sz), maxAvail) : maxAvail);
        struct MapSt { bool Done = false; WGPUMapAsyncStatus St = WGPUMapAsyncStatus_Success; } st;
        WGPUBufferMapCallbackInfo mci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        mci.mode = WGPUCallbackMode_AllowSpontaneous;
        mci.userdata1 = &st;
        mci.callback = [](WGPUMapAsyncStatus s, WGPUStringView, void* ud1, void*) {
            auto* ms = static_cast<MapSt*>(ud1); ms->St = s; ms->Done = true;
        };
        wgpuBufferMapAsync(it->second, static_cast<WGPUMapMode>(mode), static_cast<size_t>(safeOff), useSz, mci);
        wgpuDevicePoll(b->m_Impl->Device, 1, nullptr);
        const bool ok = st.Done && st.St == WGPUMapAsyncStatus_Success;
        if (ok)
            b->m_Impl->BufferMapMode[id] = static_cast<uint64_t>(mode);
        return JS_NewBool(ctx, ok);
    }, 4);

    addC("__luciaWgpuCreateTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
        JSValue szObj = JS_GetPropertyStr(ctx, argv[0], "size");
        td.size = ParseExtent3D(ctx, szObj);
        JS_FreeValue(ctx, szObj);
        const std::string fmtStr = JsPropStr(ctx, argv[0], "format", "rgba8unorm");
        const std::string dimStr = JsPropStr(ctx, argv[0], "dimension", "2d");
        td.format = ParseTexFormat(fmtStr);
        td.dimension = ParseTexDimension(dimStr);
        td.usage = static_cast<WGPUTextureUsage>(JsPropI64(ctx, argv[0], "usage", WGPUTextureUsage_RenderAttachment));
        td.mipLevelCount = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[0], "mipLevelCount", 1)));
        td.sampleCount = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[0], "sampleCount", 1)));
        WGPUTexture tex = wgpuDeviceCreateTexture(b->m_Impl->Device, &td);
        if (!tex) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->Textures[id] = tex;
        JSValue res = MakeGpuHandle(ctx, id);
        JS_SetPropertyStr(ctx, res, "width", JS_NewUint32(ctx, td.size.width));
        JS_SetPropertyStr(ctx, res, "height", JS_NewUint32(ctx, td.size.height));
        JS_SetPropertyStr(ctx, res, "depthOrArrayLayers", JS_NewUint32(ctx, td.size.depthOrArrayLayers));
        JS_SetPropertyStr(ctx, res, "mipLevelCount", JS_NewUint32(ctx, td.mipLevelCount));
        JS_SetPropertyStr(ctx, res, "sampleCount", JS_NewUint32(ctx, td.sampleCount));
        JS_SetPropertyStr(ctx, res, "dimension", JS_NewString(ctx, dimStr.c_str()));
        JS_SetPropertyStr(ctx, res, "format", JS_NewString(ctx, fmtStr.c_str()));
        JS_SetPropertyStr(ctx, res, "usage", JS_NewUint32(ctx, static_cast<uint32_t>(td.usage)));
        return res;
    }, 1);

    addC("__luciaWgpuDestroyTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 1) {
            const uint32_t id = ExtractGpuId(ctx, argv[0]);
            if (auto vit = b->m_Impl->DefaultTextureViews.find(id); vit != b->m_Impl->DefaultTextureViews.end()) {
                if (auto tvIt = b->m_Impl->TextureViews.find(vit->second); tvIt != b->m_Impl->TextureViews.end()) {
                    if (tvIt->second) wgpuTextureViewRelease(tvIt->second);
                    b->m_Impl->TextureViews.erase(tvIt);
                }
                b->m_Impl->DefaultTextureViews.erase(vit);
            }
            if (id != b->m_Impl->CanvasTextureId) {
                if (auto it = b->m_Impl->Textures.find(id); it != b->m_Impl->Textures.end()) {
                    if (it->second && it->second != b->m_Impl->CanvasTexture)
                        wgpuTextureRelease(it->second);
                    b->m_Impl->Textures.erase(it);
                }
            }
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuCreateTextureView", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1) return JS_NULL;
        const uint32_t texId = ExtractGpuId(ctx, argv[0]);
        auto it = b->m_Impl->Textures.find(texId);
        if (it == b->m_Impl->Textures.end()) return JS_NULL;
        bool isDefaultDesc = true;
        WGPUTextureViewDescriptor tvd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        if (argc >= 2 && JS_IsObject(argv[1])) {
            if (JsHasProp(ctx, argv[1], "format")) { tvd.format = ParseTexFormat(JsPropStr(ctx, argv[1], "format")); isDefaultDesc = false; }
            if (JsHasProp(ctx, argv[1], "dimension")) { tvd.dimension = ParseViewDimension(JsPropStr(ctx, argv[1], "dimension")); isDefaultDesc = false; }
            if (JsHasProp(ctx, argv[1], "aspect")) { tvd.aspect = ParseTexAspect(JsPropStr(ctx, argv[1], "aspect", "all")); isDefaultDesc = false; }
            if (JsHasProp(ctx, argv[1], "baseMipLevel")) {
                tvd.baseMipLevel = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[1], "baseMipLevel", 0)));
                isDefaultDesc = false;
            }
            if (JsHasProp(ctx, argv[1], "mipLevelCount")) {
                tvd.mipLevelCount = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[1], "mipLevelCount", 1)));
                isDefaultDesc = false;
            }
            if (JsHasProp(ctx, argv[1], "baseArrayLayer")) {
                tvd.baseArrayLayer = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[1], "baseArrayLayer", 0)));
                isDefaultDesc = false;
            }
            if (JsHasProp(ctx, argv[1], "arrayLayerCount")) {
                tvd.arrayLayerCount = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[1], "arrayLayerCount", 1)));
                isDefaultDesc = false;
            }
        }
        if (isDefaultDesc) {
            if (auto defIt = b->m_Impl->DefaultTextureViews.find(texId); defIt != b->m_Impl->DefaultTextureViews.end()) {
                if (b->m_Impl->TextureViews.find(defIt->second) != b->m_Impl->TextureViews.end())
                    return MakeGpuHandle(ctx, defIt->second);
            }
        }
        WGPUTextureView view = wgpuTextureCreateView(it->second, &tvd);
        if (!view) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->TextureViews[id] = view;
        if (isDefaultDesc)
            b->m_Impl->DefaultTextureViews[texId] = id;
        return MakeGpuHandle(ctx, id);
    }, 2);

    addC("__luciaWgpuAcquireCanvasTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device) return JS_NULL;
        uint32_t w = 1280, h = 720;
        if (argc >= 2) { JS_ToUint32(ctx, &w, argv[0]); JS_ToUint32(ctx, &h, argv[1]); }
        w = std::max(1u, w); h = std::max(1u, h);
        const std::string fmtStr = (argc >= 3) ? JsPropStr(ctx, argv[2], "format", "rgba8unorm") : "rgba8unorm";
        const WGPUTextureFormat fmt = ParseTexFormat(fmtStr);
        const WGPUTextureUsage reqUsage = (argc >= 3 && JsHasProp(ctx, argv[2], "usage"))
            ? static_cast<WGPUTextureUsage>(JsPropI64(ctx, argv[2], "usage", WGPUTextureUsage_RenderAttachment))
            : WGPUTextureUsage_RenderAttachment;
        const WGPUTextureUsage fullUsage = reqUsage | WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc |
                                           WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
        if (b->m_Impl->CanvasTextureId == 0)
            b->m_Impl->CanvasTextureId = b->m_Impl->NextId++;
        const uint32_t cid = b->m_Impl->CanvasTextureId;
        if (!b->m_Impl->CanvasTexture || b->m_Impl->CanvasWidth != w || b->m_Impl->CanvasHeight != h || b->m_Impl->CanvasFormat != fmt) {
            if (auto vit = b->m_Impl->DefaultTextureViews.find(cid); vit != b->m_Impl->DefaultTextureViews.end()) {
                if (auto tvIt = b->m_Impl->TextureViews.find(vit->second); tvIt != b->m_Impl->TextureViews.end()) {
                    if (tvIt->second) wgpuTextureViewRelease(tvIt->second);
                    b->m_Impl->TextureViews.erase(tvIt);
                }
                b->m_Impl->DefaultTextureViews.erase(vit);
            }
            if (b->m_Impl->CanvasTexture) { wgpuTextureRelease(b->m_Impl->CanvasTexture); b->m_Impl->CanvasTexture = nullptr; }
            WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
            td.size = {w, h, 1u};
            td.format = fmt;
            td.usage = fullUsage;
            td.mipLevelCount = 1;
            td.sampleCount = 1;
            td.dimension = WGPUTextureDimension_2D;
            b->m_Impl->CanvasTexture = wgpuDeviceCreateTexture(b->m_Impl->Device, &td);
            b->m_Impl->CanvasWidth = w;
            b->m_Impl->CanvasHeight = h;
            b->m_Impl->CanvasFormat = fmt;
            ++b->m_Impl->CanvasTextureGeneration;
            if (b->m_Impl->CanvasTexture)
                b->m_Impl->Textures[cid] = b->m_Impl->CanvasTexture;
        }
        b->m_HasCanvasContext = true;
        b->m_Impl->CanvasAcquiredSinceSubmit = true;
        JSValue res = MakeGpuHandle(ctx, cid);
        JS_SetPropertyStr(ctx, res, "width", JS_NewUint32(ctx, w));
        JS_SetPropertyStr(ctx, res, "height", JS_NewUint32(ctx, h));
        JS_SetPropertyStr(ctx, res, "depthOrArrayLayers", JS_NewUint32(ctx, 1u));
        JS_SetPropertyStr(ctx, res, "mipLevelCount", JS_NewUint32(ctx, 1u));
        JS_SetPropertyStr(ctx, res, "sampleCount", JS_NewUint32(ctx, 1u));
        JS_SetPropertyStr(ctx, res, "dimension", JS_NewString(ctx, "2d"));
        JS_SetPropertyStr(ctx, res, "format", JS_NewString(ctx, fmtStr.c_str()));
        JS_SetPropertyStr(ctx, res, "usage", JS_NewUint32(ctx, static_cast<uint32_t>(fullUsage)));
        return res;
    }, 3);

    addC("__luciaWgpuCreateShaderModule", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        auto* im = b->m_Impl;
        const std::string code = JsPropStr(ctx, argv[0], "code");
        WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
        wgsl.code = ToSv(code);
        WGPUShaderModuleDescriptor smd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
        smd.nextInChain = &wgsl.chain;

        wgpuDevicePushErrorScope(im->Device, WGPUErrorFilter_Validation);
        WGPUShaderModule mod = wgpuDeviceCreateShaderModule(im->Device, &smd);
        struct ScopeWait
        {
            bool Done = false;
            WGPUPopErrorScopeStatus Status = WGPUPopErrorScopeStatus_Success;
            WGPUErrorType Type = WGPUErrorType_NoError;
            std::string Message;
        } wait;
        WGPUPopErrorScopeCallbackInfo pci = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
        pci.mode = WGPUCallbackMode_AllowSpontaneous;
        pci.userdata1 = &wait;
        pci.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView msg, void* ud1, void*) {
            auto* w = static_cast<ScopeWait*>(ud1);
            w->Status = status;
            w->Type = type;
            w->Message.assign(msg.data ? msg.data : "", msg.length);
            w->Done = true;
        };
        wgpuDevicePopErrorScope(im->Device, pci);
        for (int pass = 0; pass < 8 && !wait.Done; ++pass)
            wgpuDevicePoll(im->Device, 1, nullptr);

        const bool hasErr = wait.Done && wait.Status == WGPUPopErrorScopeStatus_Success &&
                            wait.Type != WGPUErrorType_NoError;
        if (!mod && !hasErr)
            return JS_NULL;

        const uint32_t id = im->NextId++;
        if (mod)
        {
            im->ShaderModules[id] = mod;
            im->ShaderModuleHashes[id] = NativeWebGpuBridge::Impl::Fnv1a64(code);
            ++im->CompiledShaderCount;
        }
        if (hasErr)
        {
            NativeWebGpuBridge::Impl::ShaderCompilationMsg entry;
            entry.Type = "error";
            entry.Message = wait.Message;
            NativeWebGpuBridge::Impl::ParseWgslLineCol(wait.Message, entry.LineNum, entry.LinePos);
            im->ShaderCompilationMessages[id].push_back(std::move(entry));

            auto filterMatches = [](WGPUErrorFilter filter, WGPUErrorType type) -> bool {
                if (type == WGPUErrorType_Validation) return filter == WGPUErrorFilter_Validation;
                if (type == WGPUErrorType_OutOfMemory) return filter == WGPUErrorFilter_OutOfMemory;
                if (type == WGPUErrorType_Internal) return filter == WGPUErrorFilter_Internal;
                return false;
            };
            bool capturedByUserScope = false;
            for (auto it = im->UserErrorScopes.rbegin(); it != im->UserErrorScopes.rend(); ++it)
            {
                if (!filterMatches(it->Filter, wait.Type))
                    continue;
                if (!it->HasCaptured)
                {
                    it->HasCaptured = true;
                    it->CapturedType = wait.Type;
                    it->CapturedMessage = wait.Message;
                }
                capturedByUserScope = true;
                break;
            }
            if (!capturedByUserScope)
            {
                {
                    std::lock_guard<std::mutex> lock(im->ErrorMutex);
                    im->LastError = wait.Message;
                    im->PendingUncapturedErrors.push_back(wait.Message);
                }
                Logger::Log::Error("[NativeWebGpu] WGSL compile error: {}", wait.Message);
            }
        }
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuShaderGetCompilationInfo", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        JSValue out = JS_NewObject(ctx);
        JSValue arr = JS_NewArray(ctx);
        JS_SetPropertyStr(ctx, out, "messages", arr);
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1)
            return out;
        auto it = b->m_Impl->ShaderCompilationMessages.find(ExtractGpuId(ctx, argv[0]));
        if (it == b->m_Impl->ShaderCompilationMessages.end() || it->second.empty())
            return out;

        JSValue msgArr = JS_GetPropertyStr(ctx, out, "messages");
        for (uint32_t i = 0; i < static_cast<uint32_t>(it->second.size()); ++i)
        {
            const auto& item = it->second[i];
            JSValue entry = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, entry, "type", JS_NewString(ctx, item.Type.c_str()));
            JS_SetPropertyStr(ctx, entry, "message", JS_NewString(ctx, item.Message.c_str()));
            JS_SetPropertyStr(ctx, entry, "lineNum", JS_NewInt64(ctx, static_cast<int64_t>(item.LineNum)));
            JS_SetPropertyStr(ctx, entry, "linePos", JS_NewInt64(ctx, static_cast<int64_t>(item.LinePos)));
            JS_SetPropertyStr(ctx, entry, "offset", JS_NewInt64(ctx, static_cast<int64_t>(item.Offset)));
            JS_SetPropertyStr(ctx, entry, "length", JS_NewInt64(ctx, static_cast<int64_t>(item.Length)));
            JS_SetPropertyUint32(ctx, msgArr, i, entry);
        }
        JS_FreeValue(ctx, msgArr);
        return out;
    }, 1);

    addC("__luciaWgpuDevicePushErrorScope", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device)
            return JS_UNDEFINED;
        std::string filterStr = "validation";
        if (argc >= 1 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0]))
        {
            if (const char* s = JS_ToCString(ctx, argv[0]))
            {
                filterStr = s;
                JS_FreeCString(ctx, s);
            }
        }
        WGPUErrorFilter filter = WGPUErrorFilter_Validation;
        if (filterStr == "out-of-memory")
            filter = WGPUErrorFilter_OutOfMemory;
        else if (filterStr == "internal")
            filter = WGPUErrorFilter_Internal;
        b->m_Impl->UserErrorScopes.push_back(NativeWebGpuBridge::Impl::UserErrorScopeEntry{filter});
        wgpuDevicePushErrorScope(b->m_Impl->Device, filter);
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuDevicePopErrorScope", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device)
            return JS_NULL;
        NativeWebGpuBridge::Impl::UserErrorScopeEntry capturedEntry{};
        if (!b->m_Impl->UserErrorScopes.empty())
        {
            capturedEntry = std::move(b->m_Impl->UserErrorScopes.back());
            b->m_Impl->UserErrorScopes.pop_back();
        }
        struct PopWait
        {
            bool Done = false;
            WGPUPopErrorScopeStatus Status = WGPUPopErrorScopeStatus_Success;
            WGPUErrorType Type = WGPUErrorType_NoError;
            std::string Message;
        } wait;
        WGPUPopErrorScopeCallbackInfo pci = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
        pci.mode = WGPUCallbackMode_AllowSpontaneous;
        pci.userdata1 = &wait;
        pci.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView msg, void* ud1, void*) {
            auto* w = static_cast<PopWait*>(ud1);
            w->Status = status;
            w->Type = type;
            w->Message.assign(msg.data ? msg.data : "", msg.length);
            w->Done = true;
        };
        wgpuDevicePopErrorScope(b->m_Impl->Device, pci);
        for (int pass = 0; pass < 8 && !wait.Done; ++pass)
            wgpuDevicePoll(b->m_Impl->Device, 1, nullptr);

        WGPUErrorType resolvedType =
            (wait.Done && wait.Status == WGPUPopErrorScopeStatus_Success) ? wait.Type : WGPUErrorType_NoError;
        std::string resolvedMsg = std::move(wait.Message);
        if (resolvedType == WGPUErrorType_NoError && capturedEntry.HasCaptured)
        {
            resolvedType = capturedEntry.CapturedType;
            resolvedMsg = std::move(capturedEntry.CapturedMessage);
        }
        if (resolvedType == WGPUErrorType_NoError)
            return JS_NULL;

        JSValue err = JS_NewObject(ctx);
        const char* kind = "unknown";
        if (resolvedType == WGPUErrorType_Validation)
            kind = "validation";
        else if (resolvedType == WGPUErrorType_OutOfMemory)
            kind = "out-of-memory";
        else if (resolvedType == WGPUErrorType_Internal)
            kind = "internal";
        JS_SetPropertyStr(ctx, err, "kind", JS_NewString(ctx, kind));
        JS_SetPropertyStr(ctx, err, "message", JS_NewString(ctx, resolvedMsg.c_str()));
        return err;
    }, 0);

    addC("__luciaWgpuCreateSampler", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device) return JS_NULL;
        WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
        if (argc >= 1 && JS_IsObject(argv[0])) {
            sd.addressModeU = ParseAddressMode(JsPropStr(ctx, argv[0], "addressModeU", "clamp-to-edge"));
            sd.addressModeV = ParseAddressMode(JsPropStr(ctx, argv[0], "addressModeV", "clamp-to-edge"));
            sd.addressModeW = ParseAddressMode(JsPropStr(ctx, argv[0], "addressModeW", "clamp-to-edge"));
            sd.magFilter = ParseFilterMode(JsPropStr(ctx, argv[0], "magFilter", "nearest"));
            sd.minFilter = ParseFilterMode(JsPropStr(ctx, argv[0], "minFilter", "nearest"));
            sd.mipmapFilter = ParseMipmapFilter(JsPropStr(ctx, argv[0], "mipmapFilter", "nearest"));
            sd.lodMinClamp = static_cast<float>(JsPropF64(ctx, argv[0], "lodMinClamp", 0.0));
            sd.lodMaxClamp = static_cast<float>(JsPropF64(ctx, argv[0], "lodMaxClamp", 32.0));
            if (JsHasProp(ctx, argv[0], "compare")) sd.compare = ParseCompare(JsPropStr(ctx, argv[0], "compare"));
            sd.maxAnisotropy = static_cast<uint16_t>(std::clamp<int64_t>(JsPropI64(ctx, argv[0], "maxAnisotropy", 1), 1, 16));
        }
        WGPUSampler s = wgpuDeviceCreateSampler(b->m_Impl->Device, &sd);
        if (!s) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->Samplers[id] = s;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuCreateBindGroupLayout", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        JSValue entriesVal = JS_GetPropertyStr(ctx, argv[0], "entries");
        std::vector<WGPUBindGroupLayoutEntry> entries;
        if (JS_IsArrayCtx(ctx, entriesVal)) {
            uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, entriesVal, "length", 0)));
            entries.resize(n, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT);
            for (uint32_t i = 0; i < n; ++i) {
                JSValue e = JS_GetPropertyUint32(ctx, entriesVal, i);
                entries[i].binding = static_cast<uint32_t>(JsPropI64(ctx, e, "binding", 0));
                entries[i].visibility = static_cast<WGPUShaderStage>(JsPropI64(ctx, e, "visibility", 0));
                JSValue bufVal = JS_GetPropertyStr(ctx, e, "buffer");
                if (JS_IsObject(bufVal)) {
                    entries[i].buffer.type = ParseBufBindType(JsPropStr(ctx, bufVal, "type", "uniform"));
                    entries[i].buffer.hasDynamicOffset = JsPropBool(ctx, bufVal, "hasDynamicOffset", false) ? 1u : 0u;
                    entries[i].buffer.minBindingSize = static_cast<uint64_t>(std::max<int64_t>(0, JsPropI64(ctx, bufVal, "minBindingSize", 0)));
                }
                JS_FreeValue(ctx, bufVal);
                JSValue sampVal = JS_GetPropertyStr(ctx, e, "sampler");
                if (JS_IsObject(sampVal)) entries[i].sampler.type = ParseSamplerBindType(JsPropStr(ctx, sampVal, "type", "filtering"));
                JS_FreeValue(ctx, sampVal);
                JSValue texVal = JS_GetPropertyStr(ctx, e, "texture");
                if (JS_IsObject(texVal)) {
                    entries[i].texture.sampleType = ParseSampleType(JsPropStr(ctx, texVal, "sampleType", "float"));
                    const WGPUTextureViewDimension vd = ParseViewDimension(JsPropStr(ctx, texVal, "viewDimension", "2d"));
                    entries[i].texture.viewDimension = (vd == WGPUTextureViewDimension_Undefined) ? WGPUTextureViewDimension_2D : vd;
                    entries[i].texture.multisampled = JsPropBool(ctx, texVal, "multisampled", false) ? 1u : 0u;
                }
                JS_FreeValue(ctx, texVal);
                JSValue stVal = JS_GetPropertyStr(ctx, e, "storageTexture");
                if (JS_IsObject(stVal)) {
                    entries[i].storageTexture.access = ParseStorageAccess(JsPropStr(ctx, stVal, "access", "write-only"));
                    entries[i].storageTexture.format = ParseTexFormat(JsPropStr(ctx, stVal, "format", "rgba8unorm"));
                    const WGPUTextureViewDimension vd = ParseViewDimension(JsPropStr(ctx, stVal, "viewDimension", "2d"));
                    entries[i].storageTexture.viewDimension = (vd == WGPUTextureViewDimension_Undefined) ? WGPUTextureViewDimension_2D : vd;
                }
                JS_FreeValue(ctx, stVal);
                JS_FreeValue(ctx, e);
            }
        }
        JS_FreeValue(ctx, entriesVal);
        WGPUBindGroupLayoutDescriptor d = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        d.entryCount = entries.size();
        d.entries = entries.empty() ? nullptr : entries.data();
        WGPUBindGroupLayout bgl = wgpuDeviceCreateBindGroupLayout(b->m_Impl->Device, &d);
        if (!bgl) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->BindGroupLayouts[id] = bgl;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuCreatePipelineLayout", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        JSValue bglsVal = JS_GetPropertyStr(ctx, argv[0], "bindGroupLayouts");
        std::vector<WGPUBindGroupLayout> bgls;
        if (JS_IsArrayCtx(ctx, bglsVal)) {
            uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, bglsVal, "length", 0)));
            for (uint32_t i = 0; i < n; ++i) {
                JSValue el = JS_GetPropertyUint32(ctx, bglsVal, i);
                auto it = b->m_Impl->BindGroupLayouts.find(ExtractGpuId(ctx, el));
                if (it != b->m_Impl->BindGroupLayouts.end()) bgls.push_back(it->second);
                JS_FreeValue(ctx, el);
            }
        }
        JS_FreeValue(ctx, bglsVal);
        WGPUPipelineLayoutDescriptor d = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        d.bindGroupLayoutCount = bgls.size();
        d.bindGroupLayouts = bgls.empty() ? nullptr : bgls.data();
        WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(b->m_Impl->Device, &d);
        if (!pl) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->PipelineLayouts[id] = pl;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuCreateBindGroup", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        JSValue layoutVal = JS_GetPropertyStr(ctx, argv[0], "layout");
        auto lit = b->m_Impl->BindGroupLayouts.find(ExtractGpuId(ctx, layoutVal));
        JS_FreeValue(ctx, layoutVal);
        if (lit == b->m_Impl->BindGroupLayouts.end()) return JS_NULL;

        JSValue entriesVal = JS_GetPropertyStr(ctx, argv[0], "entries");
        std::vector<WGPUBindGroupEntry> entries;
        if (JS_IsArrayCtx(ctx, entriesVal)) {
            uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, entriesVal, "length", 0)));
            entries.resize(n, WGPU_BIND_GROUP_ENTRY_INIT);
            for (uint32_t i = 0; i < n; ++i) {
                JSValue e = JS_GetPropertyUint32(ctx, entriesVal, i);
                entries[i].binding = static_cast<uint32_t>(JsPropI64(ctx, e, "binding", 0));
                JSValue resVal = JS_GetPropertyStr(ctx, e, "resource");
                if (JS_IsObject(resVal)) {
                    JSValue bufVal = JS_GetPropertyStr(ctx, resVal, "buffer");
                    if (!JS_IsUndefined(bufVal) && !JS_IsNull(bufVal)) {
                        const uint32_t bid = ExtractGpuId(ctx, bufVal);
                        if (auto bit = b->m_Impl->Buffers.find(bid); bit != b->m_Impl->Buffers.end()) {
                            entries[i].buffer = bit->second;
                            entries[i].offset = static_cast<uint64_t>(std::max<int64_t>(0, JsPropI64(ctx, resVal, "offset", 0)));
                            const int64_t reqSz = JsPropI64(ctx, resVal, "size", -1);
                            entries[i].size = (reqSz > 0) ? static_cast<uint64_t>(reqSz) : WGPU_WHOLE_SIZE;
                        }
                    } else {
                        const uint32_t rid = ExtractGpuId(ctx, resVal);
                        if (auto vit = b->m_Impl->TextureViews.find(rid); vit != b->m_Impl->TextureViews.end())
                            entries[i].textureView = vit->second;
                        else if (auto sit = b->m_Impl->Samplers.find(rid); sit != b->m_Impl->Samplers.end())
                            entries[i].sampler = sit->second;
                    }
                    JS_FreeValue(ctx, bufVal);
                }
                JS_FreeValue(ctx, resVal);
                JS_FreeValue(ctx, e);
            }
        }
        JS_FreeValue(ctx, entriesVal);
        WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        d.layout = lit->second;
        d.entryCount = entries.size();
        d.entries = entries.empty() ? nullptr : entries.data();
        WGPUBindGroup bg = wgpuDeviceCreateBindGroup(b->m_Impl->Device, &d);
        if (!bg) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->BindGroups[id] = bg;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuCreateComputePipeline", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        WGPUComputePipelineDescriptor d = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        JSValue layoutVal = JS_GetPropertyStr(ctx, argv[0], "layout");
        if (JS_IsObject(layoutVal)) {
            if (auto pit = b->m_Impl->PipelineLayouts.find(ExtractGpuId(ctx, layoutVal)); pit != b->m_Impl->PipelineLayouts.end())
                d.layout = pit->second;
        }
        JS_FreeValue(ctx, layoutVal);

        JSValue compVal = JS_GetPropertyStr(ctx, argv[0], "compute");
        JSValue modVal = JS_GetPropertyStr(ctx, compVal, "module");
        const uint32_t compModId = ExtractGpuId(ctx, modVal);
        if (auto mit = b->m_Impl->ShaderModules.find(compModId); mit != b->m_Impl->ShaderModules.end())
            d.compute.module = mit->second;
        const std::string ep = JsPropStr(ctx, compVal, "entryPoint", "main");
        d.compute.entryPoint = ToSv(ep);
        JS_FreeValue(ctx, modVal);
        JS_FreeValue(ctx, compVal);

        const auto t0 = std::chrono::steady_clock::now();
        WGPUComputePipeline cp = wgpuDeviceCreateComputePipeline(b->m_Impl->Device, &d);
        const double compileMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!cp) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->ComputePipelines[id] = cp;
        const auto hIt = b->m_Impl->ShaderModuleHashes.find(compModId);
        const uint64_t compHash = (hIt != b->m_Impl->ShaderModuleHashes.end()) ? hIt->second : 0u;
        const std::string pkey = "c:" + ep + ":" + NativeWebGpuBridge::Impl::HashHex(compHash);
        b->m_Impl->RecordPipelineCompiled(true, pkey, compileMs);
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuComputePipelineGetBindGroupLayout", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 2) return JS_NULL;
        auto pit = b->m_Impl->ComputePipelines.find(ExtractGpuId(ctx, argv[0]));
        if (pit == b->m_Impl->ComputePipelines.end()) return JS_NULL;
        uint32_t idx = 0; JS_ToUint32(ctx, &idx, argv[1]);
        WGPUBindGroupLayout bgl = wgpuComputePipelineGetBindGroupLayout(pit->second, idx);
        if (!bgl) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->BindGroupLayouts[id] = bgl;
        return MakeGpuHandle(ctx, id);
    }, 2);

    addC("__luciaWgpuCreateRenderPipeline", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        WGPURenderPipelineDescriptor d = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;

        JSValue layoutVal = JS_GetPropertyStr(ctx, argv[0], "layout");
        if (JS_IsObject(layoutVal)) {
            if (auto pit = b->m_Impl->PipelineLayouts.find(ExtractGpuId(ctx, layoutVal)); pit != b->m_Impl->PipelineLayouts.end())
                d.layout = pit->second;
        }
        JS_FreeValue(ctx, layoutVal);

        JSValue vertVal = JS_GetPropertyStr(ctx, argv[0], "vertex");
        JSValue vmodVal = JS_GetPropertyStr(ctx, vertVal, "module");
        const uint32_t vertModId = ExtractGpuId(ctx, vmodVal);
        if (auto mit = b->m_Impl->ShaderModules.find(vertModId); mit != b->m_Impl->ShaderModules.end())
            d.vertex.module = mit->second;
        JS_FreeValue(ctx, vmodVal);
        const std::string vep = JsPropStr(ctx, vertVal, "entryPoint", "main");
        d.vertex.entryPoint = ToSv(vep);

        std::vector<WGPUVertexBufferLayout> vbufs;
        std::vector<std::vector<WGPUVertexAttribute>> vattrsStorage;
        JSValue bufsVal = JS_GetPropertyStr(ctx, vertVal, "buffers");
        if (JS_IsArrayCtx(ctx, bufsVal)) {
            uint32_t bn = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, bufsVal, "length", 0)));
            vbufs.resize(bn, WGPU_VERTEX_BUFFER_LAYOUT_INIT);
            vattrsStorage.resize(bn);
            for (uint32_t i = 0; i < bn; ++i) {
                JSValue bv = JS_GetPropertyUint32(ctx, bufsVal, i);
                if (!JS_IsObject(bv)) {
                    vbufs[i].stepMode = WGPUVertexStepMode_Undefined;
                    JS_FreeValue(ctx, bv);
                    continue;
                }
                vbufs[i].arrayStride = static_cast<uint64_t>(std::max<int64_t>(0, JsPropI64(ctx, bv, "arrayStride", 0)));
                vbufs[i].stepMode = (JsPropStr(ctx, bv, "stepMode", "vertex") == "instance") ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
                JSValue avs = JS_GetPropertyStr(ctx, bv, "attributes");
                if (JS_IsArrayCtx(ctx, avs)) {
                    uint32_t an = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, avs, "length", 0)));
                    vattrsStorage[i].resize(an, WGPU_VERTEX_ATTRIBUTE_INIT);
                    for (uint32_t j = 0; j < an; ++j) {
                        JSValue a = JS_GetPropertyUint32(ctx, avs, j);
                        vattrsStorage[i][j].format = ParseVertexFormat(JsPropStr(ctx, a, "format", "float32x3"));
                        vattrsStorage[i][j].offset = static_cast<uint64_t>(std::max<int64_t>(0, JsPropI64(ctx, a, "offset", 0)));
                        vattrsStorage[i][j].shaderLocation = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, a, "shaderLocation", 0)));
                        JS_FreeValue(ctx, a);
                    }
                    vbufs[i].attributeCount = vattrsStorage[i].size();
                    vbufs[i].attributes = vattrsStorage[i].data();
                }
                JS_FreeValue(ctx, avs);
                JS_FreeValue(ctx, bv);
            }
        }
        JS_FreeValue(ctx, bufsVal);
        JS_FreeValue(ctx, vertVal);
        d.vertex.bufferCount = vbufs.size();
        d.vertex.buffers = vbufs.empty() ? nullptr : vbufs.data();

        JSValue primVal = JS_GetPropertyStr(ctx, argv[0], "primitive");
        if (JS_IsObject(primVal)) {
            d.primitive.topology = ParseTopology(JsPropStr(ctx, primVal, "topology", "triangle-list"));
            if (JsHasProp(ctx, primVal, "stripIndexFormat")) {
                const std::string sif = JsPropStr(ctx, primVal, "stripIndexFormat");
                d.primitive.stripIndexFormat = (sif == "uint16") ? WGPUIndexFormat_Uint16 :
                                               ((sif == "uint32") ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Undefined);
            }
            const std::string ff = JsPropStr(ctx, primVal, "frontFace", "ccw");
            d.primitive.frontFace = (ff == "cw") ? WGPUFrontFace_CW : WGPUFrontFace_CCW;
            const std::string cull = JsPropStr(ctx, primVal, "cullMode", "none");
            d.primitive.cullMode = (cull == "back") ? WGPUCullMode_Back : ((cull == "front") ? WGPUCullMode_Front : WGPUCullMode_None);
        }
        JS_FreeValue(ctx, primVal);

        JSValue msVal = JS_GetPropertyStr(ctx, argv[0], "multisample");
        if (JS_IsObject(msVal)) {
            d.multisample.count = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, msVal, "count", 1)));
            if (JsHasProp(ctx, msVal, "mask"))
                d.multisample.mask = static_cast<uint32_t>(JsPropI64(ctx, msVal, "mask", 0xFFFFFFFF));
            d.multisample.alphaToCoverageEnabled = JsPropBool(ctx, msVal, "alphaToCoverageEnabled", false) ? 1u : 0u;
        }
        JS_FreeValue(ctx, msVal);

        WGPUDepthStencilState dss = WGPU_DEPTH_STENCIL_STATE_INIT;
        JSValue dsVal = JS_GetPropertyStr(ctx, argv[0], "depthStencil");
        if (JS_IsObject(dsVal)) {
            dss.format = ParseTexFormat(JsPropStr(ctx, dsVal, "format", "depth24plus"));
            if (JsHasProp(ctx, dsVal, "depthWriteEnabled"))
                dss.depthWriteEnabled = JsPropBool(ctx, dsVal, "depthWriteEnabled", false) ? WGPUOptionalBool_True : WGPUOptionalBool_False;
            if (JsHasProp(ctx, dsVal, "depthCompare"))
                dss.depthCompare = ParseCompare(JsPropStr(ctx, dsVal, "depthCompare", "less"));
            ParseStencilFace(ctx, dsVal, "stencilFront", dss.stencilFront);
            ParseStencilFace(ctx, dsVal, "stencilBack", dss.stencilBack);
            if (JsHasProp(ctx, dsVal, "stencilReadMask"))
                dss.stencilReadMask = static_cast<uint32_t>(JsPropI64(ctx, dsVal, "stencilReadMask", 0xFFFFFFFF));
            if (JsHasProp(ctx, dsVal, "stencilWriteMask"))
                dss.stencilWriteMask = static_cast<uint32_t>(JsPropI64(ctx, dsVal, "stencilWriteMask", 0xFFFFFFFF));
            dss.depthBias = static_cast<int32_t>(JsPropI64(ctx, dsVal, "depthBias", 0));
            dss.depthBiasSlopeScale = static_cast<float>(JsPropF64(ctx, dsVal, "depthBiasSlopeScale", 0.0));
            dss.depthBiasClamp = static_cast<float>(JsPropF64(ctx, dsVal, "depthBiasClamp", 0.0));
            d.depthStencil = &dss;
        }
        JS_FreeValue(ctx, dsVal);

        WGPUFragmentState frag = WGPU_FRAGMENT_STATE_INIT;
        std::string fep = "main";
        std::vector<WGPUColorTargetState> cts;
        std::vector<WGPUBlendState> blends;
        uint32_t fragModId = 0u;
        JSValue fragVal = JS_GetPropertyStr(ctx, argv[0], "fragment");
        if (JS_IsObject(fragVal)) {
            JSValue fmodVal = JS_GetPropertyStr(ctx, fragVal, "module");
            fragModId = ExtractGpuId(ctx, fmodVal);
            if (auto mit = b->m_Impl->ShaderModules.find(fragModId); mit != b->m_Impl->ShaderModules.end())
                frag.module = mit->second;
            JS_FreeValue(ctx, fmodVal);
            fep = JsPropStr(ctx, fragVal, "entryPoint", "main");
            frag.entryPoint = ToSv(fep);
            JSValue targs = JS_GetPropertyStr(ctx, fragVal, "targets");
            if (JS_IsArrayCtx(ctx, targs)) {
                uint32_t tn = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, targs, "length", 0)));
                cts.resize(tn, WGPU_COLOR_TARGET_STATE_INIT);
                blends.resize(tn, WGPU_BLEND_STATE_INIT);
                for (uint32_t i = 0; i < tn; ++i) {
                    JSValue t = JS_GetPropertyUint32(ctx, targs, i);
                    if (!JS_IsObject(t)) {
                        cts[i].format = WGPUTextureFormat_Undefined;
                        JS_FreeValue(ctx, t);
                        continue;
                    }
                    cts[i].format = ParseTexFormat(JsPropStr(ctx, t, "format", "rgba8unorm"));
                    if (JsHasProp(ctx, t, "writeMask"))
                        cts[i].writeMask = static_cast<WGPUColorWriteMask>(JsPropI64(ctx, t, "writeMask", WGPUColorWriteMask_All));
                    JSValue blendVal = JS_GetPropertyStr(ctx, t, "blend");
                    if (JS_IsObject(blendVal)) {
                        JSValue bc = JS_GetPropertyStr(ctx, blendVal, "color");
                        if (JS_IsObject(bc)) {
                            blends[i].color.operation = ParseBlendOp(JsPropStr(ctx, bc, "operation", "add"));
                            blends[i].color.srcFactor = ParseBlendFactor(JsPropStr(ctx, bc, "srcFactor", "one"));
                            blends[i].color.dstFactor = ParseBlendFactor(JsPropStr(ctx, bc, "dstFactor", "zero"));
                        }
                        JS_FreeValue(ctx, bc);
                        JSValue ba = JS_GetPropertyStr(ctx, blendVal, "alpha");
                        if (JS_IsObject(ba)) {
                            blends[i].alpha.operation = ParseBlendOp(JsPropStr(ctx, ba, "operation", "add"));
                            blends[i].alpha.srcFactor = ParseBlendFactor(JsPropStr(ctx, ba, "srcFactor", "one"));
                            blends[i].alpha.dstFactor = ParseBlendFactor(JsPropStr(ctx, ba, "dstFactor", "zero"));
                        }
                        JS_FreeValue(ctx, ba);
                        cts[i].blend = &blends[i];
                    }
                    JS_FreeValue(ctx, blendVal);
                    JS_FreeValue(ctx, t);
                }
            }
            JS_FreeValue(ctx, targs);
            frag.targetCount = cts.size();
            frag.targets = cts.empty() ? nullptr : cts.data();
            d.fragment = &frag;
        }
        JS_FreeValue(ctx, fragVal);

        const auto t0 = std::chrono::steady_clock::now();
        WGPURenderPipeline rp = wgpuDeviceCreateRenderPipeline(b->m_Impl->Device, &d);
        const double compileMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!rp) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->RenderPipelines[id] = rp;
        const auto vHashIt = b->m_Impl->ShaderModuleHashes.find(vertModId);
        const auto fHashIt = b->m_Impl->ShaderModuleHashes.find(fragModId);
        const uint64_t vHash = (vHashIt != b->m_Impl->ShaderModuleHashes.end()) ? vHashIt->second : 0u;
        const uint64_t fHash = (fHashIt != b->m_Impl->ShaderModuleHashes.end()) ? fHashIt->second : 0u;
        const std::string pkey = "r:" + vep + ":" + NativeWebGpuBridge::Impl::HashHex(vHash) + ":" +
                                 fep + ":" + NativeWebGpuBridge::Impl::HashHex(fHash);
        b->m_Impl->RecordPipelineCompiled(false, pkey, compileMs);
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuRenderPipelineGetBindGroupLayout", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 2) return JS_NULL;
        auto pit = b->m_Impl->RenderPipelines.find(ExtractGpuId(ctx, argv[0]));
        if (pit == b->m_Impl->RenderPipelines.end()) return JS_NULL;
        uint32_t idx = 0; JS_ToUint32(ctx, &idx, argv[1]);
        WGPUBindGroupLayout bgl = wgpuRenderPipelineGetBindGroupLayout(pit->second, idx);
        if (!bgl) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->BindGroupLayouts[id] = bgl;
        return MakeGpuHandle(ctx, id);
    }, 2);

    addC("__luciaWgpuCreateQuerySet", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1) return JS_NULL;
        WGPUQuerySetDescriptor qd = WGPU_QUERY_SET_DESCRIPTOR_INIT;
        qd.type = (JsPropStr(ctx, argv[0], "type", "occlusion") == "timestamp") ? WGPUQueryType_Timestamp : WGPUQueryType_Occlusion;
        qd.count = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[0], "count", 1)));
        WGPUQuerySet qs = wgpuDeviceCreateQuerySet(b->m_Impl->Device, &qd);
        if (!qs) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->QuerySets[id] = qs;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuDestroyQuerySet", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 1) {
            const uint32_t id = ExtractGpuId(ctx, argv[0]);
            if (auto it = b->m_Impl->QuerySets.find(id); it != b->m_Impl->QuerySets.end()) {
                if (it->second) wgpuQuerySetRelease(it->second);
                b->m_Impl->QuerySets.erase(it);
            }
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuCreateCommandEncoder", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device) return JS_NULL;
        WGPUCommandEncoderDescriptor ed = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(b->m_Impl->Device, &ed);
        if (!enc) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->Encoders[id] = enc;
        return MakeGpuHandle(ctx, id);
    }, 0);

    addC("__luciaWgpuBeginRenderPass", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 2) return JS_NULL;
        auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
        if (eit == b->m_Impl->Encoders.end()) return JS_NULL;
        std::vector<WGPURenderPassColorAttachment> cas;
        JSValue caVal = JS_GetPropertyStr(ctx, argv[1], "colorAttachments");
        if (JS_IsArrayCtx(ctx, caVal)) {
            uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, caVal, "length", 0)));
            cas.resize(n, WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT);
            for (uint32_t i = 0; i < n; ++i) {
                JSValue c = JS_GetPropertyUint32(ctx, caVal, i);
                if (!JS_IsObject(c)) {
                    JS_FreeValue(ctx, c);
                    continue;
                }
                JSValue vw = JS_GetPropertyStr(ctx, c, "view");
                if (auto vit = b->m_Impl->TextureViews.find(ExtractGpuId(ctx, vw)); vit != b->m_Impl->TextureViews.end())
                    cas[i].view = vit->second;
                JS_FreeValue(ctx, vw);
                JSValue rv = JS_GetPropertyStr(ctx, c, "resolveTarget");
                if (!JS_IsUndefined(rv) && !JS_IsNull(rv)) {
                    if (auto rvit = b->m_Impl->TextureViews.find(ExtractGpuId(ctx, rv)); rvit != b->m_Impl->TextureViews.end())
                        cas[i].resolveTarget = rvit->second;
                }
                JS_FreeValue(ctx, rv);
                cas[i].loadOp = ParseLoadOp(JsPropStr(ctx, c, "loadOp", "clear"));
                if (cas[i].loadOp == WGPULoadOp_Undefined) cas[i].loadOp = WGPULoadOp_Clear;
                cas[i].storeOp = ParseStoreOp(JsPropStr(ctx, c, "storeOp", "store"));
                if (cas[i].storeOp == WGPUStoreOp_Undefined) cas[i].storeOp = WGPUStoreOp_Store;
                JSValue cv = JS_GetPropertyStr(ctx, c, "clearValue");
                if (JS_IsArrayCtx(ctx, cv)) {
                    JSValue v0 = JS_GetPropertyUint32(ctx, cv, 0);
                    JSValue v1 = JS_GetPropertyUint32(ctx, cv, 1);
                    JSValue v2 = JS_GetPropertyUint32(ctx, cv, 2);
                    JSValue v3 = JS_GetPropertyUint32(ctx, cv, 3);
                    JS_ToFloat64(ctx, &cas[i].clearValue.r, v0);
                    JS_ToFloat64(ctx, &cas[i].clearValue.g, v1);
                    JS_ToFloat64(ctx, &cas[i].clearValue.b, v2);
                    JS_ToFloat64(ctx, &cas[i].clearValue.a, v3);
                    JS_FreeValue(ctx, v0); JS_FreeValue(ctx, v1); JS_FreeValue(ctx, v2); JS_FreeValue(ctx, v3);
                } else if (JS_IsObject(cv)) {
                    cas[i].clearValue = {JsPropF64(ctx, cv, "r"), JsPropF64(ctx, cv, "g"), JsPropF64(ctx, cv, "b"), JsPropF64(ctx, cv, "a", 1.0)};
                }
                JS_FreeValue(ctx, cv);
                JS_FreeValue(ctx, c);
            }
        }
        JS_FreeValue(ctx, caVal);

        WGPURenderPassDescriptor rpd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        rpd.colorAttachmentCount = cas.size();
        rpd.colorAttachments = cas.empty() ? nullptr : cas.data();

        WGPURenderPassDepthStencilAttachment dsa = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        JSValue dsVal = JS_GetPropertyStr(ctx, argv[1], "depthStencilAttachment");
        if (JS_IsObject(dsVal)) {
            JSValue dvw = JS_GetPropertyStr(ctx, dsVal, "view");
            if (auto vit = b->m_Impl->TextureViews.find(ExtractGpuId(ctx, dvw)); vit != b->m_Impl->TextureViews.end())
                dsa.view = vit->second;
            JS_FreeValue(ctx, dvw);
            dsa.depthReadOnly = JsPropBool(ctx, dsVal, "depthReadOnly", false) ? 1u : 0u;
            if (!dsa.depthReadOnly) {
                dsa.depthLoadOp = JsHasProp(ctx, dsVal, "depthLoadOp")
                    ? ParseLoadOp(JsPropStr(ctx, dsVal, "depthLoadOp", "clear"))
                    : WGPULoadOp_Clear;
                dsa.depthStoreOp = JsHasProp(ctx, dsVal, "depthStoreOp")
                    ? ParseStoreOp(JsPropStr(ctx, dsVal, "depthStoreOp", "store"))
                    : WGPUStoreOp_Store;
                dsa.depthClearValue = static_cast<float>(JsPropF64(ctx, dsVal, "depthClearValue", 1.0));
            }
            dsa.stencilReadOnly = JsPropBool(ctx, dsVal, "stencilReadOnly", false) ? 1u : 0u;
            if (!dsa.stencilReadOnly && (JsHasProp(ctx, dsVal, "stencilLoadOp") || JsHasProp(ctx, dsVal, "stencilStoreOp"))) {
                dsa.stencilLoadOp = ParseLoadOp(JsPropStr(ctx, dsVal, "stencilLoadOp", "clear"));
                dsa.stencilStoreOp = ParseStoreOp(JsPropStr(ctx, dsVal, "stencilStoreOp", "store"));
                dsa.stencilClearValue = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, dsVal, "stencilClearValue", 0)));
            }
            rpd.depthStencilAttachment = &dsa;
        }
        JS_FreeValue(ctx, dsVal);

        JSValue oqVal = JS_GetPropertyStr(ctx, argv[1], "occlusionQuerySet");
        if (JS_IsObject(oqVal)) {
            if (auto qit = b->m_Impl->QuerySets.find(ExtractGpuId(ctx, oqVal)); qit != b->m_Impl->QuerySets.end())
                rpd.occlusionQuerySet = qit->second;
        }
        JS_FreeValue(ctx, oqVal);

        WGPURenderPassEncoder rpe = wgpuCommandEncoderBeginRenderPass(eit->second, &rpd);
        if (!rpe) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->RenderPasses[id] = rpe;
        return MakeGpuHandle(ctx, id);
    }, 2);

    addC("__luciaWgpuRpSetPipeline", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            auto pit = b->m_Impl->RenderPipelines.find(ExtractGpuId(ctx, argv[1]));
            if (rpit != b->m_Impl->RenderPasses.end() && pit != b->m_Impl->RenderPipelines.end())
                wgpuRenderPassEncoderSetPipeline(rpit->second, pit->second);
        }
        return JS_UNDEFINED;
    }, 2);

    addC("__luciaWgpuRpSetBindGroup", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t idx = 0; JS_ToUint32(ctx, &idx, argv[1]);
            WGPUBindGroup bg = nullptr;
            if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2])) {
                if (auto bgit = b->m_Impl->BindGroups.find(ExtractGpuId(ctx, argv[2])); bgit != b->m_Impl->BindGroups.end())
                    bg = bgit->second;
            }
            std::vector<uint32_t> dyn;
            if (argc >= 4)
                ParseDynOffsets(ctx, argv[3], dyn);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderSetBindGroup(rpit->second, idx, bg, dyn.size(), dyn.empty() ? nullptr : dyn.data());
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuRpSetVertexBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t slot = 0; JS_ToUint32(ctx, &slot, argv[1]);
            WGPUBuffer buf = nullptr;
            if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2])) {
                if (auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[2])); bit != b->m_Impl->Buffers.end())
                    buf = bit->second;
            }
            int64_t off = 0, sz = -1;
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToInt64(ctx, &off, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToInt64(ctx, &sz, argv[4]);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderSetVertexBuffer(rpit->second, slot, buf, static_cast<uint64_t>(std::max<int64_t>(0, off)),
                                                   sz >= 0 ? static_cast<uint64_t>(sz) : WGPU_WHOLE_SIZE);
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRpSetIndexBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[1]));
            WGPUIndexFormat fmt = WGPUIndexFormat_Uint16;
            if (const char* s = JS_ToCString(ctx, argv[2])) {
                if (std::string_view(s) == "uint32") fmt = WGPUIndexFormat_Uint32;
                JS_FreeCString(ctx, s);
            }
            int64_t off = 0, sz = -1;
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToInt64(ctx, &off, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToInt64(ctx, &sz, argv[4]);
            if (rpit != b->m_Impl->RenderPasses.end() && bit != b->m_Impl->Buffers.end())
                wgpuRenderPassEncoderSetIndexBuffer(rpit->second, bit->second, fmt,
                                                  static_cast<uint64_t>(std::max<int64_t>(0, off)),
                                                  sz >= 0 ? static_cast<uint64_t>(sz) : WGPU_WHOLE_SIZE);
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRpSetViewport", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 7) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            double x = 0, y = 0, w = 1, h = 1, md = 0, xd = 1;
            JS_ToFloat64(ctx, &x, argv[1]); JS_ToFloat64(ctx, &y, argv[2]);
            JS_ToFloat64(ctx, &w, argv[3]); JS_ToFloat64(ctx, &h, argv[4]);
            JS_ToFloat64(ctx, &md, argv[5]); JS_ToFloat64(ctx, &xd, argv[6]);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderSetViewport(rpit->second, static_cast<float>(x), static_cast<float>(y),
                                               static_cast<float>(w), static_cast<float>(h),
                                               static_cast<float>(md), static_cast<float>(xd));
        }
        return JS_UNDEFINED;
    }, 7);

    addC("__luciaWgpuRpSetScissorRect", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 5) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t x = 0, y = 0, w = 1, h = 1;
            JS_ToUint32(ctx, &x, argv[1]); JS_ToUint32(ctx, &y, argv[2]);
            JS_ToUint32(ctx, &w, argv[3]); JS_ToUint32(ctx, &h, argv[4]);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderSetScissorRect(rpit->second, x, y, w, h);
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRpSetStencilRef", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t r = 0; JS_ToUint32(ctx, &r, argv[1]);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderSetStencilReference(rpit->second, r);
        }
        return JS_UNDEFINED;
    }, 2);

    addC("__luciaWgpuRpDraw", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t vc = 0, ic = 1, fv = 0, fi = 0;
            JS_ToUint32(ctx, &vc, argv[1]);
            if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToUint32(ctx, &ic, argv[2]);
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToUint32(ctx, &fv, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToUint32(ctx, &fi, argv[4]);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderDraw(rpit->second, vc, ic, fv, fi);
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRpDrawIndexed", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t idxc = 0, instc = 1, fi = 0, finst = 0; int32_t bv = 0;
            JS_ToUint32(ctx, &idxc, argv[1]);
            if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToUint32(ctx, &instc, argv[2]);
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToUint32(ctx, &fi, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToInt32(ctx, &bv, argv[4]);
            if (argc >= 6 && !JS_IsUndefined(argv[5])) JS_ToUint32(ctx, &finst, argv[5]);
            if (rpit != b->m_Impl->RenderPasses.end())
                wgpuRenderPassEncoderDrawIndexed(rpit->second, idxc, instc, fi, bv, finst);
        }
        return JS_UNDEFINED;
    }, 6);

    addC("__luciaWgpuRpDrawIndirect", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 4) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[1]));
            int64_t off = 0; JS_ToInt64(ctx, &off, argv[2]);
            const bool indexed = JS_ToBool(ctx, argv[3]) > 0;
            if (rpit != b->m_Impl->RenderPasses.end() && bit != b->m_Impl->Buffers.end()) {
                if (indexed) wgpuRenderPassEncoderDrawIndexedIndirect(rpit->second, bit->second, static_cast<uint64_t>(off));
                else wgpuRenderPassEncoderDrawIndirect(rpit->second, bit->second, static_cast<uint64_t>(off));
            }
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuRpOcclusion", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            if (rpit != b->m_Impl->RenderPasses.end()) {
                int32_t qIdx = -1; JS_ToInt32(ctx, &qIdx, argv[1]);
                if (qIdx >= 0) wgpuRenderPassEncoderBeginOcclusionQuery(rpit->second, static_cast<uint32_t>(qIdx));
                else wgpuRenderPassEncoderEndOcclusionQuery(rpit->second);
            }
        }
        return JS_UNDEFINED;
    }, 2);

    addC("__luciaWgpuRpEnd", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 1) {
            const uint32_t id = ExtractGpuId(ctx, argv[0]);
            auto it = b->m_Impl->RenderPasses.find(id);
            if (it != b->m_Impl->RenderPasses.end()) { wgpuRenderPassEncoderEnd(it->second); wgpuRenderPassEncoderRelease(it->second); b->m_Impl->RenderPasses.erase(it); }
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuBeginComputePass", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1) return JS_NULL;
        auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
        if (eit == b->m_Impl->Encoders.end()) return JS_NULL;
        WGPUComputePassDescriptor cpd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
        WGPUComputePassEncoder cpe = wgpuCommandEncoderBeginComputePass(eit->second, &cpd);
        if (!cpe) return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->ComputePasses[id] = cpe;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuCpSetPipeline", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto cpit = b->m_Impl->ComputePasses.find(ExtractGpuId(ctx, argv[0]));
            auto pit = b->m_Impl->ComputePipelines.find(ExtractGpuId(ctx, argv[1]));
            if (cpit != b->m_Impl->ComputePasses.end() && pit != b->m_Impl->ComputePipelines.end())
                wgpuComputePassEncoderSetPipeline(cpit->second, pit->second);
        }
        return JS_UNDEFINED;
    }, 2);

    addC("__luciaWgpuCpSetBindGroup", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3) {
            auto cpit = b->m_Impl->ComputePasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t idx = 0; JS_ToUint32(ctx, &idx, argv[1]);
            auto bgit = b->m_Impl->BindGroups.find(ExtractGpuId(ctx, argv[2]));
            if (cpit != b->m_Impl->ComputePasses.end() && bgit != b->m_Impl->BindGroups.end())
                wgpuComputePassEncoderSetBindGroup(cpit->second, idx, bgit->second, 0, nullptr);
        }
        return JS_UNDEFINED;
    }, 3);

    addC("__luciaWgpuCpDispatch", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto cpit = b->m_Impl->ComputePasses.find(ExtractGpuId(ctx, argv[0]));
            uint32_t x = 1, y = 1, z = 1;
            JS_ToUint32(ctx, &x, argv[1]);
            if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToUint32(ctx, &y, argv[2]);
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToUint32(ctx, &z, argv[3]);
            if (cpit != b->m_Impl->ComputePasses.end()) wgpuComputePassEncoderDispatchWorkgroups(cpit->second, x, y, z);
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuCpDispatchIndirect", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3) {
            auto cpit = b->m_Impl->ComputePasses.find(ExtractGpuId(ctx, argv[0]));
            auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[1]));
            int64_t off = 0; JS_ToInt64(ctx, &off, argv[2]);
            if (cpit != b->m_Impl->ComputePasses.end() && bit != b->m_Impl->Buffers.end())
                wgpuComputePassEncoderDispatchWorkgroupsIndirect(cpit->second, bit->second, static_cast<uint64_t>(off));
        }
        return JS_UNDEFINED;
    }, 3);

    addC("__luciaWgpuCpEnd", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 1) {
            const uint32_t id = ExtractGpuId(ctx, argv[0]);
            auto it = b->m_Impl->ComputePasses.find(id);
            if (it != b->m_Impl->ComputePasses.end()) { wgpuComputePassEncoderEnd(it->second); wgpuComputePassEncoderRelease(it->second); b->m_Impl->ComputePasses.erase(it); }
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuCopyBufferToBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 6) {
            auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
            auto sit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[1]));
            auto dit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[3]));
            int64_t so = 0, doff = 0, sz = 0;
            JS_ToInt64(ctx, &so, argv[2]); JS_ToInt64(ctx, &doff, argv[4]); JS_ToInt64(ctx, &sz, argv[5]);
            if (eit != b->m_Impl->Encoders.end() && sit != b->m_Impl->Buffers.end() && dit != b->m_Impl->Buffers.end())
                wgpuCommandEncoderCopyBufferToBuffer(eit->second, sit->second, static_cast<uint64_t>(so), dit->second, static_cast<uint64_t>(doff), static_cast<uint64_t>(sz));
        }
        return JS_UNDEFINED;
    }, 6);

    addC("__luciaWgpuCopyTextureToTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 4) {
            auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
            if (eit != b->m_Impl->Encoders.end()) {
                WGPUTexelCopyTextureInfo src = ParseTexCopyTarget(ctx, argv[1], b->m_Impl->Textures);
                WGPUTexelCopyTextureInfo dst = ParseTexCopyTarget(ctx, argv[2], b->m_Impl->Textures);
                WGPUExtent3D sz = ParseExtent3D(ctx, argv[3]);
                if (src.texture && dst.texture)
                    wgpuCommandEncoderCopyTextureToTexture(eit->second, &src, &dst, &sz);
            }
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuCopyBufferToTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 4) {
            auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
            if (eit != b->m_Impl->Encoders.end() && JS_IsObject(argv[1])) {
                JSValue bufVal = JS_GetPropertyStr(ctx, argv[1], "buffer");
                auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, bufVal));
                JS_FreeValue(ctx, bufVal);
                WGPUTexelCopyTextureInfo dst = ParseTexCopyTarget(ctx, argv[2], b->m_Impl->Textures);
                WGPUExtent3D sz = ParseExtent3D(ctx, argv[3]);
                if (bit != b->m_Impl->Buffers.end() && dst.texture) {
                    WGPUTexelCopyBufferInfo src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
                    src.buffer = bit->second;
                    src.layout.offset = static_cast<uint64_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[1], "offset", 0)));
                    src.layout.bytesPerRow = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[1], "bytesPerRow", 0)));
                    src.layout.rowsPerImage = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[1], "rowsPerImage", sz.height)));
                    wgpuCommandEncoderCopyBufferToTexture(eit->second, &src, &dst, &sz);
                }
            }
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuCopyTextureToBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 4) {
            auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
            if (eit != b->m_Impl->Encoders.end() && JS_IsObject(argv[2])) {
                WGPUTexelCopyTextureInfo src = ParseTexCopyTarget(ctx, argv[1], b->m_Impl->Textures);
                JSValue bufVal = JS_GetPropertyStr(ctx, argv[2], "buffer");
                auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, bufVal));
                JS_FreeValue(ctx, bufVal);
                WGPUExtent3D sz = ParseExtent3D(ctx, argv[3]);
                if (src.texture && bit != b->m_Impl->Buffers.end()) {
                    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
                    dst.buffer = bit->second;
                    dst.layout.offset = static_cast<uint64_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[2], "offset", 0)));
                    dst.layout.bytesPerRow = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[2], "bytesPerRow", 0)));
                    dst.layout.rowsPerImage = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[2], "rowsPerImage", sz.height)));
                    wgpuCommandEncoderCopyTextureToBuffer(eit->second, &src, &dst, &sz);
                }
            }
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuClearBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2) {
            auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
            const uint32_t bid = ExtractGpuId(ctx, argv[1]);
            auto bit = b->m_Impl->Buffers.find(bid);
            if (eit != b->m_Impl->Encoders.end() && bit != b->m_Impl->Buffers.end()) {
                int64_t off = 0, sz = static_cast<int64_t>(b->m_Impl->BufferMeta[bid].first);
                if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToInt64(ctx, &off, argv[2]);
                if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToInt64(ctx, &sz, argv[3]);
                wgpuCommandEncoderClearBuffer(eit->second, bit->second, static_cast<uint64_t>(std::max<int64_t>(0, off)),
                                             static_cast<uint64_t>(std::max<int64_t>(0, sz)));
            }
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuResolveQuerySet", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 6) {
            auto eit = b->m_Impl->Encoders.find(ExtractGpuId(ctx, argv[0]));
            auto qit = b->m_Impl->QuerySets.find(ExtractGpuId(ctx, argv[1]));
            auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[4]));
            uint32_t fq = 0, qc = 0; int64_t doff = 0;
            JS_ToUint32(ctx, &fq, argv[2]); JS_ToUint32(ctx, &qc, argv[3]); JS_ToInt64(ctx, &doff, argv[5]);
            if (eit != b->m_Impl->Encoders.end() && qit != b->m_Impl->QuerySets.end() && bit != b->m_Impl->Buffers.end())
                wgpuCommandEncoderResolveQuerySet(eit->second, qit->second, fq, qc, bit->second, static_cast<uint64_t>(doff));
        }
        return JS_UNDEFINED;
    }, 6);

    addC("__luciaWgpuEncoderFinish", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1) return JS_NULL;
        const uint32_t id = ExtractGpuId(ctx, argv[0]);
        auto it = b->m_Impl->Encoders.find(id);
        if (it == b->m_Impl->Encoders.end()) return JS_NULL;
        WGPUCommandBufferDescriptor cbd = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
        WGPUCommandBuffer cb = wgpuCommandEncoderFinish(it->second, &cbd);
        wgpuCommandEncoderRelease(it->second);
        b->m_Impl->Encoders.erase(it);
        if (!cb) return JS_NULL;
        const uint32_t cbid = b->m_Impl->NextId++;
        b->m_Impl->CommandBuffers[cbid] = cb;
        return MakeGpuHandle(ctx, cbid);
    }, 1);

    addC("__luciaWgpuQueueWriteBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Queue || argc < 3) return JS_UNDEFINED;
        auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[0]));
        if (bit == b->m_Impl->Buffers.end()) return JS_UNDEFINED;
        int64_t bufOff = 0, dataOff = 0, sz = 0; bool hasLen = false;
        JS_ToInt64(ctx, &bufOff, argv[1]);
        if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToInt64(ctx, &dataOff, argv[3]);
        if (argc >= 5 && !JS_IsUndefined(argv[4])) { JS_ToInt64(ctx, &sz, argv[4]); hasLen = true; }
        std::vector<uint8_t> bytes;
        if (ExtractRawBytes(ctx, argv[2], static_cast<size_t>(std::max<int64_t>(0, dataOff)),
                            static_cast<size_t>(std::max<int64_t>(0, sz)), hasLen, bytes) && !bytes.empty())
            wgpuQueueWriteBuffer(b->m_Impl->Queue, bit->second, static_cast<uint64_t>(bufOff), bytes.data(), bytes.size());
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuQueueWriteTexture", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Queue || argc < 4) return JS_UNDEFINED;
        WGPUTexelCopyTextureInfo dst = ParseTexCopyTarget(ctx, argv[0], b->m_Impl->Textures);
        if (!dst.texture) return JS_UNDEFINED;
        std::vector<uint8_t> bytes;
        if (!ExtractRawBytes(ctx, argv[1], 0, 0, false, bytes) || bytes.empty()) return JS_UNDEFINED;
        WGPUExtent3D sz = ParseExtent3D(ctx, argv[3]);
        WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        const size_t offset = static_cast<size_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[2], "offset", 0)));
        if (offset >= bytes.size()) return JS_UNDEFINED;
        layout.offset = 0u;
        const uint32_t defaultBpr = sz.width * 4u;
        layout.bytesPerRow = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[2], "bytesPerRow", defaultBpr)));
        layout.rowsPerImage = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[2], "rowsPerImage", sz.height)));
        wgpuQueueWriteTexture(b->m_Impl->Queue, &dst, bytes.data() + offset, bytes.size() - offset, &layout, &sz);
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuQueueCopyExternalImage", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Queue || argc < 3 || !JS_IsObject(argv[0])) return JS_UNDEFINED;
        WGPUTexelCopyTextureInfo dst = ParseTexCopyTarget(ctx, argv[1], b->m_Impl->Textures);
        if (!dst.texture) return JS_UNDEFINED;
        JSValue srcNode = JS_GetPropertyStr(ctx, argv[0], "source");
        if (!JS_IsObject(srcNode)) { JS_FreeValue(ctx, srcNode); return JS_UNDEFINED; }
        const uint32_t srcW = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, srcNode, "width", 0)));
        const uint32_t srcH = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, srcNode, "height", 0)));
        JSValue pxVal = JS_GetPropertyStr(ctx, srcNode, "__luciaRgba");
        if (JS_IsUndefined(pxVal) || JS_IsNull(pxVal)) { JS_FreeValue(ctx, pxVal); pxVal = JS_GetPropertyStr(ctx, srcNode, "data"); }
        std::vector<uint8_t> rgba;
        const bool hasPx = ExtractRawBytes(ctx, pxVal, 0, 0, false, rgba);
        JS_FreeValue(ctx, pxVal);
        JS_FreeValue(ctx, srcNode);
        if (!hasPx || rgba.empty() || srcW == 0u || srcH == 0u) return JS_UNDEFINED;

        WGPUExtent3D sz = ParseExtent3D(ctx, argv[2]);
        const uint32_t copyW = std::min(srcW, sz.width);
        const uint32_t copyH = std::min(srcH, sz.height);
        const bool flipY = JsPropBool(ctx, argv[0], "flipY", false);
        const uint32_t rowBytes = copyW * 4u;
        std::vector<uint8_t> packed(static_cast<size_t>(rowBytes) * copyH);
        for (uint32_t y = 0; y < copyH; ++y) {
            const uint32_t sy = flipY ? (copyH - 1u - y) : y;
            if ((static_cast<size_t>(sy) * srcW + copyW) * 4u <= rgba.size())
                std::memcpy(packed.data() + static_cast<size_t>(y) * rowBytes, rgba.data() + static_cast<size_t>(sy) * srcW * 4u, rowBytes);
        }
        WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        layout.bytesPerRow = rowBytes;
        layout.rowsPerImage = copyH;
        WGPUExtent3D copySz{copyW, copyH, 1u};
        wgpuQueueWriteTexture(b->m_Impl->Queue, &dst, packed.data(), packed.size(), &layout, &copySz);
        return JS_UNDEFINED;
    }, 3);

    addC("__luciaWgpuQueueSubmit", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Queue || argc < 1 || !JS_IsArrayCtx(ctx, argv[0])) return JS_UNDEFINED;
        std::vector<WGPUCommandBuffer> cbs;
        std::vector<uint32_t> ids;
        const uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[0], "length", 0)));
        for (uint32_t i = 0; i < n; ++i) {
            JSValue el = JS_GetPropertyUint32(ctx, argv[0], i);
            const uint32_t id = ExtractGpuId(ctx, el);
            auto it = b->m_Impl->CommandBuffers.find(id);
            if (it != b->m_Impl->CommandBuffers.end()) { cbs.push_back(it->second); ids.push_back(id); }
            JS_FreeValue(ctx, el);
        }
        if (!cbs.empty())
        {
            b->m_Impl->LastSubmissionIndex = wgpuQueueSubmitForIndex(b->m_Impl->Queue, cbs.size(), cbs.data());
            b->m_Impl->HasSubmissionIndex = true;
        }
        for (uint32_t id : ids) {
            if (auto it = b->m_Impl->CommandBuffers.find(id); it != b->m_Impl->CommandBuffers.end()) {
                wgpuCommandBufferRelease(it->second);
                b->m_Impl->CommandBuffers.erase(it);
            }
        }
        if (b->m_Impl->CanvasAcquiredSinceSubmit) {
            b->m_Impl->CanvasAcquiredSinceSubmit = false;
            if (b->m_Impl->CanZeroCopyPresent()) {
                b->m_Impl->ZeroCopyFrameReady = true;
                b->m_Impl->FrameDirty = true;
            } else {
                b->m_Impl->ZeroCopyFrameReady = false;
                b->m_Impl->FrameDirty = !b->m_Impl->EnqueueCanvasReadback();
            }
        }
        return JS_UNDEFINED;
    }, 1);

    addC("__luciaWgpuQueueOnSubmittedWorkDone", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || !b->m_Impl->Queue)
            return JS_UNDEFINED;
        struct WorkWait
        {
            bool Done = false;
        } wait;
        WGPUQueueWorkDoneCallbackInfo wci = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
        wci.mode = WGPUCallbackMode_AllowSpontaneous;
        wci.userdata1 = &wait;
        wci.callback = [](WGPUQueueWorkDoneStatus, WGPUStringView, void* ud1, void*) {
            static_cast<WorkWait*>(ud1)->Done = true;
        };
        wgpuQueueOnSubmittedWorkDone(b->m_Impl->Queue, wci);
        for (int pass = 0; pass < 8 && !wait.Done; ++pass)
            wgpuDevicePoll(b->m_Impl->Device, 1, nullptr);
        return JS_UNDEFINED;
    }, 0);

    addC("__luciaWgpuCreateRenderBundleEncoder", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || !b->m_Impl->Device || argc < 1 || !JS_IsObject(argv[0]))
            return JS_NULL;
        std::vector<WGPUTextureFormat> colorFormats;
        JSValue cfVal = JS_GetPropertyStr(ctx, argv[0], "colorFormats");
        if (JS_IsArrayCtx(ctx, cfVal))
        {
            const uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, cfVal, "length", 0)));
            colorFormats.reserve(n);
            for (uint32_t i = 0; i < n; ++i)
            {
                JSValue el = JS_GetPropertyUint32(ctx, cfVal, i);
                WGPUTextureFormat fmt = WGPUTextureFormat_Undefined;
                if (!JS_IsNull(el) && !JS_IsUndefined(el))
                {
                    if (const char* s = JS_ToCString(ctx, el))
                    {
                        fmt = ParseTexFormat(s);
                        JS_FreeCString(ctx, s);
                    }
                }
                colorFormats.push_back(fmt);
                JS_FreeValue(ctx, el);
            }
        }
        JS_FreeValue(ctx, cfVal);

        WGPURenderBundleEncoderDescriptor desc = WGPU_RENDER_BUNDLE_ENCODER_DESCRIPTOR_INIT;
        desc.colorFormatCount = colorFormats.size();
        desc.colorFormats = colorFormats.empty() ? nullptr : colorFormats.data();
        if (JsHasProp(ctx, argv[0], "depthStencilFormat"))
            desc.depthStencilFormat = ParseTexFormat(JsPropStr(ctx, argv[0], "depthStencilFormat"));
        desc.sampleCount = static_cast<uint32_t>(std::max<int64_t>(1, JsPropI64(ctx, argv[0], "sampleCount", 1)));
        desc.depthReadOnly = JsPropBool(ctx, argv[0], "depthReadOnly", false) ? 1u : 0u;
        desc.stencilReadOnly = JsPropBool(ctx, argv[0], "stencilReadOnly", false) ? 1u : 0u;

        WGPURenderBundleEncoder rbe = wgpuDeviceCreateRenderBundleEncoder(b->m_Impl->Device, &desc);
        if (!rbe)
            return JS_NULL;
        const uint32_t id = b->m_Impl->NextId++;
        b->m_Impl->RenderBundleEncoders[id] = rbe;
        return MakeGpuHandle(ctx, id);
    }, 1);

    addC("__luciaWgpuRbSetPipeline", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2)
        {
            auto rbit = b->m_Impl->RenderBundleEncoders.find(ExtractGpuId(ctx, argv[0]));
            auto pit = b->m_Impl->RenderPipelines.find(ExtractGpuId(ctx, argv[1]));
            if (rbit != b->m_Impl->RenderBundleEncoders.end() && pit != b->m_Impl->RenderPipelines.end())
                wgpuRenderBundleEncoderSetPipeline(rbit->second, pit->second);
        }
        return JS_UNDEFINED;
    }, 2);

    addC("__luciaWgpuRbSetBindGroup", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3)
        {
            auto rbit = b->m_Impl->RenderBundleEncoders.find(ExtractGpuId(ctx, argv[0]));
            uint32_t idx = 0;
            JS_ToUint32(ctx, &idx, argv[1]);
            WGPUBindGroup bg = nullptr;
            if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2]))
            {
                if (auto bgit = b->m_Impl->BindGroups.find(ExtractGpuId(ctx, argv[2])); bgit != b->m_Impl->BindGroups.end())
                    bg = bgit->second;
            }
            std::vector<uint32_t> dyn;
            if (argc >= 4)
                ParseDynOffsets(ctx, argv[3], dyn);
            if (rbit != b->m_Impl->RenderBundleEncoders.end())
                wgpuRenderBundleEncoderSetBindGroup(rbit->second, idx, bg, dyn.size(), dyn.empty() ? nullptr : dyn.data());
        }
        return JS_UNDEFINED;
    }, 4);

    addC("__luciaWgpuRbSetVertexBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3)
        {
            auto rbit = b->m_Impl->RenderBundleEncoders.find(ExtractGpuId(ctx, argv[0]));
            uint32_t slot = 0;
            JS_ToUint32(ctx, &slot, argv[1]);
            WGPUBuffer buf = nullptr;
            if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2]))
            {
                if (auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[2])); bit != b->m_Impl->Buffers.end())
                    buf = bit->second;
            }
            int64_t off = 0;
            int64_t sz = -1;
            if (argc >= 4 && !JS_IsUndefined(argv[3]))
                JS_ToInt64(ctx, &off, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4]))
                JS_ToInt64(ctx, &sz, argv[4]);
            if (rbit != b->m_Impl->RenderBundleEncoders.end())
            {
                wgpuRenderBundleEncoderSetVertexBuffer(rbit->second, slot, buf,
                                                       static_cast<uint64_t>(std::max<int64_t>(0, off)),
                                                       sz >= 0 ? static_cast<uint64_t>(sz) : WGPU_WHOLE_SIZE);
            }
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRbSetIndexBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 3)
        {
            auto rbit = b->m_Impl->RenderBundleEncoders.find(ExtractGpuId(ctx, argv[0]));
            auto bit = b->m_Impl->Buffers.find(ExtractGpuId(ctx, argv[1]));
            WGPUIndexFormat fmt = WGPUIndexFormat_Uint16;
            if (const char* s = JS_ToCString(ctx, argv[2]))
            {
                if (std::string_view(s) == "uint32")
                    fmt = WGPUIndexFormat_Uint32;
                JS_FreeCString(ctx, s);
            }
            int64_t off = 0;
            int64_t sz = -1;
            if (argc >= 4 && !JS_IsUndefined(argv[3]))
                JS_ToInt64(ctx, &off, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4]))
                JS_ToInt64(ctx, &sz, argv[4]);
            if (rbit != b->m_Impl->RenderBundleEncoders.end() && bit != b->m_Impl->Buffers.end())
            {
                wgpuRenderBundleEncoderSetIndexBuffer(rbit->second, bit->second, fmt,
                                                      static_cast<uint64_t>(std::max<int64_t>(0, off)),
                                                      sz >= 0 ? static_cast<uint64_t>(sz) : WGPU_WHOLE_SIZE);
            }
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRbDraw", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2)
        {
            auto rbit = b->m_Impl->RenderBundleEncoders.find(ExtractGpuId(ctx, argv[0]));
            uint32_t vc = 0;
            uint32_t ic = 1;
            uint32_t fv = 0;
            uint32_t fi = 0;
            JS_ToUint32(ctx, &vc, argv[1]);
            if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToUint32(ctx, &ic, argv[2]);
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToUint32(ctx, &fv, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToUint32(ctx, &fi, argv[4]);
            if (rbit != b->m_Impl->RenderBundleEncoders.end())
                wgpuRenderBundleEncoderDraw(rbit->second, vc, ic, fv, fi);
        }
        return JS_UNDEFINED;
    }, 5);

    addC("__luciaWgpuRbDrawIndexed", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2)
        {
            auto rbit = b->m_Impl->RenderBundleEncoders.find(ExtractGpuId(ctx, argv[0]));
            uint32_t idxc = 0;
            uint32_t instc = 1;
            uint32_t fi = 0;
            uint32_t finst = 0;
            int32_t bv = 0;
            JS_ToUint32(ctx, &idxc, argv[1]);
            if (argc >= 3 && !JS_IsUndefined(argv[2])) JS_ToUint32(ctx, &instc, argv[2]);
            if (argc >= 4 && !JS_IsUndefined(argv[3])) JS_ToUint32(ctx, &fi, argv[3]);
            if (argc >= 5 && !JS_IsUndefined(argv[4])) JS_ToInt32(ctx, &bv, argv[4]);
            if (argc >= 6 && !JS_IsUndefined(argv[5])) JS_ToUint32(ctx, &finst, argv[5]);
            if (rbit != b->m_Impl->RenderBundleEncoders.end())
                wgpuRenderBundleEncoderDrawIndexed(rbit->second, idxc, instc, fi, bv, finst);
        }
        return JS_UNDEFINED;
    }, 6);

    addC("__luciaWgpuRbFinish", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1)
            return JS_NULL;
        const uint32_t id = ExtractGpuId(ctx, argv[0]);
        auto it = b->m_Impl->RenderBundleEncoders.find(id);
        if (it == b->m_Impl->RenderBundleEncoders.end())
            return JS_NULL;
        WGPURenderBundleDescriptor desc = WGPU_RENDER_BUNDLE_DESCRIPTOR_INIT;
        WGPURenderBundle rb = wgpuRenderBundleEncoderFinish(it->second, &desc);
        wgpuRenderBundleEncoderRelease(it->second);
        b->m_Impl->RenderBundleEncoders.erase(it);
        if (!rb)
            return JS_NULL;
        const uint32_t rbid = b->m_Impl->NextId++;
        b->m_Impl->RenderBundles[rbid] = rb;
        return MakeGpuHandle(ctx, rbid);
    }, 1);

    addC("__luciaWgpuRpExecuteBundles", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (b && b->m_Impl && argc >= 2 && JS_IsArrayCtx(ctx, argv[1]))
        {
            auto rpit = b->m_Impl->RenderPasses.find(ExtractGpuId(ctx, argv[0]));
            if (rpit != b->m_Impl->RenderPasses.end())
            {
                std::vector<WGPURenderBundle> bundles;
                const uint32_t n = static_cast<uint32_t>(std::max<int64_t>(0, JsPropI64(ctx, argv[1], "length", 0)));
                bundles.reserve(n);
                for (uint32_t i = 0; i < n; ++i)
                {
                    JSValue el = JS_GetPropertyUint32(ctx, argv[1], i);
                    const uint32_t bid = ExtractGpuId(ctx, el);
                    if (auto bit = b->m_Impl->RenderBundles.find(bid); bit != b->m_Impl->RenderBundles.end() && bit->second)
                        bundles.push_back(bit->second);
                    JS_FreeValue(ctx, el);
                }
                if (!bundles.empty())
                    wgpuRenderPassEncoderExecuteBundles(rpit->second, bundles.size(), bundles.data());
            }
        }
        return JS_UNDEFINED;
    }, 2);
    addC("__luciaWgpuGetPipelineTelemetry", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        const WebGpuPipelineTelemetry t = b ? b->GetPipelineTelemetry() : WebGpuPipelineTelemetry{};
        JSValue out = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, out, "shaderModules", JS_NewInt64(ctx, static_cast<int64_t>(t.ShaderModules)));
        JS_SetPropertyStr(ctx, out, "renderPipelines", JS_NewInt64(ctx, static_cast<int64_t>(t.RenderPipelines)));
        JS_SetPropertyStr(ctx, out, "computePipelines", JS_NewInt64(ctx, static_cast<int64_t>(t.ComputePipelines)));
        JS_SetPropertyStr(ctx, out, "firstPipelinesMs", JS_NewFloat64(ctx, t.FirstPipelinesMs));
        JS_SetPropertyStr(ctx, out, "totalCompileMs", JS_NewFloat64(ctx, t.TotalCompileMs));
        JS_SetPropertyStr(ctx, out, "cacheHits", JS_NewInt64(ctx, static_cast<int64_t>(t.CacheHits)));
        JS_SetPropertyStr(ctx, out, "cacheDirectory", JS_NewString(ctx, t.CacheDirectory.c_str()));
        return out;
    }, 0);

    addC("__luciaWgpuStreamOpen", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1 || !JS_IsStringCtx(ctx, argv[0]))
            return JS_NULL;
        const char* rawPath = JS_ToCString(ctx, argv[0]);
        if (!rawPath)
            return JS_NULL;
        std::filesystem::path requested(rawPath);
        JS_FreeCString(ctx, rawPath);

        std::error_code ec;
        std::filesystem::path resolved = requested;
        if (!b->m_Impl->StreamingRootDir.empty())
        {
            const std::filesystem::path rootCanon = std::filesystem::weakly_canonical(b->m_Impl->StreamingRootDir, ec);
            if (ec)
                return JS_NULL;
            if (requested.is_relative())
                resolved = std::filesystem::weakly_canonical(rootCanon / requested, ec);
            else
                resolved = std::filesystem::weakly_canonical(requested, ec);
            if (ec)
                return JS_NULL;
            const auto [rootEnd, unused] = std::mismatch(rootCanon.begin(), rootCanon.end(), resolved.begin(), resolved.end());
            (void)unused;
            if (rootEnd != rootCanon.end())
                return JS_NULL;
        }
        else
        {
            resolved = std::filesystem::weakly_canonical(requested, ec);
            if (ec)
                return JS_NULL;
        }

        if (!std::filesystem::is_regular_file(resolved, ec) || ec)
            return JS_NULL;
        const uint64_t size = std::filesystem::file_size(resolved, ec);
        if (ec)
            return JS_NULL;

        const uint32_t streamId = b->m_Impl->NextStreamId++;
        b->m_Impl->OpenStreams[streamId] = NativeWebGpuBridge::Impl::StreamHandle{resolved, size};

        JSValue out = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, out, "id", JS_NewUint32(ctx, streamId));
        JS_SetPropertyStr(ctx, out, "size", JS_NewInt64(ctx, static_cast<int64_t>(size)));
        JS_SetPropertyStr(ctx, out, "path", JS_NewString(ctx, resolved.string().c_str()));
        return out;
    }, 1);

    addC("__luciaWgpuStreamClose", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1)
            return JS_FALSE;
        uint32_t streamId = 0;
        JS_ToUint32(ctx, &streamId, argv[0]);
        return JS_NewBool(ctx, b->m_Impl->OpenStreams.erase(streamId) > 0u);
    }, 1);

    addC("__luciaWgpuStreamReadToBuffer", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 5)
            return JS_NewUint32(ctx, 0u);
        uint32_t streamId = 0;
        int64_t dstOffset = 0;
        int64_t fileOffset = 0;
        int64_t byteLength = 0;
        JS_ToUint32(ctx, &streamId, argv[0]);
        const uint32_t bufferId = ExtractGpuId(ctx, argv[1]);
        JS_ToInt64(ctx, &dstOffset, argv[2]);
        JS_ToInt64(ctx, &fileOffset, argv[3]);
        JS_ToInt64(ctx, &byteLength, argv[4]);

        const auto sit = b->m_Impl->OpenStreams.find(streamId);
        if (sit == b->m_Impl->OpenStreams.end() || bufferId == 0u || dstOffset < 0 || fileOffset < 0 || byteLength <= 0)
            return JS_NewUint32(ctx, 0u);
        const auto& handle = sit->second;
        if (static_cast<uint64_t>(fileOffset) >= handle.FileSize)
            return JS_NewUint32(ctx, 0u);
        const uint64_t clampedLen = std::min<uint64_t>(
            static_cast<uint64_t>(byteLength),
            handle.FileSize - static_cast<uint64_t>(fileOffset));

        const uint32_t opId = b->m_Impl->NextStreamOpId++;
        NativeWebGpuBridge::Impl::StreamOp op{};
        op.BufferId = bufferId;
        op.DstOffset = static_cast<uint64_t>(dstOffset);
        const std::filesystem::path filePath = handle.Path;
        auto cancelledFlag = op.Cancelled;

        op.Future = std::async(std::launch::async, [filePath, fileOffset, clampedLen, cancelledFlag]() {
            NativeWebGpuBridge::Impl::StreamReadResult res{};
            if (cancelledFlag->load(std::memory_order_relaxed))
            {
                res.Cancelled = true;
                return res;
            }
            const auto t0 = std::chrono::steady_clock::now();
            std::ifstream file(filePath, std::ios::binary);
            if (!file.is_open())
            {
                res.Error = "Failed to open streaming file";
                return res;
            }
            file.seekg(static_cast<std::streamoff>(fileOffset), std::ios::beg);
            if (!file.good())
            {
                res.Error = "Seek failed in streaming file";
                return res;
            }
            res.Data.resize(static_cast<size_t>(clampedLen));
            constexpr size_t kChunkBytes = 256u * 1024u;
            size_t totalRead = 0u;
            while (totalRead < res.Data.size())
            {
                if (cancelledFlag->load(std::memory_order_relaxed))
                {
                    res.Cancelled = true;
                    res.Data.clear();
                    return res;
                }
                const size_t chunk = std::min(kChunkBytes, res.Data.size() - totalRead);
                file.read(reinterpret_cast<char*>(res.Data.data() + totalRead), static_cast<std::streamsize>(chunk));
                const std::streamsize got = file.gcount();
                if (got <= 0)
                    break;
                totalRead += static_cast<size_t>(got);
            }
            res.Data.resize(totalRead);
            res.IoMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            res.Ok = (totalRead == static_cast<size_t>(clampedLen));
            if (!res.Ok && res.Error.empty())
                res.Error = "Short read in streaming file";
            return res;
        });

        b->m_Impl->PendingStreamOps.emplace(opId, std::move(op));
        ++b->m_Impl->StreamTotalOps;
        return JS_NewUint32(ctx, opId);
    }, 5);

    addC("__luciaWgpuStreamCancel", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        if (!b || !b->m_Impl || argc < 1)
            return JS_FALSE;
        uint32_t opId = 0;
        JS_ToUint32(ctx, &opId, argv[0]);
        auto it = b->m_Impl->PendingStreamOps.find(opId);
        if (it == b->m_Impl->PendingStreamOps.end())
            return JS_FALSE;
        it->second.Cancelled->store(true, std::memory_order_relaxed);
        return JS_NewBool(ctx, true);
    }, 1);

    addC("__luciaWgpuStreamTake", [](JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        JSValue out = JS_NewObject(ctx);
        if (!b || !b->m_Impl || argc < 1)
        {
            JS_SetPropertyStr(ctx, out, "ok", JS_FALSE);
            JS_SetPropertyStr(ctx, out, "cancelled", JS_FALSE);
            JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, "Invalid streaming handle"));
            return out;
        }
        uint32_t opId = 0;
        JS_ToUint32(ctx, &opId, argv[0]);
        auto it = b->m_Impl->PendingStreamOps.find(opId);
        if (it == b->m_Impl->PendingStreamOps.end())
        {
            JS_SetPropertyStr(ctx, out, "ok", JS_FALSE);
            JS_SetPropertyStr(ctx, out, "cancelled", JS_FALSE);
            JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, "Unknown streaming op"));
            return out;
        }

        NativeWebGpuBridge::Impl::StreamOp op = std::move(it->second);
        b->m_Impl->PendingStreamOps.erase(it);
        NativeWebGpuBridge::Impl::StreamReadResult res = op.Future.valid() ? op.Future.get()
                                                                           : NativeWebGpuBridge::Impl::StreamReadResult{};
        if (op.Cancelled->load(std::memory_order_relaxed))
            res.Cancelled = true;

        double uploadMs = 0.0;
        uint64_t bytesRead = 0u;
        bool ok = false;
        std::string error = res.Error;

        if (res.Cancelled)
        {
            ++b->m_Impl->StreamCancelledOps;
        }
        else if (res.Ok)
        {
            bytesRead = static_cast<uint64_t>(res.Data.size());
            b->m_Impl->StreamTotalIoMs += res.IoMs;
            auto bit = b->m_Impl->Buffers.find(op.BufferId);
            if (b->m_Impl->Queue && bit != b->m_Impl->Buffers.end() && bit->second)
            {
                const auto u0 = std::chrono::steady_clock::now();
                wgpuQueueWriteBuffer(b->m_Impl->Queue, bit->second, op.DstOffset, res.Data.data(), res.Data.size());
                uploadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - u0).count();
                b->m_Impl->StreamTotalUploadMs += uploadMs;
                b->m_Impl->StreamTotalBytes += bytesRead;
                ok = true;
            }
            else
            {
                error = "Target GPUBuffer is no longer valid";
            }
        }

        JS_SetPropertyStr(ctx, out, "ok", JS_NewBool(ctx, ok));
        JS_SetPropertyStr(ctx, out, "cancelled", JS_NewBool(ctx, res.Cancelled));
        JS_SetPropertyStr(ctx, out, "bytesRead", JS_NewInt64(ctx, static_cast<int64_t>(bytesRead)));
        JS_SetPropertyStr(ctx, out, "ioMs", JS_NewFloat64(ctx, res.IoMs));
        JS_SetPropertyStr(ctx, out, "uploadMs", JS_NewFloat64(ctx, uploadMs));
        JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, error.c_str()));
        return out;
    }, 1);

    addC("__luciaWgpuStreamTimes", [](JSContext* ctx, JSValueConst, int, JSValueConst*) -> JSValue {
        NativeWebGpuBridge* b = LookupWebGpuBridge(ctx);
        JSValue out = JS_NewObject(ctx);
        const auto* im = b ? b->m_Impl : nullptr;
        JS_SetPropertyStr(ctx, out, "totalOps", JS_NewInt64(ctx, static_cast<int64_t>(im ? im->StreamTotalOps : 0u)));
        JS_SetPropertyStr(ctx, out, "cancelledOps", JS_NewInt64(ctx, static_cast<int64_t>(im ? im->StreamCancelledOps : 0u)));
        JS_SetPropertyStr(ctx, out, "totalBytes", JS_NewInt64(ctx, static_cast<int64_t>(im ? im->StreamTotalBytes : 0u)));
        JS_SetPropertyStr(ctx, out, "totalIoMs", JS_NewFloat64(ctx, im ? im->StreamTotalIoMs : 0.0));
        JS_SetPropertyStr(ctx, out, "totalUploadMs", JS_NewFloat64(ctx, im ? im->StreamTotalUploadMs : 0.0));
        return out;
    }, 0);
#endif

    if (m_Impl)
    {
        m_Impl->PipelineCacheDir = m_PipelineCacheDir;
        m_Impl->StreamingRootDir = m_StreamingRootDir;
    }

    JS_FreeValue(m_Context, global);

    const char* wgpuScript = R"JS(
(function(g) {
    g.GPUBufferUsage = { MAP_READ: 0x0001, MAP_WRITE: 0x0002, COPY_SRC: 0x0004, COPY_DST: 0x0008, INDEX: 0x0010, VERTEX: 0x0020, UNIFORM: 0x0040, STORAGE: 0x0080, INDIRECT: 0x0100, QUERY_RESOLVE: 0x0200 };
    g.GPUTextureUsage = { COPY_SRC: 0x01, COPY_DST: 0x02, TEXTURE_BINDING: 0x04, STORAGE_BINDING: 0x08, RENDER_ATTACHMENT: 0x10 };
    g.GPUShaderStage = { VERTEX: 0x1, FRAGMENT: 0x2, COMPUTE: 0x4 };
    g.GPUMapMode = { READ: 0x0001, WRITE: 0x0002 };
    g.GPUColorWrite = { RED: 0x1, GREEN: 0x2, BLUE: 0x4, ALPHA: 0x8, ALL: 0xF };
    g.GPUQueryType = { OCCLUSION: 'occlusion', TIMESTAMP: 'timestamp' };

    if (typeof g.__luciaWgpuInitAdapter !== 'function') return;

    const wgpuTypes = [
        'GPUBuffer', 'GPUTexture', 'GPUTextureView', 'GPUSampler', 'GPUShaderModule',
        'GPUBindGroup', 'GPUBindGroupLayout', 'GPUPipelineLayout', 'GPURenderPipeline',
        'GPUComputePipeline', 'GPUDevice', 'GPUAdapter', 'GPUCommandEncoder',
        'GPUCommandBuffer', 'GPURenderBundleEncoder', 'GPURenderBundle', 'GPUQuerySet',
        'GPUValidationError', 'GPUOutOfMemoryError', 'GPUInternalError',
    ];
    for (const name of wgpuTypes) {
        if (typeof g[name] !== 'function') {
            g[name] = function(msg) { this.message = msg || ''; };
        }
    }

    function withProto(h, ctor) {
        if (h && typeof h === 'object' && ctor && ctor.prototype) {
            Object.setPrototypeOf(h, ctor.prototype);
        }
        return h;
    }

    function wrapBuffer(h) {
        if (!h) return null;
        return withProto(Object.assign(h, {
            getMappedRange(off, sz) { return __luciaWgpuBufferGetMappedRange(h, off, sz); },
            unmap() { __luciaWgpuBufferUnmap(h); },
            async mapAsync(mode, off, sz) {
                if (!__luciaWgpuBufferMapSync(h, mode, off, sz)) throw new Error('GPUBuffer.mapAsync failed');
            },
            destroy() { __luciaWgpuDestroyBuffer(h); },
        }), g.GPUBuffer);
    }

    function wrapTexture(h) {
        if (!h) return null;
        return withProto(Object.assign(h, {
            createView(desc) { return withProto(__luciaWgpuCreateTextureView(h, desc || {}), g.GPUTextureView); },
            destroy() { __luciaWgpuDestroyTexture(h); },
        }), g.GPUTexture);
    }

    function wrapQuerySet(h) {
        if (!h) return null;
        return withProto(Object.assign(h, { destroy() { __luciaWgpuDestroyQuerySet(h); } }), g.GPUQuerySet);
    }

    function wrapRenderPipeline(h) {
        if (!h) return null;
        return withProto(Object.assign(h, {
            getBindGroupLayout(idx) { return withProto(__luciaWgpuRenderPipelineGetBindGroupLayout(h, idx | 0), g.GPUBindGroupLayout); },
        }), g.GPURenderPipeline);
    }

    function wrapComputePipeline(h) {
        if (!h) return null;
        return withProto(Object.assign(h, {
            getBindGroupLayout(idx) { return withProto(__luciaWgpuComputePipelineGetBindGroupLayout(h, idx | 0), g.GPUBindGroupLayout); },
        }), g.GPUComputePipeline);
    }

    const gpuDevice = {
        features: new Set(),
        limits: {
            maxTextureDimension1D: 8192, maxTextureDimension2D: 8192, maxTextureDimension3D: 2048,
            maxTextureArrayLayers: 256, maxBindGroups: 4, maxBindingsPerBindGroup: 1000,
            maxUniformBufferBindingSize: 65536, maxStorageBufferBindingSize: 134217728,
            minUniformBufferOffsetAlignment: 256, minStorageBufferOffsetAlignment: 256,
            maxVertexBuffers: 8, maxVertexAttributes: 16, maxVertexBufferArrayStride: 2048,
            maxInterStageShaderVariables: 16, maxColorAttachments: 8, maxSampledTexturesPerShaderStage: 16,
            maxSamplersPerShaderStage: 16, maxStorageBuffersPerShaderStage: 8, maxUniformBuffersPerShaderStage: 12,
        },
        lost: new Promise(() => {}),
        _listeners: Object.create(null),
        addEventListener(type, fn) {
            if (!type || typeof fn !== 'function') return;
            const k = String(type);
            if (!this._listeners[k]) this._listeners[k] = [];
            if (!this._listeners[k].includes(fn)) this._listeners[k].push(fn);
        },
        removeEventListener(type, fn) {
            const list = this._listeners[String(type)];
            if (!list) return;
            const i = list.indexOf(fn);
            if (i >= 0) list.splice(i, 1);
        },
        dispatchEvent(ev) {
            if (!ev || !ev.type) return true;
            const list = (this._listeners[String(ev.type)] || []).slice();
            for (const fn of list) fn.call(this, ev);
            return true;
        },
        pushErrorScope(filter) { __luciaWgpuDevicePushErrorScope(filter || 'validation'); },
        async popErrorScope() {
            const raw = __luciaWgpuDevicePopErrorScope();
            if (!raw) return null;
            if (raw.kind === 'validation') return new g.GPUValidationError(raw.message);
            if (raw.kind === 'out-of-memory') return new g.GPUOutOfMemoryError(raw.message);
            return new g.GPUInternalError(raw.message);
        },
        createBuffer(d) { return wrapBuffer(__luciaWgpuCreateBuffer(d)); },
        createTexture(d) { return wrapTexture(__luciaWgpuCreateTexture(d)); },
        createSampler(d) { return withProto(__luciaWgpuCreateSampler(d || {}), g.GPUSampler); },
        createShaderModule(d) {
            const m = __luciaWgpuCreateShaderModule(d);
            return withProto(Object.assign(m || {}, {
                async getCompilationInfo() { return __luciaWgpuShaderGetCompilationInfo(m); },
            }), g.GPUShaderModule);
        },
        createBindGroupLayout(d) { return withProto(__luciaWgpuCreateBindGroupLayout(d), g.GPUBindGroupLayout); },
        createPipelineLayout(d) { return withProto(__luciaWgpuCreatePipelineLayout(d), g.GPUPipelineLayout); },
        createBindGroup(d) { return withProto(__luciaWgpuCreateBindGroup(d), g.GPUBindGroup); },
        createComputePipeline(d) { return wrapComputePipeline(__luciaWgpuCreateComputePipeline(d)); },
        async createComputePipelineAsync(d) { return this.createComputePipeline(d); },
        createRenderPipeline(d) { return wrapRenderPipeline(__luciaWgpuCreateRenderPipeline(d)); },
        async createRenderPipelineAsync(d) { return this.createRenderPipeline(d); },
        createQuerySet(d) { return wrapQuerySet(__luciaWgpuCreateQuerySet(d)); },
        createRenderBundleEncoder(desc) {
            const rbe = __luciaWgpuCreateRenderBundleEncoder(desc || {});
            return withProto({
                setPipeline(p) { __luciaWgpuRbSetPipeline(rbe, p); },
                setBindGroup(i, bg, dyn) { __luciaWgpuRbSetBindGroup(rbe, i, bg, dyn); },
                setVertexBuffer(s, b, o, sz) { __luciaWgpuRbSetVertexBuffer(rbe, s, b, o, sz); },
                setIndexBuffer(b, fmt, o, sz) { __luciaWgpuRbSetIndexBuffer(rbe, b, fmt, o, sz); },
                draw(vc, ic, fv, fi) { __luciaWgpuRbDraw(rbe, vc, ic, fv, fi); },
                drawIndexed(ic, instc, fi, bv, finst) { __luciaWgpuRbDrawIndexed(rbe, ic, instc, fi, bv, finst); },
                finish() { return withProto(__luciaWgpuRbFinish(rbe), g.GPURenderBundle); },
            }, g.GPURenderBundleEncoder);
        },
        importExternalTexture() { return {}; },
        createCommandEncoder() {
            const enc = __luciaWgpuCreateCommandEncoder();
            return withProto({
                beginRenderPass(desc) {
                    const rp = __luciaWgpuBeginRenderPass(enc, desc);
                    return {
                        setPipeline(p) { __luciaWgpuRpSetPipeline(rp, p); },
                        setBindGroup(i, bg, dyn) { __luciaWgpuRpSetBindGroup(rp, i, bg, dyn); },
                        setVertexBuffer(s, b, o, sz) { __luciaWgpuRpSetVertexBuffer(rp, s, b, o, sz); },
                        setIndexBuffer(b, fmt, o, sz) { __luciaWgpuRpSetIndexBuffer(rp, b, fmt, o, sz); },
                        setViewport(x, y, w, h, md, xd) { __luciaWgpuRpSetViewport(rp, x, y, w, h, md, xd); },
                        setScissorRect(x, y, w, h) { __luciaWgpuRpSetScissorRect(rp, x, y, w, h); },
                        setBlendConstant() {},
                        setStencilReference(r) { __luciaWgpuRpSetStencilRef(rp, r); },
                        beginOcclusionQuery(q) { __luciaWgpuRpOcclusion(rp, q | 0); },
                        endOcclusionQuery() { __luciaWgpuRpOcclusion(rp, -1); },
                        draw(vc, ic, fv, fi) { __luciaWgpuRpDraw(rp, vc, ic, fv, fi); },
                        drawIndexed(ic, instc, fi, bv, finst) { __luciaWgpuRpDrawIndexed(rp, ic, instc, fi, bv, finst); },
                        drawIndirect(b, o) { __luciaWgpuRpDrawIndirect(rp, b, o || 0, false); },
                        drawIndexedIndirect(b, o) { __luciaWgpuRpDrawIndirect(rp, b, o || 0, true); },
                        executeBundles(bundles) { if (Array.isArray(bundles)) __luciaWgpuRpExecuteBundles(rp, bundles); },
                        end() { __luciaWgpuRpEnd(rp); },
                    };
                },
                beginComputePass() {
                    const cp = __luciaWgpuBeginComputePass(enc);
                    return {
                        setPipeline(p) { __luciaWgpuCpSetPipeline(cp, p); },
                        setBindGroup(i, bg) { __luciaWgpuCpSetBindGroup(cp, i, bg); },
                        dispatchWorkgroups(x, y, z) { __luciaWgpuCpDispatch(cp, x, y, z); },
                        dispatchWorkgroupsIndirect(b, o) { __luciaWgpuCpDispatchIndirect(cp, b, o || 0); },
                        end() { __luciaWgpuCpEnd(cp); },
                    };
                },
                copyBufferToBuffer(s, so, d, doff, sz) { __luciaWgpuCopyBufferToBuffer(enc, s, so, d, doff, sz); },
                copyTextureToTexture(s, d, sz) { __luciaWgpuCopyTextureToTexture(enc, s, d, sz); },
                copyBufferToTexture(s, d, sz) { __luciaWgpuCopyBufferToTexture(enc, s, d, sz); },
                copyTextureToBuffer(s, d, sz) { __luciaWgpuCopyTextureToBuffer(enc, s, d, sz); },
                clearBuffer(b, o, sz) { __luciaWgpuClearBuffer(enc, b, o, sz); },
                resolveQuerySet(qs, fq, qc, dst, doff) { __luciaWgpuResolveQuerySet(enc, qs, fq, qc, dst, doff || 0); },
                finish() { return withProto(__luciaWgpuEncoderFinish(enc), g.GPUCommandBuffer); },
            }, g.GPUCommandEncoder);
        },
        queue: {
            writeBuffer(b, o, d, doff, sz) { __luciaWgpuQueueWriteBuffer(b, o, d, doff, sz); },
            writeTexture(dst, data, layout, sz) { __luciaWgpuQueueWriteTexture(dst, data, layout || {}, sz); },
            copyExternalImageToTexture(src, dst, sz) { __luciaWgpuQueueCopyExternalImage(src, dst, sz); },
            submit(cbs) { __luciaWgpuQueueSubmit(cbs); },
            async onSubmittedWorkDone() { __luciaWgpuQueueOnSubmittedWorkDone(); },
        },
        getPipelineTelemetry() {
            return (typeof __luciaWgpuGetPipelineTelemetry === 'function')
                ? __luciaWgpuGetPipelineTelemetry()
                : { shaderModules: 0, renderPipelines: 0, computePipelines: 0, firstPipelinesMs: 0, totalCompileMs: 0, cacheHits: 0, cacheDirectory: '' };
        },
        streaming: {
            open(path) {
                const h = (typeof __luciaWgpuStreamOpen === 'function') ? __luciaWgpuStreamOpen(String(path || '')) : null;
                if (!h) return null;
                return {
                    id: h.id,
                    size: h.size,
                    path: h.path,
                    readToBuffer(buf, dstOffset, fileOffset, byteLength) {
                        return __luciaWgpuStreamReadToBuffer(h.id, buf, dstOffset || 0, fileOffset || 0, byteLength || h.size);
                    },
                    close() { return __luciaWgpuStreamClose(h.id); },
                };
            },
            cancel(opId) { return (typeof __luciaWgpuStreamCancel === 'function') ? __luciaWgpuStreamCancel(opId >>> 0) : false; },
            take(opId) { return (typeof __luciaWgpuStreamTake === 'function') ? __luciaWgpuStreamTake(opId >>> 0) : { ok: false, cancelled: false, bytesRead: 0, ioMs: 0, uploadMs: 0, error: 'unavailable' }; },
            times() { return (typeof __luciaWgpuStreamTimes === 'function') ? __luciaWgpuStreamTimes() : { totalOps: 0, cancelledOps: 0, totalBytes: 0, totalIoMs: 0, totalUploadMs: 0 }; },
        },
        destroy() {},
    };

    const gpuAdapter = {
        features: new Set(),
        limits: gpuDevice.limits,
        info: { vendor: 'Lucia', architecture: 'wgpu-native', device: 'wgpu-native', description: 'wgpu-native' },
        isFallbackAdapter: false,
        async requestDevice(desc) {
            if (!__luciaWgpuInitDevice(desc || {})) throw new Error('WebGPU device creation failed');
            if (desc && Array.isArray(desc.requiredFeatures)) {
                gpuDevice.features = new Set(desc.requiredFeatures);
            } else {
                gpuDevice.features = new Set(this.features);
            }
            gpuDevice.features.add('core-features-and-limits');
            return gpuDevice;
        },
    };

    g.navigator = g.navigator || {};
    g.navigator.gpu = {
        getPreferredCanvasFormat() { return 'rgba8unorm'; },
        async requestAdapter() {
            const info = __luciaWgpuInitAdapter();
            if (!info) return null;
            gpuAdapter.features = new Set(info.features || []);
            if (info.limits) {
                Object.assign(gpuAdapter.limits, info.limits);
                Object.assign(gpuDevice.limits, info.limits);
            }
            return gpuAdapter;
        },
    };

    g.__luciaCreateWebGpuContext = function(canvas) {
        const ctxState = {
            canvas,
            _cfg: { format: 'rgba8unorm', usage: g.GPUTextureUsage.RENDER_ATTACHMENT },
            configure(cfg) { this._cfg = Object.assign({ format: 'rgba8unorm', usage: g.GPUTextureUsage.RENDER_ATTACHMENT }, cfg || {}); },
            unconfigure() {},
            getCurrentTexture() {
                const w = Math.max(1, (canvas && canvas.width) || 1);
                const h = Math.max(1, (canvas && canvas.height) || 1);
                return wrapTexture(__luciaWgpuAcquireCanvasTexture(w, h, this._cfg));
            },
        };
        return ctxState;
    };

    g.__luciaDispatchWebGpuError = function(msg) {
        const err = new g.GPUValidationError(String(msg || ''));
        gpuDevice.dispatchEvent({ type: 'uncapturederror', error: err, target: gpuDevice });
    };
})(globalThis);
)JS";

    return runtime.EvaluateScript(wgpuScript, "<webgpu-bridge>", outError);
}

void NativeWebGpuBridge::Shutdown()
{
    if (m_Context)
    {
        UnregisterWebGpuBridge(m_Context, this);
        if (!JS_IsUndefined(m_CanvasObj))
        {
            JS_FreeValue(m_Context, m_CanvasObj);
            m_CanvasObj = JS_UNDEFINED;
        }
    }
    if (m_Impl)
    {
#ifdef GE_THREEJS_HAS_WGPU
        for (auto& [opId, op] : m_Impl->PendingStreamOps)
        {
            op.Cancelled->store(true, std::memory_order_relaxed);
            if (op.Future.valid())
                op.Future.wait();
        }
        m_Impl->PendingStreamOps.clear();
        m_Impl->OpenStreams.clear();
        for (auto& [id, p] : m_Impl->RenderPasses) if (p) wgpuRenderPassEncoderRelease(p);
        for (auto& [id, p] : m_Impl->ComputePasses) if (p) wgpuComputePassEncoderRelease(p);
        for (auto& [id, rbe] : m_Impl->RenderBundleEncoders) if (rbe) wgpuRenderBundleEncoderRelease(rbe);
        for (auto& [id, rb] : m_Impl->RenderBundles) if (rb) wgpuRenderBundleRelease(rb);
        for (auto& [id, cb] : m_Impl->CommandBuffers) if (cb) wgpuCommandBufferRelease(cb);
        for (auto& [id, enc] : m_Impl->Encoders) if (enc) wgpuCommandEncoderRelease(enc);
        for (auto& [id, qs] : m_Impl->QuerySets) if (qs) wgpuQuerySetRelease(qs);
        for (auto& [id, rp] : m_Impl->RenderPipelines) if (rp) wgpuRenderPipelineRelease(rp);
        for (auto& [id, cp] : m_Impl->ComputePipelines) if (cp) wgpuComputePipelineRelease(cp);
        for (auto& [id, bg] : m_Impl->BindGroups) if (bg) wgpuBindGroupRelease(bg);
        for (auto& [id, pl] : m_Impl->PipelineLayouts) if (pl) wgpuPipelineLayoutRelease(pl);
        for (auto& [id, bgl] : m_Impl->BindGroupLayouts) if (bgl) wgpuBindGroupLayoutRelease(bgl);
        for (auto& [id, sm] : m_Impl->ShaderModules) if (sm) wgpuShaderModuleRelease(sm);
        for (auto& [id, s] : m_Impl->Samplers) if (s) wgpuSamplerRelease(s);
        for (auto& [id, v] : m_Impl->TextureViews) if (v) wgpuTextureViewRelease(v);
        for (auto& [id, t] : m_Impl->Textures) {
            if (t && t != m_Impl->CanvasTexture) wgpuTextureRelease(t);
        }
        if (m_Impl->Device)
        {
            for (int pass = 0; pass < 8; ++pass)
            {
                if (!m_Impl->ReadbackSlots[0].MapPending && !m_Impl->ReadbackSlots[1].MapPending)
                    break;
                wgpuDevicePoll(m_Impl->Device, 1, nullptr);
            }
        }
        for (int i = 0; i < 2; ++i)
        {
            auto& slot = m_Impl->ReadbackSlots[i];
            if (slot.Mapped && slot.Buffer)
                wgpuBufferUnmap(slot.Buffer);
            if (slot.Buffer)
                wgpuBufferRelease(slot.Buffer);
            slot = {};
        }
        for (auto& [id, list] : m_Impl->MappedWriteBuffers) {
            for (JSValue& ab : list) {
                if (m_Context) {
                    JS_DetachArrayBuffer(m_Context, ab);
                    JS_FreeValue(m_Context, ab);
                }
            }
        }
        m_Impl->MappedWriteBuffers.clear();
        m_Impl->BufferMapMode.clear();
        for (auto& [id, b] : m_Impl->Buffers) if (b) wgpuBufferRelease(b);
        if (m_Impl->CanvasTexture) wgpuTextureRelease(m_Impl->CanvasTexture);
        if (m_Impl->Queue) wgpuQueueRelease(m_Impl->Queue);
        if (m_Impl->Device) wgpuDeviceRelease(m_Impl->Device);
        if (m_Impl->Adapter) wgpuAdapterRelease(m_Impl->Adapter);
        if (m_Impl->Instance) wgpuInstanceRelease(m_Impl->Instance);
#endif
        m_Impl->ShaderCompilationMessages.clear();
        m_Impl->UserErrorScopes.clear();
        delete m_Impl;
        m_Impl = nullptr;
    }
    m_HasCanvasContext = false;
    m_Context = nullptr;
    m_Runtime = nullptr;
}

} // namespace GameEngine::ThreeJsRuntime
