#include "NativeAbiBridge.h"

#include "BrowserShims.h"
#include "QuickJsRuntime.h"

#include "Assets/ModelAsset.h"
#include "Engine/PageResources/PageErrors.h"
#include "Engine/PageResources/PageReflection.h"
#include "Engine/PageResources/PageRenderResources.h"
#include "Engine/PageResources/PageResourceContext.h"
#include "Engine/PageResources/PageTextures.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace GameEngine::ThreeJsRuntime
{

using PageResources::kFailed;
using PageResources::kOk;
using PageResources::PageMaterialParams;
using PageResources::PageMeshData;
using PageResources::PageTextureDesc;
using PageResources::PageTextureSampling;
using PageResources::SetLastError;

namespace
{

constexpr uint32_t kInitialHeapBytes = 16u * 1024u * 1024u;
constexpr uint32_t kHeapReservedPrefix = 16u;
constexpr uint32_t kHeapAlignment = 16u;
constexpr uint32_t kMeshBlockWords = 14u;

uint32_t AlignUp(uint32_t value, uint32_t alignment)
{
    return (value + (alignment - 1u)) & ~(alignment - 1u);
}

bool CheckedMulU64(uint64_t a, uint64_t b, uint64_t& out)
{
    if (a != 0 && b > std::numeric_limits<uint64_t>::max() / a)
        return false;
    out = a * b;
    return true;
}

} // namespace

NativeAbiBridge::~NativeAbiBridge()
{
    Shutdown();
}

NativeAbiBridge* NativeAbiBridge::FromContext(JSContext* ctx)
{
    return static_cast<NativeAbiBridge*>(JS_GetContextOpaque(ctx));
}

void NativeAbiBridge::Shutdown()
{
    if (m_Context)
    {
        if (!JS_IsUndefined(m_HeapArrayBuffer))
        {
            JS_DetachArrayBuffer(m_Context, m_HeapArrayBuffer);
            JS_FreeValue(m_Context, m_HeapArrayBuffer);
            m_HeapArrayBuffer = JS_UNDEFINED;
        }
        if (!JS_IsUndefined(m_AbiObj))
        {
            JS_FreeValue(m_Context, m_AbiObj);
            m_AbiObj = JS_UNDEFINED;
        }
        if (JS_GetContextOpaque(m_Context) == this)
            JS_SetContextOpaque(m_Context, nullptr);
    }
    m_Heap.clear();
    m_FreeBlocks.clear();
    m_Allocations.clear();
    m_ReturnStringOffset = 0;
    m_Context = nullptr;
    m_Shims = nullptr;
    m_PageContext = nullptr;
    m_TickCount = 0;
}

bool NativeAbiBridge::EnsureHeapCapacity(uint32_t neededEnd)
{
    if (neededEnd <= m_Heap.size())
        return true;

    const size_t oldSize = m_Heap.size();
    size_t newSize = oldSize > 0 ? oldSize : kInitialHeapBytes;
    while (newSize < neededEnd)
    {
        if (newSize > std::numeric_limits<uint32_t>::max() / 2u)
            return false;
        newSize *= 2u;
    }

    m_Heap.resize(newSize, 0);
    if (newSize > oldSize)
    {
        if (!m_FreeBlocks.empty() && m_FreeBlocks.back().Offset + m_FreeBlocks.back().Size == oldSize)
        {
            m_FreeBlocks.back().Size += static_cast<uint32_t>(newSize - oldSize);
        }
        else
        {
            m_FreeBlocks.push_back({static_cast<uint32_t>(oldSize), static_cast<uint32_t>(newSize - oldSize)});
        }
    }
    RefreshHeapView();
    return true;
}

void NativeAbiBridge::RefreshHeapView()
{
    if (!m_Context || JS_IsUndefined(m_AbiObj))
        return;

    if (!JS_IsUndefined(m_HeapArrayBuffer))
    {
        JS_DetachArrayBuffer(m_Context, m_HeapArrayBuffer);
        JS_FreeValue(m_Context, m_HeapArrayBuffer);
        m_HeapArrayBuffer = JS_UNDEFINED;
    }

    m_HeapArrayBuffer = JS_NewArrayBuffer(m_Context, m_Heap.data(), m_Heap.size(), 0, nullptr, nullptr, false);
    JSValue args[3] = {m_HeapArrayBuffer, JS_UNDEFINED, JS_UNDEFINED};
    JSValue view = JS_NewTypedArray(m_Context, 3, args, JS_TYPED_ARRAY_UINT8);
    JS_SetPropertyStr(m_Context, m_AbiObj, "HEAPU8", view);
}

uint32_t NativeAbiBridge::HeapMalloc(uint32_t size)
{
    const uint32_t aligned = std::max(kHeapAlignment, AlignUp(std::max(size, 1u), kHeapAlignment));
    for (size_t i = 0; i < m_FreeBlocks.size(); ++i)
    {
        FreeBlock& block = m_FreeBlocks[i];
        if (block.Size >= aligned)
        {
            const uint32_t offset = block.Offset;
            if (block.Size - aligned >= kHeapAlignment)
            {
                block.Offset += aligned;
                block.Size -= aligned;
            }
            else
            {
                m_Allocations.emplace(offset, block.Size);
                m_FreeBlocks.erase(m_FreeBlocks.begin() + static_cast<ptrdiff_t>(i));
                return offset;
            }
            m_Allocations.emplace(offset, aligned);
            return offset;
        }
    }

    const uint32_t currentTail = static_cast<uint32_t>(m_Heap.size());
    const uint32_t tailFree = (!m_FreeBlocks.empty() && m_FreeBlocks.back().Offset + m_FreeBlocks.back().Size == currentTail)
                                  ? m_FreeBlocks.back().Size
                                  : 0u;
    const uint32_t shortfall = aligned > tailFree ? (aligned - tailFree) : 0u;
    if (currentTail > std::numeric_limits<uint32_t>::max() - shortfall || !EnsureHeapCapacity(currentTail + shortfall))
        return 0;

    return HeapMalloc(aligned);
}

void NativeAbiBridge::HeapFree(uint32_t offset)
{
    if (offset == 0)
        return;
    const auto it = m_Allocations.find(offset);
    if (it == m_Allocations.end())
        return;
    const uint32_t size = it->second;
    m_Allocations.erase(it);

    FreeBlock inserted{offset, size};
    auto pos = std::lower_bound(m_FreeBlocks.begin(), m_FreeBlocks.end(), inserted,
                                [](const FreeBlock& a, const FreeBlock& b) { return a.Offset < b.Offset; });
    pos = m_FreeBlocks.insert(pos, inserted);

    if (pos != m_FreeBlocks.begin())
    {
        auto prev = std::prev(pos);
        if (prev->Offset + prev->Size == pos->Offset)
        {
            prev->Size += pos->Size;
            pos = m_FreeBlocks.erase(pos);
            pos = prev;
        }
    }
    auto next = std::next(pos);
    if (next != m_FreeBlocks.end() && pos->Offset + pos->Size == next->Offset)
    {
        pos->Size += next->Size;
        m_FreeBlocks.erase(next);
    }
}

const uint8_t* NativeAbiBridge::ReadSpan(uint32_t offset, uint32_t size) const
{
    if (offset == 0 || static_cast<uint64_t>(offset) + size > m_Heap.size())
        return nullptr;
    return m_Heap.data() + offset;
}

uint8_t* NativeAbiBridge::WriteSpan(uint32_t offset, uint32_t size)
{
    if (offset == 0 || static_cast<uint64_t>(offset) + size > m_Heap.size())
        return nullptr;
    return m_Heap.data() + offset;
}

bool NativeAbiBridge::ReadCString(uint32_t offset, std::string& outStr) const
{
    if (offset == 0 || offset >= m_Heap.size())
        return false;
    const void* nul = std::memchr(m_Heap.data() + offset, 0, m_Heap.size() - offset);
    if (!nul)
        return false;
    const size_t len = static_cast<const uint8_t*>(nul) - (m_Heap.data() + offset);
    outStr.assign(reinterpret_cast<const char*>(m_Heap.data() + offset), len);
    return true;
}

uint32_t NativeAbiBridge::WriteReturnedString(std::string_view text)
{
    if (m_ReturnStringOffset != 0)
    {
        HeapFree(m_ReturnStringOffset);
        m_ReturnStringOffset = 0;
    }
    const uint32_t needed = static_cast<uint32_t>(text.size() + 1u);
    const uint32_t ptr = HeapMalloc(needed);
    if (ptr == 0)
        return 0;
    m_ReturnStringOffset = ptr;
    if (!text.empty())
        std::memcpy(m_Heap.data() + ptr, text.data(), text.size());
    m_Heap[ptr + text.size()] = 0;
    return ptr;
}

JSValue NativeAbiBridge::MakeResolvedIntPromise(JSContext* ctx, int32_t value)
{
    JSValue resolvers[2] = {JS_UNDEFINED, JS_UNDEFINED};
    JSValue promise = JS_NewPromiseCapability(ctx, resolvers);
    if (JS_IsException(promise))
        return promise;
    JSValue arg = JS_NewInt32(ctx, value);
    JSValue callRes = JS_Call(ctx, resolvers[0], JS_UNDEFINED, 1, &arg);
    JS_FreeValue(ctx, callRes);
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, resolvers[0]);
    JS_FreeValue(ctx, resolvers[1]);
    return promise;
}

