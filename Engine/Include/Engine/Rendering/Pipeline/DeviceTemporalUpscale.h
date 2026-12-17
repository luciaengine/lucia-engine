#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"

#include "Mathematics/Matrix4x4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/TemporalDenoisedUpscaler.h"
#include "Rendering/Core/TemporalUpscaler.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>

namespace GameEngine::Engine::Renderer::Pipeline
{

/// The temporal upscale of a TAA view (render scale below 1) through the upscaler the device provides
/// (IDevice::CreateTemporalUpscaler). Three passes per view and frame:
///   TemporalUpscalePrepare (internal extent): the color at the reference pre-exposure, motion for
///     every pixel and the tonemap's exposure (temporal_upscale_prepare.comp).
///   TemporalUpscale: the device upscaler; it keeps its own history.
///   TemporalUpscaleRestore (display extent): the output back at this frame's pre-exposure.
/// The reference pre-exposure is the newest P the CPU read back (ExposureReadbackFeature). It lets the
/// upscaler keep one history space when P changes, which only the GPU knows on the frame it changes.
class DeviceTemporalUpscale
{
  public:
    struct Inputs
    {
        Rendering::RenderGraph::RGTexture Color;        // internal extent, at this frame's pre-exposure
        Rendering::RenderGraph::RGTexture Depth;        // internal extent, reverse-Z
        Rendering::RenderGraph::RGTexture Motion;       // ViewMotionVectors: movers only
        Rendering::RenderGraph::RGTexture ReactiveMask; // optional internal-extent mask suppressing ghosting
        Rendering::RenderGraph::RGTexture AlbedoMetallic;  // optional G-buffer albedo.rgb + metallic.a
        Rendering::RenderGraph::RGTexture NormalRoughness; // optional G-buffer normal.xyz + roughness.w
        Rendering::RenderGraph::RGTexture Output;       // display extent
        PipelineBufferBindingRG Exposure;
        uint32_t RenderWidth = 0;
        uint32_t RenderHeight = 0;
        uint32_t OutputWidth = 0;
        uint32_t OutputHeight = 0;
        // ViewRegistry::ViewAntiAliasing::JitterX/Y: texels of the internal extent.
        float JitterX = 0.0f;
        float JitterY = 0.0f;
        float FrameTimeMilliseconds = 0.0f;
        float CameraNearMeters = 0.0f;
        float CameraFarMeters = 0.0f;
        float VerticalFovRadians = 0.0f;
        // Unjittered.
        Mathematics::Matrix4x4 ViewMatrix = Mathematics::Matrix4x4::Identity();
        Mathematics::Matrix4x4 ProjMatrix = Mathematics::Matrix4x4::Identity();
        Mathematics::Matrix4x4 InvViewProj;
        Mathematics::Matrix4x4 PrevViewProj;
        bool HistoryValid = false;
        // The CPU certified camera and content unchanged: zero motion.
        bool StationaryScene = false;
    };

    DeviceTemporalUpscale() = default;
    ~DeviceTemporalUpscale();
    DeviceTemporalUpscale(const DeviceTemporalUpscale&) = delete;
    DeviceTemporalUpscale& operator=(const DeviceTemporalUpscale&) = delete;

    /// Declares the three passes of the view. False, with nothing declared, when the device has no
    /// upscaler for the view's extents or the shaders are not staged yet: the caller upscales with its
    /// own resolve.
    bool Declare(ViewDeclare& d, const Inputs& inputs);

    /// Schedules declare-time compilation of the compute pipelines this upscaler binds.
    void RequestPipelinesAhead(Rendering::IDevice& device, uint32_t viewId = 0u,
                               bool includePreparedDepth = false,
                               bool includeDenoisedUnpack = false);

    /// Drops the view's upscaler, after a frame of the view that did not upscale through it.
    void Forget(uint32_t viewId);

    /// The jitter and motion scale of an upscaler frame (TemporalUpscalerFrame) for the engine's
    /// conventions: ViewAntiAliasing texel jitter (ApplyNdcJitter moves the image by +X right and +Y
    /// up) and ViewMotionVectors viewport-UV motion, current minus previous.
    static void SetEngineConventions(Rendering::TemporalUpscalerFrame& frame, float jitterX, float jitterY,
                                     uint32_t renderWidth, uint32_t renderHeight);

