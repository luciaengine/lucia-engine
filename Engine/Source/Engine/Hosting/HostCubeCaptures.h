#pragma once

#include "Engine/Hosting/HostViews.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace GameEngine
{
namespace Engine::Renderer
{
class CubeFaceCapture;
class RenderServices;
} // namespace Engine::Renderer

/// @brief The cube captures of host frames, each through a CubeFaceCapture pooled by its target. A capture arms one
/// frame and draws at the first frame whose extraction fed it; until then it stays pending, and a later record of
/// the same target replaces it. A drawn capture writes all six faces of its target. Main thread only.
class HostCubeCaptures final
{
  public:
    HostCubeCaptures(Engine::Renderer::RenderServices& renderServices, Engine::Renderer::RenderTargetTextures& targets);
    ~HostCubeCaptures();
    HostCubeCaptures(const HostCubeCaptures&) = delete;
    HostCubeCaptures& operator=(const HostCubeCaptures&) = delete;

    void Record(const HostCubeCaptureRecord& record);
    bool HasPending() const;
    /// Arms each pending capture in the world `worldId`. Call once per host frame, before the frame's extraction
    /// is declared.
    void Arm(uint64 worldId);
    /// True when a pending capture can draw in this frame.
    bool HasFed() const;
    /// Declares every pending capture that can draw. Returns the targets they wrote, in `frame`.
    std::span<const Rendering::RenderGraph::RGTexture> Declare(Rendering::RenderGraph::RGFrame& frame);
    /// Releases the captures of destroyed targets and those that drew nothing for kRetireFrames frames.
    void EndFrame();

  private:
    /// A pooled capture that draws nothing for this many frames is released.
    static constexpr uint64 kRetireFrames = 60;

    struct Capture
    {
        Engine::Renderer::RenderTargetTextureHandle Target{};
        std::unique_ptr<Engine::Renderer::CubeFaceCapture> Faces;
        std::optional<HostCubeCaptureRecord> Pending;
        uint64 LastFrame = 0;
    };

    Capture& FindOrAdd(Engine::Renderer::RenderTargetTextureHandle target);
    bool DeclareCapture(Rendering::RenderGraph::RGFrame& frame, Capture& capture);

    Engine::Renderer::RenderServices& m_RenderServices;
    Engine::Renderer::RenderTargetTextures& m_Targets;
    std::vector<Capture> m_Captures;
    std::vector<Rendering::RenderGraph::RGTexture> m_Written;
    uint64 m_WorldId = 0;
    uint64 m_FrameCount = 0;
};

} // namespace GameEngine