bool NativeAbiBridge::Install(QuickJsRuntime& runtime, BrowserShims& shims, PageResources::PageResourceContext& context,
                              const std::filesystem::path& baseDir, std::string& outError)
{
    Shutdown();
    m_Context = runtime.Context();
    m_Shims = &shims;
    m_PageContext = &context;
    m_BaseDir = baseDir;
    m_TickCount = 0;

    m_Heap.assign(kInitialHeapBytes, 0);
    m_FreeBlocks = {{kHeapReservedPrefix, kInitialHeapBytes - kHeapReservedPrefix}};
    JS_SetContextOpaque(m_Context, this);

    m_AbiObj = JS_NewObject(m_Context);
    RefreshHeapView();

    auto addFn = [this](JSValue target, const char* name, JSCFunction* fn, int argc) {
        JS_SetPropertyStr(m_Context, target, name, JS_NewCFunction(m_Context, fn, name, argc));
    };

    addFn(m_AbiObj, "_malloc", AbiMalloc, 1);
    addFn(m_AbiObj, "_free", AbiFree, 1);
    addFn(m_AbiObj, "ge_create", AbiCreate, 2);
    addFn(m_AbiObj, "ge_tick", AbiTick, 0);
    addFn(m_AbiObj, "ge_update_assets", AbiUpdateAssets, 0);
    addFn(m_AbiObj, "ge_resize", AbiResize, 3);
    addFn(m_AbiObj, "ge_shutdown", AbiShutdown, 0);
    addFn(m_AbiObj, "ge_load_asset", AbiLoadAsset, 1);
    addFn(m_AbiObj, "ge_asset_status", AbiAssetStatus, 1);
    addFn(m_AbiObj, "ge_instantiate_model", AbiInstantiateModel, 2);
    addFn(m_AbiObj, "ge_model_emissive_strength", AbiModelEmissiveStrength, 2);
    addFn(m_AbiObj, "ge_entity_create", AbiEntityCreate, 0);
    addFn(m_AbiObj, "ge_entity_bounds", AbiEntityBounds, 2);
    addFn(m_AbiObj, "ge_entity_destroy", AbiEntityDestroy, 1);
    addFn(m_AbiObj, "ge_entity_children", AbiEntityChildren, 3);
    addFn(m_AbiObj, "ge_entity_parent", AbiEntityParent, 2);
    addFn(m_AbiObj, "ge_entity_set_mesh", AbiEntitySetMesh, 2);
    addFn(m_AbiObj, "ge_transforms_set", AbiTransformsSet, 4);
    addFn(m_AbiObj, "ge_mesh_create", AbiMeshCreate, 1);
    addFn(m_AbiObj, "ge_mesh_destroy", AbiMeshDestroy, 1);
    addFn(m_AbiObj, "ge_material_create", AbiMaterialCreate, 1);
    addFn(m_AbiObj, "ge_material_update", AbiMaterialUpdate, 2);
    addFn(m_AbiObj, "ge_material_destroy", AbiMaterialDestroy, 1);
    addFn(m_AbiObj, "ge_texture_create", AbiTextureCreate, 3);
    addFn(m_AbiObj, "ge_texture_update", AbiTextureUpdate, 3);
    addFn(m_AbiObj, "ge_texture_destroy", AbiTextureDestroy, 1);
    addFn(m_AbiObj, "ge_render_target_create", AbiRenderTargetCreate, 1);
    addFn(m_AbiObj, "ge_render_target_resize", AbiRenderTargetResize, 3);
    addFn(m_AbiObj, "ge_frame_view", AbiFrameView, 1);
    addFn(m_AbiObj, "ge_material_set_texture", AbiMaterialSetTexture, 4);
    addFn(m_AbiObj, "ge_entity_set_renderer", AbiEntitySetRenderer, 3);
    addFn(m_AbiObj, "ge_skin_create", AbiSkinCreate, 1);
    addFn(m_AbiObj, "ge_skin_destroy", AbiSkinDestroy, 1);
    addFn(m_AbiObj, "ge_skin_set_pose", AbiSkinSetPose, 3);
    addFn(m_AbiObj, "ge_entity_set_skin", AbiEntitySetSkin, 2);
    addFn(m_AbiObj, "ge_entity_set_morph_weights", AbiEntitySetMorphWeights, 3);
    addFn(m_AbiObj, "ge_component_add", AbiComponentAdd, 2);
    addFn(m_AbiObj, "ge_component_remove", AbiComponentRemove, 2);
    addFn(m_AbiObj, "ge_component_has", AbiComponentHas, 2);
    addFn(m_AbiObj, "ge_field_get", AbiFieldGet, 4);
    addFn(m_AbiObj, "ge_field_set", AbiFieldSet, 4);
    addFn(m_AbiObj, "ge_query_begin", AbiQueryBegin, 5);
    addFn(m_AbiObj, "ge_query_next_chunk", AbiQueryNextChunk, 2);
    addFn(m_AbiObj, "ge_query_end", AbiQueryEnd, 0);
    addFn(m_AbiObj, "ge_animation_clips", AbiAnimationClips, 1);
    addFn(m_AbiObj, "ge_animation_play", AbiAnimationPlay, 3);
    addFn(m_AbiObj, "ge_animation_pause", AbiAnimationPause, 1);
    addFn(m_AbiObj, "ge_reflection_json", AbiReflectionJson, 0);
    addFn(m_AbiObj, "ge_last_error", AbiLastError, 0);

    JSValue host = JS_NewObject(m_Context);
    addFn(host, "requestAnimationFrame", HostRequestAnimationFrame, 1);
    addFn(host, "cancelAnimationFrame", HostCancelAnimationFrame, 1);
    addFn(host, "setTimeout", HostSetTimeout, 2);
    addFn(host, "clearTimeout", HostClearTimeout, 1);
    addFn(host, "nowMs", HostNowMs, 0);
    addFn(host, "isHidden", HostFalse, 0);
    addFn(host, "onVisibilityChange", HostSubscribeNoop, 1);
    addFn(host, "observeResize", HostSubscribeNoop, 2);
    addFn(host, "devicePixelRatio", HostDevicePixelRatio, 0);
    addFn(host, "isMobile", HostFalse, 0);
    addFn(host, "crossOriginIsolated", HostFalse, 0);
    addFn(host, "hasWebGPU", HostTrue, 0);
    addFn(host, "resolveUrl", HostResolveUrl, 1);
    JS_SetPropertyStr(m_Context, host, "log",
                      JS_NewCFunctionMagic(m_Context, HostLog, "log", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(m_Context, host, "reportError",
                      JS_NewCFunctionMagic(m_Context, HostLog, "reportError", 1, JS_CFUNC_generic_magic, 1));

    JSValue stamp = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, stamp, "version", JS_NewString(m_Context, ""));
    JS_SetPropertyStr(m_Context, stamp, "fingerprint", JS_NULL);

    JSValue nativeHost = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, nativeHost, "host", host);
    addFn(nativeHost, "loadCore", HostLoadCore, 1);
    JS_SetPropertyStr(m_Context, nativeHost, "stamp", stamp);

    JSValue global = JS_GetGlobalObject(m_Context);
    JS_SetPropertyStr(m_Context, global, "__luciaNativeHost", nativeHost);
    JS_FreeValue(m_Context, global);

    (void)outError;
    return true;
}

