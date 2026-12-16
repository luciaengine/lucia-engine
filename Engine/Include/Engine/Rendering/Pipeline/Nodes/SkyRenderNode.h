#pragma once

#include "Engine/Rendering/Pipeline/Nodes/ClearColorBackdrop.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Sky/SkyRenderer.h"
#include "Types/FlatMap.h"

#include <optional>
#include <string>

namespace GameEngine::Rendering
{
struct SkyViewLutEye;
} // namespace GameEngine::Rendering

// Explicit imports from the Rendering module (CodingStyle: no namespace-scope using-directives in headers).
namespace GameEngine::Engine::Renderer
{
using ::GameEngine::Rendering::BufferHandle;
using ::GameEngine::Rendering::IDevice;
} // namespace GameEngine::Engine::Renderer

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
class SkyRenderNode final : public IRenderPipelineNode
{
  public:
    ~SkyRenderNode() override;
    const char* GetTypeName() const override { return "SkyRender"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    // Asks for the LUT pipelines of an atmosphere sky, the Milky Way bake pipeline, the horizon ring mean
    // pipeline when the frame declares its pass, and the sky, star billboard, or clear-color backdrop pipelines.
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

    /// Publishes for targetViewId a copy of uploadedParams with the sky horizon mean in it.
    static void PatchHeightFogParamsWithSkyHorizonMean(ViewDeclare& d, Rendering::ViewId targetViewId,
                                                       const PipelineBufferBindingRG& uploadedParams);

  private:
    void RebuildPassNames(const std::string& pipelineName);

    // Build the six transient descriptor set descs once from the renderer's
    // reflected binding slots. Cached as members so the per-frame execute
    // callbacks never heap-allocate a bindings vector (the property the old
    // static Get*DSD() helpers preserved).
    void EnsureDescriptorSetDescs(const Rendering::SkyRenderer& renderer);

    // The height fog's sky fill for one view: whether the sky and the stars draw their height fog
    // variants, and the buffers and the sampler those bind.
    struct SkyHeightFog
    {
        bool Active = false;
        PipelineBufferBindingRG ViewParams{};
        PipelineBufferBindingRG Params{};
        Rendering::SamplerHandle BackdropSampler{};
    };
    // Active when the view's height fog is active (HeightFogPassKeyword), the variants were built and
    // the view's graph published the ViewParams and HeightFogParams buffers.
    static SkyHeightFog ResolveSkyHeightFog(ViewDeclare& d, const Rendering::SkyRenderer& renderer);

    // The cube the sky binds at uBackdropCube, and how the backdrop reads it.
    struct SkyBackdropCubeDraw
    {
        // The import of the cube the backdrop reads; invalid when the backdrop draws the equirectangular image.
        Rendering::RenderGraph::RGTexture Import{};
        Rendering::TextureHandle Cube{};
        Rendering::SamplerHandle Sampler{};
        // The cube's mip, its turn about +Y in radians and the scale from the cube to the backdrop's radiance.
        // A Lod below 0 draws the equirectangular image.
        float Lod = -1.0f;
        float RotationRadians = 0.0f;
        float Scale = 0.0f;
        // The cube's turn about +Y from a direction of the backdrop image, the scale from the cube's radiance to the
        // image's, and the version of the cube's content (a bake count or a texture revision): the horizon ring's
        // inputs.
        float ImageToCubeRadians = 0.0f;
        float CubeToImageScale = 0.0f;
        uint64_t BakeCount = 0;
    };
    // The prefiltered environment cube when SkyBackdropBlur is above 0 and the image-based lighting holds a baked
    // sky cube; else the backdrop texture at mip 0 when it is a cube; else the default black cube, which the
    // equirectangular draw does not read.
    static SkyBackdropCubeDraw ResolveSkyBackdropCube(Rendering::RenderGraph::RGFrame& frame,
                                                      Engine::Renderer::RenderServices& services,
                                                      const Rendering::SkySettings& settings);
    // The backdrop texture at mip 0 when it is a cube; else `draw` unchanged.
    static SkyBackdropCubeDraw ResolveSharpBackdropCube(Rendering::RenderGraph::RGFrame& frame,
                                                        const Rendering::SkySettings& settings,
                                                        SkyBackdropCubeDraw draw);
    // True when the frame writes the cube backdrop's horizon ring: the backdrop draws from a cube and a view reads
    // the backdrop's horizon (DeclaresSkyHorizonMean). Declare and DeclareForView both use it.
    static bool UsesBackdropRing(const Engine::Renderer::RenderServices& services,
                                     const Rendering::SkySettings& settings, const SkyBackdropCubeDraw& blur);
    // The blurred backdrop's horizon ring (sky_backdrop_blur_ring.comp), from the frame's persistent pool. The
    // writer in Declare and the readers in DeclareForView import the same resource by name.
    static Rendering::RenderGraph::RGTexture ImportBackdropRing(Rendering::RenderGraph::RGFrame& frame);
    // Declares the pass that writes the horizon ring from `blur`'s cube. Returns the ring, invalid when nothing
    // was declared.
    Rendering::RenderGraph::RGTexture DeclareBackdropRing(const PipelineDeclareContext& ctx,
                                                              Rendering::SkyRenderer& renderer,
                                                              const SkyBackdropCubeDraw& blur);
    // Writes the horizon ring from the prefiltered `cube` with the parameters at `paramsBuffer` + `paramsOffset`.
    void RecordBackdropRing(Rendering::RenderGraph::RGContext& passCtx, Rendering::SkyRenderer& renderer,
                                Rendering::RenderGraph::RGTexture ring, Rendering::TextureHandle cube,
                                Rendering::SamplerHandle sampler, Rendering::BufferHandle paramsBuffer,
                                uint64_t paramsOffset) const;

    // Bakes the camera's sky-view LUT, which the sky draws, for `settings` and `eye`, then stamps
    // their digest on it.
    void RecordCameraSkyViewLut(Rendering::RenderGraph::RGContext& passCtx, Rendering::SkyRenderer& renderer,
                                const Rendering::SkySettings& settings, const Rendering::SkyViewLutEye& eye,
                                uint32_t marchSteps = 64u) const;
    // Bakes the sky-view LUT `lut` for `settings` with the sky UBO at `skyBuffer` + `skyOffset`, which
    // holds the LUT's eye. Returns false when nothing was dispatched.
    bool RecordSkyViewLut(Rendering::RenderGraph::RGContext& passCtx, Rendering::SkyRenderer& renderer,
                          const Rendering::SkySettings& settings, Rendering::TextureHandle lut,
                          Rendering::BufferHandle skyBuffer, uint64_t skyOffset) const;
    // Computes the horizon ring mean of `backdropTex` into `meanBuffer`, then commits `contentKey` when
    // the camera sky-view LUT holds `cameraSkyViewDigest` (always when it is empty).
    void RecordSkyHorizonMean(Rendering::RenderGraph::RGContext& passCtx, Rendering::SkyRenderer& renderer,
                              Rendering::RenderGraph::RGBuffer meanBuffer, uint64_t contentKey,
                              std::optional<uint64_t> cameraSkyViewDigest, Rendering::TextureHandle backdropTex,
                              Rendering::SamplerHandle backdropSampler, Rendering::BufferHandle paramsBuffer,
                              uint64_t paramsOffset) const;
    // Declares the sky irradiance table's dispatch into a readback slot when the atmosphere changed.
    void DeclareSkyIrradianceTable(const PipelineDeclareContext& ctx, Rendering::SkyRenderer& renderer,
                                   const Rendering::SkySettings& settings, Rendering::RenderGraph::RGTexture trans,
                                   Rendering::RenderGraph::RGTexture multiscatter);
    // Declares the single-workgroup horizon ring mean compute pass when the backdrop changed.
    // cameraSkyViewDigest: the digest the camera sky-view LUT must hold for the pass to commit its key;
    // none for a backdrop that is not that LUT.
    void DeclareSkyHorizonMean(const PipelineDeclareContext& ctx, Rendering::SkyRenderer& renderer,
                               Rendering::RenderGraph::RGTexture backdropRg, Rendering::TextureHandle backdropTex,
                               Rendering::SamplerHandle backdropSampler, uint64_t digest,
                               std::optional<uint64_t> cameraSkyViewDigest, float azimuthOffsetRadians,
                               bool averageAlongRow);

    Rendering::BufferHandle GetOrCreatePerViewSkyUBO(Rendering::IDevice* dev, uint32_t viewKey, uint32_t slot);
    void RecordStars(Rendering::RenderGraph::RGContext& passCtx, Rendering::SkyRenderer& renderer, uint32_t viewKey,
                     uint32_t vpX, uint32_t vpY, uint32_t vpW, uint32_t vpH, const PipelineBufferBindingRG& exposure,
                     const PipelineBufferBindingRG& compensation, uint32_t starCount, uint32_t instanceCount,
                     const SkyHeightFog& fog);

    std::string m_Id;
    std::string m_Json;

    std::string m_OutputRef = Names::View::Color;

    // Cached pass names for frame-scope passes
    std::string m_CachedPipelineName;
    std::string m_TransmittancePassName;
    std::string m_MultiscatterPassName;
    std::string m_SkyViewLutPassName;
    std::string m_SkyHorizonMeanPassName;
    std::string m_SkyBackdropRingPassName;
    std::string m_SurfaceSkyViewLutPassName;
    std::string m_SkyIrradianceTablePassName;
    std::string m_MilkyWayBakePassName;

    // Per-view sky UBOs to avoid multi-view overwrites on shared buffers.
    static constexpr uint32_t kMaxFrameSlots = Rendering::IDevice::kMaxSupportedFramesInFlight;
    struct PerViewUBOs
    {
        Rendering::BufferHandle skyUBO[kMaxFrameSlots] = {};
    };
    FlatMap<uint32_t, PerViewUBOs> m_PerViewUBOs;

    Rendering::IDevice* m_Device = nullptr;
    bool m_WarnedNoComponent = false;

    // The background of a view whose sky draws nothing: its clear colour at the frame's pre-exposure.
    ClearColorBackdrop m_ClearColorBackdrop;

    // The LUT passes' transient descriptor set descs, built once from reflected binding slots. The
    // sky and star passes bind the renderer's (SkyRenderer::GetSkyRenderSetDesc).
    bool m_DescriptorSetDescsBuilt = false;
    Rendering::DescriptorSetDesc m_TransmittanceDSD;
    Rendering::DescriptorSetDesc m_MultiscatterDSD;
    Rendering::DescriptorSetDesc m_SkyViewLutDSD;
    Rendering::DescriptorSetDesc m_SkyHorizonMeanDSD;
    Rendering::DescriptorSetDesc m_SkyBackdropRingDSD;
    Rendering::DescriptorSetDesc m_SkyIrradianceTableDSD;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
