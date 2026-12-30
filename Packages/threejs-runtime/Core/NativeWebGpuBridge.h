#pragma once

#include "JsEngineApi.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

class QuickJsRuntime;

struct WebGpuPipelineTelemetry
{
    uint64_t ShaderModules = 0;
    uint64_t RenderPipelines = 0;
    uint64_t ComputePipelines = 0;
    double FirstPipelinesMs = 0.0;
    double TotalCompileMs = 0.0;
    uint64_t CacheHits = 0;
    std::string CacheDirectory;
};

struct WebGpuNativeTextureInfo
{
    void* NativeDevice = nullptr;
    void* NativeQueue = nullptr;
    void* NativeTexture = nullptr;
    uint32_t Width = 0;
    uint32_t Height = 0;
    bool IsBgra = false;
    uint64_t Generation = 0;
};

/// Real native WebGPU API (`navigator.gpu` + `canvas.getContext('webgpu')`) backed by `wgpu-native`
/// (Metal on macOS, Vulkan on Windows/Linux). Compiles real WGSL shaders, runs compute & render pipelines,
/// and presents rendered `GPUCanvasContext` textures to Lucia via zero-copy native texture interop
/// or async readback fallback (`ConsumeDirtyFrame`).
class NativeWebGpuBridge
{
public:
    NativeWebGpuBridge() = default;
    ~NativeWebGpuBridge();

    NativeWebGpuBridge(const NativeWebGpuBridge&) = delete;
    NativeWebGpuBridge& operator=(const NativeWebGpuBridge&) = delete;

    bool Install(QuickJsRuntime& runtime, std::string& outError);
    void Shutdown();

    void SetZeroCopyPreferred(bool enabled, void* expectedNativeDevice = nullptr);
    void SetPipelineCacheDirectory(const std::filesystem::path& dir);
    void SetStreamingRootDirectory(const std::filesystem::path& dir);
    WebGpuPipelineTelemetry GetPipelineTelemetry() const;
    bool IsZeroCopyActive() const;
    uint64_t ZeroCopyFrameCount() const;
    uint64_t CpuReadbackFrameCount() const;

    bool IsActive() const { return m_HasCanvasContext; }
    size_t CompiledShaderModuleCount() const;
    std::vector<std::string> DrainUncapturedErrors();
    std::string LastError() const;
    bool TryConsumeDirtyFrameZeroCopy(WebGpuNativeTextureInfo& outInfo);
    bool ConsumeDirtyFrame(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight,
                           bool forceSync = false);

private:
    struct Impl;
    Impl* m_Impl = nullptr;

    QuickJsRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    JSValue m_CanvasObj = JS_UNDEFINED;
    bool m_HasCanvasContext = false;
    std::filesystem::path m_PipelineCacheDir;
    std::filesystem::path m_StreamingRootDir;
};

} // namespace GameEngine::ThreeJsRuntime