// ---- Host bindings ----------------------------------------------------------

JSValue NativeAbiBridge::HostRequestAnimationFrame(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx, global, "requestAnimationFrame");
    JSValue res = JS_Call(ctx, fn, global, argc, argv);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return res;
}

JSValue NativeAbiBridge::HostCancelAnimationFrame(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx, global, "cancelAnimationFrame");
    JSValue res = JS_Call(ctx, fn, global, argc, argv);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return res;
}

JSValue NativeAbiBridge::HostSetTimeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx, global, "setTimeout");
    JSValue res = JS_Call(ctx, fn, global, argc, argv);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return res;
}

JSValue NativeAbiBridge::HostClearTimeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx, global, "clearTimeout");
    JSValue res = JS_Call(ctx, fn, global, argc, argv);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return res;
}

JSValue NativeAbiBridge::HostNowMs(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    return JS_NewFloat64(ctx, (self && self->m_Shims) ? self->m_Shims->NowMs() : 0.0);
}

JSValue NativeAbiBridge::HostIsHidden(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewBool(ctx, 0);
}

JSValue NativeAbiBridge::HostUnsubscribeNoop(JSContext*, JSValueConst, int, JSValueConst*)
{
    return JS_UNDEFINED;
}

JSValue NativeAbiBridge::HostSubscribeNoop(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewCFunction(ctx, HostUnsubscribeNoop, "unsubscribe", 0);
}

