#pragma once

#include "BrowserShims.h"
#include "NativeAbiBridge.h"
#include "QuickJsRuntime.h"

#include "Engine/PageResources/PageResourceContext.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace GameEngine
{
class HostViews;
namespace ECS
{
class World;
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
    VirtualViewportConfig Viewport;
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

private:
    PageResources::PageResourceContext m_PageContext{0};
    QuickJsRuntime m_Runtime;
    BrowserShims m_Shims;
    NativeAbiBridge m_Bridge;

    bool m_Running = false;
    std::string m_EntryScript;
    std::string m_LastError;
    uint64_t m_FrameCount = 0;
};

} // namespace GameEngine::ThreeJsRuntime
