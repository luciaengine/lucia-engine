#pragma once

#include "JsEngineApi.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace GameEngine::PageResources
{
class PageResourceContext;
}

namespace GameEngine::ThreeJsRuntime
{

class BrowserShims;
class QuickJsRuntime;

/// Exposes globalThis.__luciaNativeHost ({ host, loadCore, stamp }) inside QuickJS-NG and
/// implements the full @openengine/web C ABI (ge_*) over a bounds-checked linear byte heap,
/// forwarding every resource and ECS call to GameEngine::PageResources::PageResourceContext.
class NativeAbiBridge
{
public:
    NativeAbiBridge() = default;
    ~NativeAbiBridge();

    NativeAbiBridge(const NativeAbiBridge&) = delete;
    NativeAbiBridge& operator=(const NativeAbiBridge&) = delete;

    bool Install(QuickJsRuntime& runtime, BrowserShims& shims, PageResources::PageResourceContext& context,
                 const std::filesystem::path& baseDir, std::string& outError);
    void Shutdown();

    uint64_t TickCount() const { return m_TickCount; }

private:
    struct FreeBlock
    {
        uint32_t Offset = 0;
        uint32_t Size = 0;
    };

    uint32_t HeapMalloc(uint32_t size);
    void HeapFree(uint32_t offset);
    bool EnsureHeapCapacity(uint32_t neededEnd);
    void RefreshHeapView();
    const uint8_t* ReadSpan(uint32_t offset, uint32_t size) const;
    uint8_t* WriteSpan(uint32_t offset, uint32_t size);
    bool ReadCString(uint32_t offset, std::string& outStr) const;
    uint32_t WriteReturnedString(std::string_view text);

    static NativeAbiBridge* FromContext(JSContext* ctx);
    static JSValue MakeResolvedIntPromise(JSContext* ctx, int32_t value);

    // Host object methods
    static JSValue HostRequestAnimationFrame(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostCancelAnimationFrame(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostSetTimeout(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostClearTimeout(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostNowMs(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostIsHidden(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostUnsubscribeNoop(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostSubscribeNoop(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostDevicePixelRatio(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostFalse(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostTrue(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostResolveUrl(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue HostLog(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv, int magic);
    static JSValue HostLoadCore(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    // Core ABI exports
    static JSValue AbiMalloc(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiFree(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiTick(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiUpdateAssets(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiResize(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiShutdown(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiLoadAsset(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiAssetStatus(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiInstantiateModel(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiModelEmissiveStrength(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntityCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntityBounds(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntityDestroy(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntityChildren(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntityParent(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntitySetMesh(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiTransformsSet(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiMeshCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiMeshDestroy(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiMaterialCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiMaterialUpdate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiMaterialDestroy(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiTextureCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiTextureUpdate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiTextureDestroy(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiRenderTargetCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiRenderTargetResize(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiFrameView(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiMaterialSetTexture(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntitySetRenderer(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiSkinCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiSkinDestroy(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiSkinSetPose(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntitySetSkin(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiEntitySetMorphWeights(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiComponentAdd(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiComponentRemove(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiComponentHas(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiFieldGet(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiFieldSet(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiQueryBegin(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiQueryNextChunk(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiQueryEnd(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiAnimationClips(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiAnimationPlay(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiAnimationPause(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiReflectionJson(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue AbiLastError(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    JSContext* m_Context = nullptr;
    BrowserShims* m_Shims = nullptr;
    PageResources::PageResourceContext* m_PageContext = nullptr;
    std::filesystem::path m_BaseDir;

    JSValue m_AbiObj = JS_UNDEFINED;
    JSValue m_HeapArrayBuffer = JS_UNDEFINED;

    std::vector<uint8_t> m_Heap;
    std::vector<FreeBlock> m_FreeBlocks;
    std::unordered_map<uint32_t, uint32_t> m_Allocations;
    uint32_t m_ReturnStringOffset = 0;
    uint64_t m_TickCount = 0;
};

} // namespace GameEngine::ThreeJsRuntime