JSValue NativeAbiBridge::HostDevicePixelRatio(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    return JS_NewFloat64(ctx, (self && self->m_Shims) ? self->m_Shims->DevicePixelRatio() : 1.0);
}

JSValue NativeAbiBridge::HostFalse(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewBool(ctx, 0);
}

JSValue NativeAbiBridge::HostTrue(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewBool(ctx, 1);
}

JSValue NativeAbiBridge::HostResolveUrl(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NewString(ctx, "");
    const char* raw = JS_ToCString(ctx, argv[0]);
    if (!raw)
        return JS_EXCEPTION;
    const std::string rawStr(raw);
    JS_FreeCString(ctx, raw);
    if (rawStr.find("://") != std::string::npos || rawStr.rfind("blob:", 0) == 0 || rawStr.rfind("data:", 0) == 0)
        return JS_NewString(ctx, rawStr.c_str());
    const std::filesystem::path resolved = (self->m_BaseDir / rawStr).lexically_normal();
    return JS_NewString(ctx, resolved.string().c_str());
}

JSValue NativeAbiBridge::HostLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic)
{
    if (argc < 1)
        return JS_UNDEFINED;
    const char* msg = JS_ToCString(ctx, argv[0]);
    if (msg)
    {
        if (magic != 0)
            Logger::Log::Error("[ThreeJS Host] {}", msg);
        else
            Logger::Log::Info("[ThreeJS Host] {}", msg);
        JS_FreeCString(ctx, msg);
    }
    return JS_UNDEFINED;
}

JSValue NativeAbiBridge::HostLoadCore(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self || JS_IsUndefined(self->m_AbiObj))
        return JS_ThrowInternalError(ctx, "NativeAbiBridge not initialized");

    JSValue resolvers[2] = {JS_UNDEFINED, JS_UNDEFINED};
    JSValue promise = JS_NewPromiseCapability(ctx, resolvers);
    if (JS_IsException(promise))
        return promise;
    JSValue abiArg = JS_DupValue(ctx, self->m_AbiObj);
    JSValue callRes = JS_Call(ctx, resolvers[0], JS_UNDEFINED, 1, &abiArg);
    JS_FreeValue(ctx, callRes);
    JS_FreeValue(ctx, abiArg);
    JS_FreeValue(ctx, resolvers[0]);
    JS_FreeValue(ctx, resolvers[1]);
    return promise;
}

// ---- ABI exports ------------------------------------------------------------

JSValue NativeAbiBridge::AbiMalloc(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t size = 0;
    if (!self || argc < 1 || JS_ToUint32(ctx, &size, argv[0]) < 0)
        return JS_NewUint32(ctx, 0);
    return JS_NewUint32(ctx, self->HeapMalloc(size));
}

JSValue NativeAbiBridge::AbiFree(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t ptr = 0;
    if (self && argc >= 1 && JS_ToUint32(ctx, &ptr, argv[0]) == 0)
        self->HeapFree(ptr);
    return JS_UNDEFINED;
}

JSValue NativeAbiBridge::AbiCreate(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self || !self->m_PageContext || !self->m_PageContext->IsAttached())
    {
        SetLastError("ge_create: native PageResourceContext has no attached world.");
        return MakeResolvedIntPromise(ctx, kFailed);
    }
    return MakeResolvedIntPromise(ctx, kOk);
}

