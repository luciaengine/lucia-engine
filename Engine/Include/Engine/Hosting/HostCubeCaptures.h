#pragma once

#include "Engine/Rendering/RenderTargetTextures.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/RenderLayerMask.h"
#include "Types/Color.h"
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

/// One cube capture of a host frame: the primary world drawn from a point into the six faces of a cube render target.
struct HostCubeCaptureRecord
{
    /// A cube render target (RenderTargetTextureDesc::Cube) in R16G16B16A16_FLOAT.
    Engine::Renderer::RenderTargetTextureHandle Target{};
    Mathematics::WorldPosition Position{};
    /// The near plane and the far plane of the six 90-degree faces, in meters.
    float Near = 0.1f;
    float Far = 1000.0f;
    /// Empty: every layer.
    std::optional<Rendering::RenderLayerMask> Layers{};
    /// The color of a face where it draws no sky and no surface.
    ColorLinear Background{0.0f, 0.0f, 0.0f, 1.0f};
};

/// @brief The cube captures of host frames, each through a CubeFaceCapture pooled by its target. A capture arms one
/// frame and draws at the first frame whose extraction fed it; until then it stays pending, and a later record of
/// the same target replaces it. A drawn capture writes all six faces of its target. Main thread only.
class HostCubeCaptures final
{
  public:
    /// A pooled capture that draws nothing for this many frames is released.
    static constexpr uint64 kRetireFrames = 60;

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
