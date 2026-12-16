#pragma once

#include "JsEngineApi.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

class QuickJsRuntime;

/// Real native WebGPU API (`navigator.gpu` + `canvas.getContext('webgpu')`) backed by `wgpu-native`
/// (Metal on macOS, Vulkan on Windows/Linux). Compiles real WGSL shaders, runs compute & render pipelines,
/// and presents rendered `GPUCanvasContext` textures to Lucia via `ConsumeDirtyFrame`.
class NativeWebGpuBridge
{
public:
    NativeWebGpuBridge() = default;
    ~NativeWebGpuBridge();

    NativeWebGpuBridge(const NativeWebGpuBridge&) = delete;
    NativeWebGpuBridge& operator=(const NativeWebGpuBridge&) = delete;

    bool Install(QuickJsRuntime& runtime, std::string& outError);
    void Shutdown();

    bool IsActive() const { return m_HasCanvasContext; }
    size_t CompiledShaderModuleCount() const;
    std::vector<std::string> DrainUncapturedErrors();
    std::string LastError() const;
    bool ConsumeDirtyFrame(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight,
                           bool forceSync = false);

private:
    struct Impl;
    Impl* m_Impl = nullptr;

    QuickJsRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    JSValue m_CanvasObj = JS_UNDEFINED;
    bool m_HasCanvasContext = false;
};

} // namespace GameEngine::ThreeJsRuntime