  private:
    struct FrameStatus
    {
        bool Prepared = false;
        bool Encoded = false;
    };

    struct ViewUpscaler
    {
        Rendering::TemporalUpscalerDesc Desc;
        // Shared with the passes that encode it: a later frame may replace it before they run.
        std::unique_ptr<Rendering::ITemporalUpscaler> Upscaler;
        bool Failed = false;
        bool HasSubmittedHistory = false;
    };

    struct ViewDenoisedUpscaler
    {
        Rendering::TemporalDenoisedUpscalerDesc Desc;
        std::unique_ptr<Rendering::ITemporalDenoisedUpscaler> Upscaler;
        bool Failed = false;
        bool HasSubmittedHistory = false;
    };

    // What the prepare pass writes for the upscaler.
    struct PreparedTextures
    {
        Rendering::RenderGraph::RGTexture Color;
        Rendering::RenderGraph::RGTexture Motion;
        Rendering::RenderGraph::RGTexture Exposure; // 1x1
        Rendering::RenderGraph::RGTexture Depth;
    };

    bool EnsureLoaded(Rendering::IDevice* device);
    bool EnsurePrepareDepthLoaded(Rendering::IDevice* device);
    bool EnsureUnpackGbufferLoaded(Rendering::IDevice* device);
    std::shared_ptr<ViewUpscaler> AcquireUpscaler(Rendering::IDevice& device, uint32_t viewId,
                                                  const Rendering::TemporalUpscalerDesc& desc,
                                                  bool& outCreated);
    std::shared_ptr<ViewDenoisedUpscaler> AcquireDenoisedUpscaler(Rendering::IDevice& device, uint32_t viewId,
                                                                  const Rendering::TemporalDenoisedUpscalerDesc& desc,
                                                                  bool& outCreated);
    bool TryDeclareDenoised(ViewDeclare& d, const Inputs& inputs);
    bool DeclarePrepare(ViewDeclare& d, const Inputs& inputs, const PreparedTextures& prepared,
                        float referencePreExposure, FrameStatus* status);
    void DeclareRestore(ViewDeclare& d, const Inputs& inputs, Rendering::RenderGraph::RGTexture upscaled,
                        float referencePreExposure, FrameStatus* status);

    Rendering::ComputePipelineId m_PreparePipelineId{};
    std::unique_ptr<Rendering::ShaderMeta> m_PrepareMeta;
    Rendering::DescriptorSetLayoutDesc m_PrepareSet0Layout{};
    Rendering::ComputePipelineId m_PrepareDepthPipelineId{};
    std::unique_ptr<Rendering::ShaderMeta> m_PrepareDepthMeta;
    Rendering::DescriptorSetLayoutDesc m_PrepareDepthSet0Layout{};
    Rendering::ComputePipelineId m_RestorePipelineId{};
    std::unique_ptr<Rendering::ShaderMeta> m_RestoreMeta;
    Rendering::DescriptorSetLayoutDesc m_RestoreSet0Layout{};
    Rendering::ComputePipelineId m_UnpackGbufferPipelineId{};
    std::unique_ptr<Rendering::ShaderMeta> m_UnpackGbufferMeta;
    Rendering::DescriptorSetLayoutDesc m_UnpackGbufferSet0Layout{};
    Rendering::SamplerHandle m_Sampler{};
    Rendering::SamplerHandle m_LinearSampler{};
    // The device the sampler was created on, for the destructor.
    Rendering::IDevice* m_Device = nullptr;

    FlatMap<uint32_t, std::shared_ptr<ViewUpscaler>> m_Upscalers;
    FlatMap<uint32_t, std::shared_ptr<ViewDenoisedUpscaler>> m_DenoisedUpscalers;
    // A device that made no upscaler for a desc is not asked again for that desc.
    Rendering::TemporalUpscalerDesc m_RefusedDesc{};
    bool m_HasRefusedDesc = false;
    Rendering::TemporalDenoisedUpscalerDesc m_RefusedDenoisedDesc{};
    bool m_HasRefusedDenoisedDesc = false;
    bool m_WarnedBindingMismatch = false;
};

} // namespace GameEngine::Engine::Renderer::Pipeline
