#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"

#include <cstdint>
#include <string>

namespace GameEngine::Rendering
{
struct CameraData;
struct ViewParamsUBO;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{
struct PostProcessSettings;
} // namespace GameEngine::Engine::Renderer
namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
// Uploads per-view camera parameters required by compute passes (Forward+).
//
// Writes a std140 uniform buffer with:
//   mat4 uInvProj;
//   mat4 uView;
//
// JSON shape:
// {
//   "id": "ViewParamsUpload",
//   "type": "ViewParamsUpload",
//   "enabled": true,
//   "buffer": "ViewParams" // optional (default "ViewParams")
// }
class ViewParamsUploadNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "ViewParamsUpload"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;

    // ge_mipBiasParams[0]: TAAU texture-sharpness compensation, derived from the
    // ACTUAL internal/display extent ratio — log2(renderWidth/outputWidth),
    // clamped to [-2, 0]. Exactly 0.0 whenever the view is not upscaling
    // (renderWidth >= outputWidth, or either extent is zero) — the scale-1.0
    // byte-neutrality invariant RenderPipelineDeclareTests pins.
    static float ComputeTaauMipBias(uint32_t renderWidth, uint32_t outputWidth);

    // Writes the ViewParams fields that the camera and the raster extent set: the matrices, the eye,
    // the render origin, the depth terms, ge_viewRanges.xyz and ge_screenSize. The other fields stay.
    // cullingRange is the far distance of the light clusters, in meters.
    static void PackCameraFields(const Rendering::CameraData& camera, float cullingRange, uint32_t width,
                                 uint32_t height, Rendering::ViewParamsUBO& ubo);

    /// Fills the ViewParams of `viewId` for this frame, with the exposure of `post`, and advances the view's
    /// temporal history. A view drawn without a pipeline of its own (a planar mirror) uses it too.
    /// @return false when the view has no camera; `out` is then unchanged.
    static bool Build(Rendering::RenderGraph::RGFrame& frame, RenderServices& services, Rendering::ViewId viewId,
                      uint32_t renderWidth, uint32_t renderHeight, uint32_t outputWidth,
                      const PostProcessSettings& post, Rendering::ViewParamsUBO& out);

  private:
    std::string m_Id;
    std::string m_Json;
    std::string m_BufferRef = "ViewParams";
    // True once this node warned that the device gave no upload memory for the shadow views' copy of ViewParams.
    bool m_WarnedShadowUploadFailed = false;
};
} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