JSValue NativeAbiBridge::AbiTick(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self || !self->m_PageContext || !self->m_PageContext->IsAttached())
        return JS_NewInt32(ctx, kFailed);
    ++self->m_TickCount;
    return JS_NewInt32(ctx, kOk);
}

JSValue NativeAbiBridge::AbiUpdateAssets(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, kOk);
}

JSValue NativeAbiBridge::AbiResize(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, kOk);
}

JSValue NativeAbiBridge::AbiShutdown(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (self && self->m_PageContext)
        self->m_PageContext->Shutdown();
    return MakeResolvedIntPromise(ctx, kOk);
}

JSValue NativeAbiBridge::AbiLoadAsset(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    SetLastError("ge_load_asset is not wired in Phase 1 native host; use Three.js loaders via fetch/Image.");
    return JS_NewUint32(ctx, PageResources::kInvalidAsset);
}

JSValue NativeAbiBridge::AbiAssetStatus(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, 2); // Failed
}

JSValue NativeAbiBridge::AbiInstantiateModel(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewBigUint64(ctx, 0);
}

JSValue NativeAbiBridge::AbiModelEmissiveStrength(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, kFailed);
}

JSValue NativeAbiBridge::AbiEntityCreate(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self || !self->m_PageContext)
        return JS_NewBigUint64(ctx, 0);
    return JS_NewBigUint64(ctx, self->m_PageContext->CreateEntity());
}

JSValue NativeAbiBridge::AbiEntityBounds(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint32_t outPtr = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToUint32(ctx, &outPtr, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    float* outFloats = reinterpret_cast<float*>(self->WriteSpan(outPtr, 6 * sizeof(float)));
    if (!outFloats)
    {
        SetLastError("ge_entity_bounds needs a valid 24-byte buffer.");
        return JS_NewInt32(ctx, kFailed);
    }
    return JS_NewInt32(ctx, self->m_PageContext->GetEntityBounds(entityId, outFloats));
}

JSValue NativeAbiBridge::AbiEntityDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->DestroyEntity(entityId) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiEntityChildren(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint32_t outPtr = 0;
    uint32_t capacity = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToUint32(ctx, &outPtr, argv[1]) < 0 || JS_ToUint32(ctx, &capacity, argv[2]) < 0)
        return JS_NewInt32(ctx, kFailed);
    uint64_t* out = nullptr;
    if (capacity > 0)
    {
        uint64_t totalBytes = 0;
        if (!CheckedMulU64(capacity, sizeof(uint64_t), totalBytes) || totalBytes > std::numeric_limits<uint32_t>::max())
            return JS_NewInt32(ctx, kFailed);
        out = reinterpret_cast<uint64_t*>(self->WriteSpan(outPtr, static_cast<uint32_t>(totalBytes)));
    }
    return JS_NewInt32(ctx, self->m_PageContext->GetEntityChildren(entityId, out, capacity));
}

