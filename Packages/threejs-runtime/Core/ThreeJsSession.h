#pragma once

#include "BrowserShims.h"
#include "NativeAbiBridge.h"
#include "NativeWebGL2Context.h"
#include "NativeWebGLBridge.h"
#include "NativeWebGLRenderer.h"
#include "NativeWebGpuBridge.h"
#include "QuickJsRuntime.h"
#include "ThreeJsSceneMirror.h"

#include "ECS/Entity.h"
#include "Engine/PageResources/PageResourceContext.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
class HostViews;
namespace Components
{
struct ThreeJsScene;
}
namespace ECS
{
class World;
}
namespace Rendering
{
class IDevice;
}
namespace Engine::Renderer
{
class RenderServices;
}
} // namespace GameEngine

namespace GameEngine::ThreeJsRuntime
{

struct ThreeJsSessionConfig
{
    std::filesystem::path EntryScript;
    std::filesystem::path ThreeRoot;
    std::filesystem::path WebLibraryRoot;
    std::filesystem::path ProjectRoot;
    std::filesystem::path ShaderCacheRoot;
    Rendering::IDevice* DeviceOverride = nullptr;
    bool AutoExecuteStandaloneWebGL = true;
    bool StartPaused = false;
    bool EnableSceneMirror = true;
    VirtualViewportConfig Viewport;
    ECS::EntityHandle MirrorRootEntity{};
    std::function<void()> OnWorldStructureChanged;
    std::function<void(ECS::EntityHandle)> OnRootComponentEdited;
};

struct ThreeJsSessionStatus
{
    bool Running = false;
    std::string EntryScript;
    uint64_t FrameCount = 0;
    uint64_t AbiTickCount = 0;
    size_t EntityCount = 0;
    size_t MeshCount = 0;
    size_t MaterialCount = 0;
    size_t TextureCount = 0;
    bool WebGLActive = false;
    bool WebGL2Active = false;
    bool WebGpuActive = false;
    size_t WebGpuShaderModules = 0;
    bool WebGpuZeroCopyActive = false;
    uint64_t WebGpuZeroCopyFrames = 0;
    uint64_t WebGpuCpuReadbackFrames = 0;
    bool PathTracingSupported = false;
    bool PathTracingEnabled = false;
    bool NativePathTracingActive = false;
    bool SharedSceneActive = false;
    bool PathTracingDenoise = true;
    uint32_t PathTracingSamples = 0;
    bool ClockPaused = false;
    uint32_t OutputWidth = 0;
    uint32_t OutputHeight = 0;
    bool AudioRunning = false;
    float AudioRms = 0.0f;
    size_t AudioActiveNodes = 0;
    double LastJsStepMs = 0.0;
    double LastGpuRecordMs = 0.0;
    double LastFrameMs = 0.0;
    double SmoothedFps = 0.0;
    std::string LastError;
};

/// Owns a live Three.js execution session (QuickJS-NG + DOM shims + NativeAbiBridge + PageResourceContext).
class ThreeJsSession
{
public:
    ThreeJsSession() = default;
    ~ThreeJsSession();

    ThreeJsSession(const ThreeJsSession&) = delete;
    ThreeJsSession& operator=(const ThreeJsSession&) = delete;

    bool Start(const ThreeJsSessionConfig& config, ECS::World& world,
               Engine::Renderer::RenderServices* renderServices, HostViews* hostViews, std::string& outError);
    bool Tick(float deltaSeconds, std::string& outError);
    void Stop();

    bool IsRunning() const { return m_Running; }
    ThreeJsSessionStatus GetStatus() const;
    PageResources::PageResourceContext& PageContext() { return m_PageContext; }
    BrowserShims& Shims() { return m_Shims; }
    QuickJsRuntime& JsRuntime() { return m_Runtime; }
    NativeWebGLRenderer& WebGLRenderer() { return m_WebGLRenderer; }
    const NativeWebGLRenderer& WebGLRenderer() const { return m_WebGLRenderer; }
    NativeWebGLBridge& WebGLBridge() { return m_WebGLBridge; }
    const NativeWebGLBridge& WebGLBridge() const { return m_WebGLBridge; }
    NativeWebGL2Context& WebGL2Context() { return m_WebGL2Context; }
    const NativeWebGL2Context& WebGL2Context() const { return m_WebGL2Context; }
    NativeWebGpuBridge& WebGpuBridge() { return m_WebGpuBridge; }
    const NativeWebGpuBridge& WebGpuBridge() const { return m_WebGpuBridge; }
    ThreeJsSceneMirror& SceneMirror() { return m_SceneMirror; }
    const ThreeJsSceneMirror& SceneMirror() const { return m_SceneMirror; }
    void SyncNativePathTracingFromComponent(const Components::ThreeJsScene& comp);
    void RecordGpuTimingSample(double gpuMs);

private:
    PageResources::PageResourceContext m_PageContext{0};
    ThreeJsSceneMirror m_SceneMirror;
    QuickJsRuntime m_Runtime;
    BrowserShims m_Shims;
    NativeAbiBridge m_Bridge;
    NativeWebGLRenderer m_WebGLRenderer;
    NativeWebGLBridge m_WebGLBridge;
    NativeWebGL2Context m_WebGL2Context;
    NativeWebGpuBridge m_WebGpuBridge;
    bool m_AutoExecuteStandaloneWebGL = true;

    ECS::World* m_World = nullptr;
    std::vector<ECS::EntityHandle> m_DisabledTemplateGrounds;

    bool m_Running = false;
    std::string m_EntryScript;
    std::string m_LastError;
    uint64_t m_FrameCount = 0;
    double m_EmaJsStepMs = 0.0;
    double m_EmaGpuRecordMs = 0.0;
    double m_EmaFrameMs = 0.0;
    bool m_HasPrevTickWall = false;
    std::chrono::steady_clock::time_point m_PrevTickWall{};
};

} // namespace GameEngine::ThreeJsRuntime
