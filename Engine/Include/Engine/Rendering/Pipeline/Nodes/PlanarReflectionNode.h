#pragma once
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include <memory>
#include "Types/FlatMap.h"
namespace GameEngine::Rendering
{
struct CameraData;
class RGBufferReadbackTicket;
}

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
class PlanarReflectionNode final : public IRenderPipelineNode
{
public:
    ~PlanarReflectionNode() override;
    const char* GetTypeName() const override { return "PlanarReflection"; }
    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    // HDR stitch-through consumers may render in-place (e.g. SunGlare) when
    // SSR is inactive. The composite must support graphics as well as compute.
    static Rendering::TextureDesc CompositeTargetDesc(uint32_t width, uint32_t height);
private:
    struct DemandFeedback
    {
        std::shared_ptr<Rendering::RGBufferReadbackTicket> Ticket;
        uint64_t NextProbe = 0;
        uint64_t LastUsed = 0;
        bool Bypass = false;
    };
    struct DemandMap
    {
        Rendering::RenderGraph::RGBuffer Tiles{};
        int32_t Width = 0;
        int32_t Height = 0;
        int32_t RowWords = 0;
        uint32_t Bytes = 0;
    };
    void ResolveFeedback(DemandFeedback& feedback, uint64_t frame);
    DemandMap DeclareDemand(ViewDeclare& view, uint32_t index, float scale, float blurSigma,
                            Rendering::RenderGraph::RGTexture depth, Rendering::RenderGraph::RGTexture normal,
                            PipelineBufferBindingRG viewParams, PipelineBufferBindingRG planeParams);
    Rendering::RenderGraph::RGBuffer DeclareVisibility(ViewDeclare& view, uint32_t index, Rendering::ViewId mirror,
        const Rendering::CameraData& reflected, DemandMap map, DemandFeedback& feedback, bool probe);
    FlatMap<uint64_t, DemandFeedback> m_DemandFeedback;
    void LoadShader(Rendering::IDevice* device);
    Rendering::RenderGraph::RGTexture BlurCapture(ViewDeclare& d,
        Rendering::RenderGraph::RGTexture source, float sigma, uint32_t index);
    Rendering::ComputePipelineId m_VisibilityPipeline{};
    Rendering::DescriptorSetLayoutDesc m_VisibilityLayout{};
    std::unique_ptr<Rendering::ShaderMeta> m_VisibilityMeta;
    Rendering::ComputePipelineId m_DemandPipeline{};
    Rendering::DescriptorSetLayoutDesc m_DemandLayout{};
    std::unique_ptr<Rendering::ShaderMeta> m_DemandMeta;
    Rendering::ComputePipelineId m_BlurPipeline{};
    Rendering::DescriptorSetLayoutDesc m_BlurLayout{};
    std::unique_ptr<Rendering::ShaderMeta> m_BlurMeta;
    std::string m_Input = "SceneColor";
    std::string m_Output = "HDRPlanar";
    Rendering::IDevice* m_Device = nullptr;
    Rendering::ComputePipelineId m_Pipeline{};
    Rendering::DescriptorSetLayoutDesc m_Layout{};
    std::unique_ptr<Rendering::ShaderMeta> m_Meta;
    Rendering::SamplerHandle m_Sampler{};
};
}