JSValue NativeAbiBridge::AbiEntityParent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint64_t parentId = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToBigUint64(ctx, &parentId, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->SetEntityParent(entityId, parentId) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiEntitySetMesh(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint32_t namePtr = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToUint32(ctx, &namePtr, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    std::string meshName;
    if (!self->ReadCString(namePtr, meshName))
    {
        SetLastError("ge_entity_set_mesh: invalid mesh name string pointer.");
        return JS_NewInt32(ctx, kFailed);
    }
    return JS_NewInt32(ctx, self->m_PageContext->SetEntityBuiltinMesh(entityId, meshName) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiTransformsSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t entitiesPtr = 0;
    uint32_t count = 0;
    uint32_t positionsPtr = 0;
    uint32_t basesPtr = 0;
    if (!self || !self->m_PageContext || argc < 4 || JS_ToUint32(ctx, &entitiesPtr, argv[0]) < 0 ||
        JS_ToUint32(ctx, &count, argv[1]) < 0 || JS_ToUint32(ctx, &positionsPtr, argv[2]) < 0 ||
        JS_ToUint32(ctx, &basesPtr, argv[3]) < 0)
        return JS_NewInt32(ctx, kFailed);
    if (count == 0)
        return JS_NewInt32(ctx, kOk);
    uint64_t idBytes = 0, posBytes = 0, basisBytes = 0;
    if (!CheckedMulU64(count, sizeof(uint64_t), idBytes) || !CheckedMulU64(count, 3u * sizeof(double), posBytes) ||
        !CheckedMulU64(count, 9u * sizeof(float), basisBytes) ||
        idBytes > std::numeric_limits<uint32_t>::max() || posBytes > std::numeric_limits<uint32_t>::max() ||
        basisBytes > std::numeric_limits<uint32_t>::max())
        return JS_NewInt32(ctx, kFailed);
    const auto* ids = reinterpret_cast<const uint64_t*>(self->ReadSpan(entitiesPtr, static_cast<uint32_t>(idBytes)));
    const auto* pos = reinterpret_cast<const double*>(self->ReadSpan(positionsPtr, static_cast<uint32_t>(posBytes)));
    const auto* bases = reinterpret_cast<const float*>(self->ReadSpan(basesPtr, static_cast<uint32_t>(basisBytes)));
    return JS_NewInt32(ctx, self->m_PageContext->SetTransforms(ids, count, pos, bases) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiMeshCreate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t blockPtr = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &blockPtr, argv[0]) < 0)
        return JS_NewUint32(ctx, 0);
    const uint8_t* rawBlock = self->ReadSpan(blockPtr, kMeshBlockWords * sizeof(uint32_t));
    if (!rawBlock)
    {
        SetLastError("ge_mesh_create needs a valid 56-byte block.");
        return JS_NewUint32(ctx, 0);
    }
    uint32_t words[kMeshBlockWords] = {};
    std::memcpy(words, rawBlock, sizeof(words));

    const uint32_t vertexCount = words[10];
    const uint32_t indexCount = words[11];
    const uint32_t morphCount = words[12];
    const uint32_t topology = words[13];

    auto checkedPtr = [self](uint32_t offset, uint64_t elems, uint64_t elemSize, bool& ok) -> const uint8_t* {
        if (offset == 0)
            return nullptr;
        uint64_t bytes = 0;
        if (!CheckedMulU64(elems, elemSize, bytes) || bytes > std::numeric_limits<uint32_t>::max())
        {
            ok = false;
            return nullptr;
        }
        const uint8_t* ptr = self->ReadSpan(offset, static_cast<uint32_t>(bytes));
        if (!ptr)
            ok = false;
        return ptr;
    };

    bool ok = true;
    uint64_t morphFloats = 0;
    if (!CheckedMulU64(morphCount, vertexCount, morphFloats) || !CheckedMulU64(morphFloats, 3u, morphFloats))
        ok = false;

    PageMeshData mesh{};
    mesh.Positions = reinterpret_cast<const float*>(checkedPtr(words[0], vertexCount, 3u * sizeof(float), ok));
    mesh.Normals = reinterpret_cast<const float*>(checkedPtr(words[1], vertexCount, 3u * sizeof(float), ok));
    mesh.TexCoords = reinterpret_cast<const float*>(checkedPtr(words[2], vertexCount, 2u * sizeof(float), ok));
    mesh.Tangents = reinterpret_cast<const float*>(checkedPtr(words[3], vertexCount, 4u * sizeof(float), ok));
    mesh.Colors = reinterpret_cast<const float*>(checkedPtr(words[4], vertexCount, 4u * sizeof(float), ok));
    mesh.Joints = reinterpret_cast<const uint16_t*>(checkedPtr(words[5], vertexCount, 4u * sizeof(uint16_t), ok));
    mesh.Weights = reinterpret_cast<const float*>(checkedPtr(words[6], vertexCount, 4u * sizeof(float), ok));
    mesh.MorphPositions = reinterpret_cast<const float*>(checkedPtr(words[7], morphFloats, sizeof(float), ok));
    mesh.MorphNormals = reinterpret_cast<const float*>(checkedPtr(words[8], morphFloats, sizeof(float), ok));
    mesh.Indices = reinterpret_cast<const uint32_t*>(checkedPtr(words[9], indexCount, sizeof(uint32_t), ok));
    mesh.VertexCount = vertexCount;
    mesh.IndexCount = indexCount;
    mesh.MorphCount = morphCount;
    mesh.Topology = static_cast<MeshPrimitiveTopology>(topology);

    if (!ok)
    {
        SetLastError("ge_mesh_create: mesh array pointer out of heap bounds.");
        return JS_NewUint32(ctx, 0);
    }
    return JS_NewUint32(ctx, self->m_PageContext->CreateMesh(mesh));
}

JSValue NativeAbiBridge::AbiMeshDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t mesh = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &mesh, argv[0]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->DestroyMesh(mesh) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiMaterialCreate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t paramsPtr = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &paramsPtr, argv[0]) < 0)
        return JS_NewUint32(ctx, 0);
    const uint8_t* raw = self->ReadSpan(paramsPtr, sizeof(PageMaterialParams));
    if (!raw)
    {
        SetLastError("ge_material_create needs a parameter block.");
        return JS_NewUint32(ctx, 0);
    }
    PageMaterialParams params{};
    std::memcpy(&params, raw, sizeof(params));
    return JS_NewUint32(ctx, self->m_PageContext->CreateMaterial(params));
}

JSValue NativeAbiBridge::AbiMaterialUpdate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t material = 0;
    uint32_t paramsPtr = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToUint32(ctx, &material, argv[0]) < 0 ||
        JS_ToUint32(ctx, &paramsPtr, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    const uint8_t* raw = self->ReadSpan(paramsPtr, sizeof(PageMaterialParams));
    if (!raw)
    {
        SetLastError("ge_material_update needs a parameter block.");
        return JS_NewInt32(ctx, kFailed);
    }
    PageMaterialParams params{};
    std::memcpy(&params, raw, sizeof(params));
    return JS_NewInt32(ctx, self->m_PageContext->UpdateMaterial(material, params) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiMaterialDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t material = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &material, argv[0]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->DestroyMaterial(material) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiTextureCreate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t descPtr = 0, pixelsPtr = 0, byteCount = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToUint32(ctx, &descPtr, argv[0]) < 0 ||
        JS_ToUint32(ctx, &pixelsPtr, argv[1]) < 0 || JS_ToUint32(ctx, &byteCount, argv[2]) < 0)
        return JS_NewUint32(ctx, 0);
    const uint8_t* rawDesc = self->ReadSpan(descPtr, sizeof(PageTextureDesc));
    if (!rawDesc)
    {
        SetLastError("ge_texture_create needs a texture description.");
        return JS_NewUint32(ctx, 0);
    }
    PageTextureDesc desc{};
    std::memcpy(&desc, rawDesc, sizeof(desc));
    const uint8_t* pixels = self->ReadSpan(pixelsPtr, byteCount);
    return JS_NewUint32(ctx, self->m_PageContext->CreateTexture(desc, pixels, byteCount));
}

