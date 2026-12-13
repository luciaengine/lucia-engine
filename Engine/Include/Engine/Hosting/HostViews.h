#pragma once

#include "ECS/Entity.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/RenderTargetTextures.h"
#include "Mathematics/RectInt.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <optional>
#include <string>
#include <vector>

namespace GameEngine
{
namespace ECS
{
class World;
}
namespace Engine::Renderer
{
class RenderServices;
}

/// One view of a host frame: a camera of the primary world drawn into a rect of a render target or of the
/// canvas. Rects are in destination pixels with row 0 the first row in memory. A render target keeps the GL
/// row order (its row 0 is the bottom of the image), so a GL rect maps to it unchanged; a GL rect on the
/// canvas has Y = canvas height - y - height.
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

/**
 * @brief The views a host draws in one engine frame, in record order: each one a full pipeline view at the
 * size of its viewport, composited into its rect of a render target or of a canvas-size image that the host
 * then finalizes once. A view that samples a render target an earlier view wrote in the frame sees this
 * frame's content. Main thread only.
 *
 * A render target's view has no look and no display transform (scene-linear, exposure 1), and no ambient
 * occlusion, screen-space reflections, bloom, volumetric fog or temporal anti-aliasing. Views are pooled by
 * camera, target and viewport, so a view keeps its history while its record order changes; a pooled view
 * that no frame records for kRetireFrames frames is released.
 */
class HostViews final
{
  public:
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
    bool HasRecords() const { return !m_Records.empty(); }
    /// The one record when the frame is a single view of the whole canvas with no scissor: the host draws it
    /// as its own view, with no composite, so the frame is the frame of a host with no records. Else null.
    const HostViewRecord* SingleCanvasView(uint32 canvasWidth, uint32 canvasHeight) const;

    /// Publishes each record's camera, size, anti-aliasing and post state onto a pooled view. A record whose
    /// camera entity has no Camera is dropped with one warning. Call before DeclareTargets.
    void PrepareViews(ECS::World& world, uint32 canvasWidth, uint32 canvasHeight);
    /// Imports each prepared view's targets into `frame`, and points params.ViewTargets and params.ViewStages
    /// at them; the stage callback declares the composites. The span stays valid until EndFrame.
    void DeclareTargets(Rendering::RenderGraph::RGFrame& frame,
                        Engine::Renderer::FrameOrchestrator::FrameGraphBuildParamsRG& params);
    /// After BuildFrameGraph: the canvas image, RGBA16F at the canvas size, in the pipeline's output space. It
    /// starts each frame transparent, as a drawing buffer that is not preserved does: with no canvas view in the
    /// frame, the call declares its clear.
    Rendering::RenderGraph::RGTexture CanvasImage(Rendering::RenderGraph::RGFrame& frame);
    /// Ends the host's frame, with or without records: clears the records and releases the pooled views that no
    /// frame recorded for kRetireFrames frames.
    void EndFrame();

  private:
    struct PooledView
    {
        ECS::EntityHandle Camera{};
        Engine::Renderer::RenderTargetTextureHandle Target{};
        Mathematics::RectInt Viewport{};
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
    void DeclareComposite(Rendering::RenderGraph::RGFrame& frame, size_t frameView);
    Rendering::RenderGraph::RGTexture ImportCanvas(Rendering::RenderGraph::RGFrame& frame) const;
    void ReleasePooledView(PooledView& pooled);

    Engine::Renderer::RenderServices& m_RenderServices;
    Engine::Renderer::RenderTargetTextures m_Targets;
    std::vector<HostViewRecord> m_Records;
    std::vector<PooledView> m_Pool;
    std::vector<FrameView> m_FrameViews;
    std::vector<Engine::Renderer::Pipeline::ViewTargetsRG> m_ViewTargets;
    std::vector<uint32_t> m_StageEnds;
    Rendering::RenderGraph::RGTexture m_Canvas{};
    uint32 m_CanvasWidth = 0;
    uint32 m_CanvasHeight = 0;
    bool m_CanvasCleared = false;
    uint64 m_FrameCount = 0;
    bool m_WarnedMissingCamera = false;
};

} // namespace GameEngine
