#pragma once

#include "Engine/Rendering/WorldRendererExtension.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Color.h"
#include "Types/Types.h"
#include "UI/UITextureSpace.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace GameEngine
{
class AssetManager;
namespace ECS
{
class SystemScheduleBuilder;
class World;
} // namespace ECS
} // namespace GameEngine

namespace GameEngine::Engine::Renderer
{

class SceneResolveService;

/// Inputs handed to IWorldRenderer::Initialize.
struct RendererInitContext
{
    Rendering::IDevice* Device = nullptr;
    AssetManager* Assets = nullptr;
};

/// Per-frame host services passed into IWorldRenderer::BeginWorldUpdate.
struct WorldUpdateContext
{
    SceneResolveService* SceneResolves = nullptr;
    std::chrono::microseconds ResolveSlice{0};
    std::chrono::microseconds* LastResolveStepTime = nullptr;
};

/// Per-view frame input passed into IWorldRenderer::RenderViews.
struct ViewRenderRequest
{
    Rendering::ViewId View = 0;
    ECS::World* World = nullptr;
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t SampleCount = 1;
    ColorLinear ClearColor{0.02f, 0.02f, 0.02f, 1.0f};
};

/// Per-view frame output returned by IWorldRenderer::RenderViews.
struct ViewRenderOutput
{
    Rendering::ViewId View = 0;
    Rendering::RenderGraph::RGTexture FinalColor{};
    Rendering::RenderGraph::RGTexture Depth{};
    ::GameEngine::UI::UITextureSpace ColorSpace = ::GameEngine::UI::UITextureSpace::DisplayLinearSdr();
    bool PixelPerfectCrossing = false;
};

/// Frame-wide timing metadata passed into IWorldRenderer::RenderViews.
struct FrameRenderContext
{
    float DeltaTimeSeconds = 0.0f;
    uint64_t FrameIndex = 0;
};

/// Coarse-grained contract for a swappable world renderer running on IDevice and RGFrame.
/// Virtual dispatch stays at lifecycle, world-tick, and view boundaries only.
class IWorldRenderer
{
  public:
    virtual ~IWorldRenderer() = default;

    virtual bool Initialize(const RendererInitContext& context) = 0;
    virtual void Shutdown() = 0;
    virtual Rendering::IDevice* GetDevice() const = 0;

    virtual void RegisterWorldHooks(ECS::World& /*world*/) {}
    virtual void AddExtractionSystems(ECS::SystemScheduleBuilder& /*schedule*/) {}

    /// Runs before ECS systems update. Return false to suppress this tick (for example during device recovery).
    virtual bool BeginWorldUpdate(ECS::World& /*world*/, float32 /*deltaTime*/,
                                  WorldUpdateContext& /*context*/)
    {
        return true;
    }
    virtual void EndWorldUpdate(ECS::World& /*world*/) {}

    virtual Rendering::ViewId CreateView(std::string_view /*debugName*/) { return 0; }
    virtual void DestroyView(Rendering::ViewId /*viewId*/) {}

    virtual std::span<const ViewRenderOutput> RenderViews(
        Rendering::RenderGraph::RGFrame& /*frame*/,
        std::span<const ViewRenderRequest> /*requests*/,
        const FrameRenderContext& /*context*/)
    {
        return {};
    }

    virtual void OnFrameSubmitted(Rendering::RenderGraph::RGFrame& /*frame*/,
                                  const Rendering::IDevice::GpuSyncToken& /*token*/)
    {
    }
    virtual void OnFrameStreamRetired(Rendering::RenderGraph::RGFrame& /*frame*/) {}

    virtual void* QueryExtension(WorldRendererExtensionId /*id*/) { return nullptr; }

    template <typename T>
    T* GetExtension()
    {
        return static_cast<T*>(QueryExtension(T::kExtensionId));
    }
};

using WorldRendererFactory = std::function<std::unique_ptr<IWorldRenderer>()>;

} // namespace GameEngine::Engine::Renderer