JSValue NativeAbiBridge::AbiTextureUpdate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t texture = 0, pixelsPtr = 0, byteCount = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToUint32(ctx, &texture, argv[0]) < 0 ||
        JS_ToUint32(ctx, &pixelsPtr, argv[1]) < 0 || JS_ToUint32(ctx, &byteCount, argv[2]) < 0)
        return JS_NewInt32(ctx, kFailed);
    const uint8_t* pixels = self->ReadSpan(pixelsPtr, byteCount);
    return JS_NewInt32(ctx, self->m_PageContext->UpdateTexture(texture, pixels, byteCount) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiTextureDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t texture = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &texture, argv[0]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->DestroyTexture(texture) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiRenderTargetCreate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t descPtr = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &descPtr, argv[0]) < 0)
        return JS_NewUint32(ctx, 0);
    const uint8_t* rawDesc = self->ReadSpan(descPtr, sizeof(PageTextureDesc));
    if (!rawDesc)
    {
        SetLastError("ge_render_target_create needs a texture description.");
        return JS_NewUint32(ctx, 0);
    }
    PageTextureDesc desc{};
    std::memcpy(&desc, rawDesc, sizeof(desc));
    return JS_NewUint32(ctx, self->m_PageContext->CreateRenderTarget(desc));
}

JSValue NativeAbiBridge::AbiRenderTargetResize(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t texture = 0, w = 0, h = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToUint32(ctx, &texture, argv[0]) < 0 ||
        JS_ToUint32(ctx, &w, argv[1]) < 0 || JS_ToUint32(ctx, &h, argv[2]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->ResizeRenderTarget(texture, w, h) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiFrameView(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t viewPtr = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &viewPtr, argv[0]) < 0)
        return JS_NewInt32(ctx, kFailed);
    struct AbiFrameViewBlock
    {
        uint64_t Camera;
        uint32_t Target;
        uint32_t Flags;
        int32_t Viewport[4];
        int32_t Scissor[4];
        float Clear[4];
        uint32_t Samples;
        uint32_t Reserved;
    };
    static_assert(sizeof(AbiFrameViewBlock) == 72, "AbiFrameViewBlock must be 72 bytes");
    const uint8_t* raw = self->ReadSpan(viewPtr, sizeof(AbiFrameViewBlock));
    if (!raw)
    {
        SetLastError("ge_frame_view needs a 72-byte view block.");
        return JS_NewInt32(ctx, kFailed);
    }
    AbiFrameViewBlock block{};
    std::memcpy(&block, raw, sizeof(block));
    return JS_NewInt32(ctx, self->m_PageContext->RecordFrameView(block.Camera, block.Target, block.Flags, block.Viewport,
                                                                 block.Scissor, block.Clear, block.Samples)
                                ? kOk
                                : kFailed);
}

JSValue NativeAbiBridge::AbiMaterialSetTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t material = 0, slot = 0, texture = 0, samplingPtr = 0;
    if (!self || !self->m_PageContext || argc < 4 || JS_ToUint32(ctx, &material, argv[0]) < 0 ||
        JS_ToUint32(ctx, &slot, argv[1]) < 0 || JS_ToUint32(ctx, &texture, argv[2]) < 0 ||
        JS_ToUint32(ctx, &samplingPtr, argv[3]) < 0)
        return JS_NewInt32(ctx, kFailed);
    const uint8_t* raw = self->ReadSpan(samplingPtr, sizeof(PageTextureSampling));
    if (!raw)
    {
        SetLastError("ge_material_set_texture needs a sampling block.");
        return JS_NewInt32(ctx, kFailed);
    }
    PageTextureSampling sampling{};
    std::memcpy(&sampling, raw, sizeof(sampling));
    return JS_NewInt32(ctx, self->m_PageContext->SetMaterialTexture(material, slot, texture, sampling) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiEntitySetRenderer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint32_t mesh = 0, material = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToUint32(ctx, &mesh, argv[1]) < 0 || JS_ToUint32(ctx, &material, argv[2]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->SetEntityRenderer(entityId, mesh, material) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiSkinCreate(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t joints = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &joints, argv[0]) < 0)
        return JS_NewUint32(ctx, 0);
    return JS_NewUint32(ctx, self->m_PageContext->CreateSkin(joints));
}

