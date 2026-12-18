#pragma once

#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureMapping.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/RenderGraph/RGReadbackRing.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"

namespace GameEngine::Engine::Renderer
{
struct RuntimeVirtualTextureDepthFeedback
{
    struct Stamp
    {
        Rendering::ViewId View;
        uint64 Sequence;
        Mathematics::Vector4 Eye;
        Mathematics::Vector3 Forward;
        Mathematics::Vector3 Up;
        Mathematics::Vector2 ProjectionScale;
    };

    Rendering::RenderGraph::RGReadbackRing<Stamp> Ring;
    std::vector<RuntimeVirtualTexturePageKey> Pages;
    Stamp Last{};
    Stamp Requested{};
    std::vector<uint32> PreviousSamples;
    std::vector<uint32> Keys;
    std::vector<uint16> Counts;

    bool NeedsRefresh(const RuntimeVirtualTextureMapping& mapping, const Stamp& current) const;
    bool Update(Rendering::IDevice& device, const RuntimeVirtualTextureMapping& mapping, const Stamp& current);
};

class RuntimeVirtualTextureDepthPipeline
{
  public:
    void Record(Rendering::IDevice& device, Rendering::RenderGraph::RGFrame& frame,
                Rendering::RenderGraph::RGTexture depth, const Rendering::CameraData& camera,
                const RuntimeVirtualTextureMapping& mapping, RuntimeVirtualTextureDepthFeedback& feedback,
                RuntimeVirtualTextureDepthFeedback::Stamp stamp);
    void Release(Rendering::IDevice* device);

  private:
    bool Initialize(Rendering::IDevice& device);
    bool m_Attempted = false;
    Rendering::ShaderMeta m_Meta{};
    Rendering::DescriptorSetLayoutDesc m_Layout{};
    Rendering::ComputePipelineId m_Pipeline{};
    Rendering::SamplerHandle m_Sampler{};
};
} // namespace GameEngine::Engine::Renderer
