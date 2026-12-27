#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"

#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view node for ComicOutlineEffect.
// Runs an optional depth-equal ComicAnchor pass when object-space ("sticky") anchoring or per-layer
// outline/hatch masking is requested, resolving MSAA integer layer masks via a small compute pass,
// then runs the fullscreen comic outline & hatching shader using a std140 UBO.
//
// Configured via .rendergraph JSON:
// { "type": "ComicOutline", "enabled": true, "input": "HDRHeatDistortion", "output": "HDRComicOutline",
//   "depth": "View.DepthResolved", "normalRoughness": "View.NormalRoughness.Written", "hdrInput": true }
class ComicOutlineNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "ComicOutline"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    bool EnsurePipelines(Rendering::IDevice& device);
    bool EnsureFallbacks(Rendering::RenderGraph::RGFrame& frame, Rendering::IDevice& device,
                         Rendering::RenderGraph::RGTexture& outAnchorFallback,
                         Rendering::RenderGraph::RGTexture& outMaskFallback);

    std::string m_Id = "ComicOutline";
    std::string m_InputKey = "HDRHeatDistortion";
    std::string m_DepthKey = "View.DepthResolved";
    std::string m_NormalKey = "View.NormalRoughness.Written";
    std::string m_OutputKey = "HDRComicOutline";
    bool m_HdrInput = true;

    bool m_PipelinesAttempted = false;
    bool m_PipelinesReady = false;

    Rendering::GraphicsPipelineId m_AnchorStaticPipeId{};
    Rendering::GraphicsPipelineId m_AnchorSkinnedPipeId{};
    Rendering::DescriptorSetDesc m_AnchorSkinnedSet0Desc{};

    Rendering::ComputePipelineId m_IdResolvePipeId{};
    Rendering::DescriptorSetDesc m_IdResolveSet0Desc{};

    Rendering::GraphicsPipelineId m_EdgesPipeId{};
    Rendering::DescriptorSetDesc m_EdgesSet0Desc{};

    Rendering::GraphicsPipelineId m_OutlinePipeId{};
    Rendering::DescriptorSetDesc m_OutlineSet0Desc{};

    bool m_FallbacksUploaded = false;
    Rendering::TextureHandle m_LastAnchorFallbackHandle{};
    Rendering::TextureHandle m_LastMaskFallbackHandle{};
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