JSValue NativeAbiBridge::AbiSkinDestroy(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t skin = 0;
    if (!self || !self->m_PageContext || argc < 1 || JS_ToUint32(ctx, &skin, argv[0]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->DestroySkin(skin) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiSkinSetPose(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint32_t skin = 0, matricesPtr = 0, jointCount = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToUint32(ctx, &skin, argv[0]) < 0 ||
        JS_ToUint32(ctx, &matricesPtr, argv[1]) < 0 || JS_ToUint32(ctx, &jointCount, argv[2]) < 0)
        return JS_NewInt32(ctx, kFailed);
    uint64_t byteCount = 0;
    if (!CheckedMulU64(jointCount, 16u * sizeof(float), byteCount) || byteCount > std::numeric_limits<uint32_t>::max())
        return JS_NewInt32(ctx, kFailed);
    const auto* matrices = reinterpret_cast<const float*>(self->ReadSpan(matricesPtr, static_cast<uint32_t>(byteCount)));
    return JS_NewInt32(ctx, self->m_PageContext->SetSkinPose(skin, matrices, jointCount) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiEntitySetSkin(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint32_t skin = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToUint32(ctx, &skin, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->SetEntitySkin(entityId, skin) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiEntitySetMorphWeights(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0;
    uint32_t weightsPtr = 0, count = 0;
    if (!self || !self->m_PageContext || argc < 3 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToUint32(ctx, &weightsPtr, argv[1]) < 0 || JS_ToUint32(ctx, &count, argv[2]) < 0)
        return JS_NewInt32(ctx, kFailed);
    uint64_t byteCount = 0;
    if (!CheckedMulU64(count, sizeof(float), byteCount) || byteCount > std::numeric_limits<uint32_t>::max())
        return JS_NewInt32(ctx, kFailed);
    const float* weights = count > 0
                               ? reinterpret_cast<const float*>(self->ReadSpan(weightsPtr, static_cast<uint32_t>(byteCount)))
                               : nullptr;
    return JS_NewInt32(ctx, self->m_PageContext->SetEntityMorphWeights(entityId, weights, count) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiComponentAdd(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0, typeId = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToBigUint64(ctx, &typeId, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->AddComponent(entityId, typeId) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiComponentRemove(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0, typeId = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToBigUint64(ctx, &typeId, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->RemoveComponent(entityId, typeId) ? kOk : kFailed);
}

JSValue NativeAbiBridge::AbiComponentHas(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0, typeId = 0;
    if (!self || !self->m_PageContext || argc < 2 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToBigUint64(ctx, &typeId, argv[1]) < 0)
        return JS_NewInt32(ctx, kFailed);
    return JS_NewInt32(ctx, self->m_PageContext->HasComponent(entityId, typeId));
}

JSValue NativeAbiBridge::AbiFieldGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0, typeId = 0;
    uint32_t fieldId = 0, outPtr = 0;
    if (!self || !self->m_PageContext || argc < 4 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToBigUint64(ctx, &typeId, argv[1]) < 0 || JS_ToUint32(ctx, &fieldId, argv[2]) < 0 ||
        JS_ToUint32(ctx, &outPtr, argv[3]) < 0)
        return JS_NewInt32(ctx, kFailed);
    if (outPtr == 0 || outPtr >= self->m_Heap.size())
        return JS_NewInt32(ctx, kFailed);
    const uint32_t cap = static_cast<uint32_t>(self->m_Heap.size() - outPtr);
    return JS_NewInt32(ctx, self->m_PageContext->GetField(entityId, typeId, fieldId, self->m_Heap.data() + outPtr, cap)
                                ? kOk
                                : kFailed);
}

JSValue NativeAbiBridge::AbiFieldSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    NativeAbiBridge* self = FromContext(ctx);
    uint64_t entityId = 0, typeId = 0;
    uint32_t fieldId = 0, valPtr = 0;
    if (!self || !self->m_PageContext || argc < 4 || JS_ToBigUint64(ctx, &entityId, argv[0]) < 0 ||
        JS_ToBigUint64(ctx, &typeId, argv[1]) < 0 || JS_ToUint32(ctx, &fieldId, argv[2]) < 0 ||
        JS_ToUint32(ctx, &valPtr, argv[3]) < 0)
        return JS_NewInt32(ctx, kFailed);
    if (valPtr == 0 || valPtr >= self->m_Heap.size())
        return JS_NewInt32(ctx, kFailed);
    const uint32_t avail = static_cast<uint32_t>(self->m_Heap.size() - valPtr);
    return JS_NewInt32(ctx, self->m_PageContext->SetField(entityId, typeId, fieldId, self->m_Heap.data() + valPtr, avail)
                                ? kOk
                                : kFailed);
}

JSValue NativeAbiBridge::AbiQueryBegin(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    SetLastError("ge_query_begin is not implemented in Phase 1 NativeAbiBridge.");
    return JS_NewInt32(ctx, kFailed);
}

JSValue NativeAbiBridge::AbiQueryNextChunk(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, 0);
}

JSValue NativeAbiBridge::AbiQueryEnd(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, kOk);
}

JSValue NativeAbiBridge::AbiAnimationClips(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewUint32(ctx, 0);
}

JSValue NativeAbiBridge::AbiAnimationPlay(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, kFailed);
}

JSValue NativeAbiBridge::AbiAnimationPause(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, kFailed);
}

JSValue NativeAbiBridge::AbiReflectionJson(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self)
        return JS_NewUint32(ctx, 0);
    return JS_NewUint32(ctx, self->WriteReturnedString(PageResources::BuildReflectionJson()));
}

JSValue NativeAbiBridge::AbiLastError(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    NativeAbiBridge* self = FromContext(ctx);
    if (!self)
        return JS_NewUint32(ctx, 0);
    return JS_NewUint32(ctx, self->WriteReturnedString(PageResources::GetLastError()));
}

} // namespace GameEngine::ThreeJsRuntime
