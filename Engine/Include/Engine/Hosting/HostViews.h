#pragma once

#include "ECS/Entity.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Mathematics/RectInt.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/RenderLayerMask.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine
{
namespace ECS
{
class World;
}
class HostCubeCaptures;
namespace Engine::Renderer
{
class RenderServices;
}

/// One view of a host frame: a camera of the primary world drawn into a rect of a render target or of the canvas.
/// Rects are in destination pixels, row 0 first in memory. A target's row 0 is the image bottom, as in GL; a GL
/// rect on the canvas has Y = canvas height - y - height.
struct HostViewRecord
{
    ECS::EntityHandle Camera{};
    /// Invalid: the canvas.
    Engine::Renderer::RenderTargetTextureHandle Target{};
    Mathematics::RectInt Viewport{};
    /// Empty: no scissor.
    Mathematics::RectInt Scissor{};
    /// The destination clears to it first, and the view's background is this colour. Empty: the view
    /// composites with premultiplied alpha over what the destination holds.
    std::optional<ColorLinear> Clear{};
    /// Empty: the camera's Visible Layers.
    std::optional<Rendering::RenderLayerMask> Layers{};
    /// A render target's view draws at 1 or 4 samples. A canvas view takes the camera's anti-aliasing.
    uint32 Samples = 1;
};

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

/// @brief The views a host draws in one engine frame, in record order, each a full pipeline view composited into
/// its rect of a render target or of the canvas. A view sees what an earlier view of the frame wrote into a target.
/// Pooled by camera, target and viewport size. Main thread only.
class HostViews final
{
  public:
    /// A pooled view that no frame records for this many frames is released.
    static constexpr uint64 kRetireFrames = 60;

    explicit HostViews(Engine::Renderer::RenderServices& renderServices);
    /// Releases every pooled view and camera and frees the render targets.
    ~HostViews();
    HostViews(const HostViews&) = delete;
    HostViews& operator=(const HostViews&) = delete;

    /// The render targets that records name.
    Engine::Renderer::RenderTargetTextures& Targets() { return m_Targets; }

    /// Appends a view to the next frame. The host's next frame takes every record and clears the list.
    void Record(const HostViewRecord& record);
    /// Asks for a cube capture of the primary world into a cube target. The capture draws before every view of the
    /// frame, so those views sample the cube it wrote; its first record draws one frame late.
    void RecordCubeCapture(const HostCubeCaptureRecord& record);
    bool HasRecords() const;
    /// The one record when the frame is a single view of the whole canvas with no scissor: the host draws it
    /// as its own view, with no composite, so the frame is the frame of a host with no records. Else null.
    const HostViewRecord* SingleCanvasView(uint32 canvasWidth, uint32 canvasHeight) const;

    /// Publishes each record's camera onto a pooled view; a render target's view is scene-linear at exposure 1,
    /// with no look, AO, SSR, bloom, volumetric fog or TAA. Drops a record with no Camera. Call before DeclareTargets.
    void PrepareViews(ECS::World& world, uint32 canvasWidth, uint32 canvasHeight);
    /// Imports each prepared view's targets into `frame`, and points params.ViewTargets and params.ViewStages
    /// at them; the stage callback declares the composites. The span stays valid until EndFrame.
    void DeclareTargets(Rendering::RenderGraph::RGFrame& frame,
                        Engine::Renderer::FrameOrchestrator::FrameGraphBuildParamsRG& params);
    /// After BuildFrameGraph: the canvas image, RGBA16F at the canvas size, in the pipeline's output space. A frame
    /// with no canvas view re-presents the last composite; a canvas that holds no composite is transparent.
    /// drawnOver: a later pass draws on the image, so the call returns a copy and the canvas stays unchanged.
    Rendering::RenderGraph::RGTexture CanvasImage(Rendering::RenderGraph::RGFrame& frame, bool drawnOver);
    /// Ends the host's frame, with or without records: clears the records and releases the pooled views that no
    /// frame recorded for kRetireFrames frames.
    void EndFrame();

  private:
    struct PooledView
    {
        ECS::EntityHandle Camera{};
        Engine::Renderer::RenderTargetTextureHandle Target{};
        int32_t Width = 0;
        int32_t Height = 0;
        Rendering::ViewId View = 0;
        Rendering::CameraId CameraId = 0;
        uint64 LastFrame = 0;
        std::string ColorName;
        std::string DepthName;
        std::string ResolveName;
    };
    struct FrameView
    {
        HostViewRecord Record{};
        size_t Pooled = 0;
        uint32 Samples = 1;
    };

    size_t AcquirePooledView(const HostViewRecord& record);
    void PrepareTargetView(const FrameView& view, uint64 worldId);
    void DeclareStageComposites(Rendering::RenderGraph::RGFrame& frame, uint32 stage);
    void DeclareCubeCaptures(Rendering::RenderGraph::RGFrame& frame);
    void DeclareComposite(Rendering::RenderGraph::RGFrame& frame, size_t frameView);
    Rendering::RenderGraph::RGTexture ImportCanvas(Rendering::RenderGraph::RGFrame& frame, bool& fresh) const;
    void ReleasePooledView(PooledView& pooled);

    Engine::Renderer::RenderServices& m_RenderServices;
    Engine::Renderer::RenderTargetTextures m_Targets;
    std::unique_ptr<HostCubeCaptures> m_CubeCaptures;
    // A cube capture can draw this frame: the frame's first stage holds no view, and a frame of only a capture
    // still declares its stages.
    bool m_CubeStage = false;
    std::vector<HostViewRecord> m_Records;
    std::vector<PooledView> m_Pool;
    std::vector<FrameView> m_FrameViews;
    std::vector<Engine::Renderer::Pipeline::ViewTargetsRG> m_ViewTargets;
    std::vector<uint32_t> m_StageEnds;
    Rendering::RenderGraph::RGTexture m_Canvas{};
    uint32 m_CanvasWidth = 0;
    uint32 m_CanvasHeight = 0;
    // A clear or a composite wrote the canvas in this frame.
    bool m_CanvasWritten = false;
    // The pool gave a new canvas image in this frame: it holds no composite.
    bool m_CanvasFresh = false;
    // The last frame presented the canvas.
    bool m_CanvasHoldsLastFrame = false;
    uint64 m_FrameCount = 0;
    bool m_WarnedMissingCamera = false;
};

} // namespace GameEngine
