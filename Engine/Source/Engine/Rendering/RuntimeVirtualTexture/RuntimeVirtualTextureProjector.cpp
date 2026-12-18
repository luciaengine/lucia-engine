#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureProjector.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

bool RuntimeVirtualTextureProjector::Initialize(Rendering::IDevice& device)
{
    Release(&device);

    Rendering::ShaderPackage package{};
    std::string error;
    if (!Rendering::LoadShaderPkg("Shaders/runtime_virtual_texture_project.shaderpkg",
                                  device.PreferredShaderSource(), package, &error))
        return false;
    const auto csIt = package.stageBytes.find("cs");
    if (csIt == package.stageBytes.end() || csIt->second.empty())
        return false;

    Rendering::SamplerDesc repeatDesc =
        Rendering::SamplerDesc::MaterialLinearRepeat("RuntimeVirtualTexture.LayerRepeat");
    repeatDesc.maxAnisotropy = 1.0f;
    m_RepeatSampler = device.CreateSampler(repeatDesc);
    Rendering::SamplerDesc clampDesc =
        Rendering::SamplerDesc::MaterialLinearClamp("RuntimeVirtualTexture.WeightClamp");
    clampDesc.maxAnisotropy = 1.0f;
    m_ClampSampler = device.CreateSampler(clampDesc);
    if (!m_RepeatSampler.IsValid() || !m_ClampSampler.IsValid())
    {
        Release(&device);
        return false;
    }

    m_Layout = Rendering::DescriptorSetLayoutDesc{};
    m_Layout.debugName = "RuntimeVirtualTextureProjectionSet0";
    auto addBinding = [this](uint32_t binding, Rendering::DescriptorType type, uint32_t count)
    {
        Rendering::DescriptorBinding b{};
        b.binding = binding;
        b.type = type;
        b.count = count;
        b.shaderStages = Rendering::kShaderStageCompute;
        b.imageDim = 2u;
        if (type == Rendering::DescriptorType::Texture)
        {
            b.imageFilterableFloat = true;
        }
        if (type == Rendering::DescriptorType::StorageImage)
        {
            b.storageTexelFormat = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
            b.imageArrayed = true;
        }
        m_Layout.bindings.push_back(b);
    };
    addBinding(0u, Rendering::DescriptorType::Sampler, 1u);
    addBinding(1u, Rendering::DescriptorType::Texture, kRuntimeVirtualTextureMaxLayers);
    addBinding(2u, Rendering::DescriptorType::Texture, 1u);
    addBinding(3u, Rendering::DescriptorType::StorageImage, 1u);
    addBinding(4u, Rendering::DescriptorType::Sampler, 1u);

    Rendering::ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(csIt->second);
    desc.DescriptorSetLayouts.push_back(device.InternDescriptorSetLayout(m_Layout));
    desc.PushConstants.Size = sizeof(RuntimeVirtualTextureProjectionPushConstants);
    desc.PushConstants.StageMask = Rendering::kShaderStageCompute;
    desc.DebugName = "RuntimeVirtualTextureProjection";
    m_PipelineId = device.InternComputePipeline(desc);
    m_Pipeline = device.GetOrCreateComputePipeline(m_PipelineId);
    m_Initialized = m_Pipeline.IsValid();
    if (!m_Initialized)
        Release(&device);
    return m_Initialized;
}

void RuntimeVirtualTextureProjector::Release(Rendering::IDevice* device)
{
    if (device)
    {
        if (m_Pipeline.IsValid())
            device->DestroyPipeline(m_Pipeline);
        if (m_RepeatSampler.IsValid())
            device->DestroySampler(m_RepeatSampler);
        if (m_ClampSampler.IsValid())
            device->DestroySampler(m_ClampSampler);
    }
    m_Layout = {};
    m_Pipeline = {};
    m_PipelineId = {};
    m_RepeatSampler = {};
    m_ClampSampler = {};
    m_Initialized = false;
}

bool RuntimeVirtualTextureProjector::RecordProjection(
    Rendering::IDevice& device, Rendering::CommandList& cmd,
    const RuntimeVirtualTextureGpuCache& cache, const RuntimeVirtualTexturePageRequest& request,
    const RuntimeVirtualTextureProjectionInputs& inputs) const
{
    if (!m_Initialized || !m_Pipeline.IsValid() || !cache.IsInitialized() || m_Layout.bindings.empty())
        return false;
    if (!inputs.WeightMap.IsValid())
        return false;
    for (const Rendering::TextureHandle layer : inputs.Layers)
    {
        if (!layer.IsValid())
            return false;
    }
    const RuntimeVirtualTextureMapping& mapping = cache.Mapping();
    if (request.PhysicalLayer >= cache.PhysicalPages() || request.Key.Mip >= mapping.MipCount() ||
        request.Key.X >= mapping.PagesX(request.Key.Mip) ||
        request.Key.Y >= mapping.PagesY(request.Key.Mip))
        return false;

    RuntimeVirtualTextureProjectionPushConstants push{};
    push.PageInfo[0] = request.Key.Mip;
    push.PageInfo[1] = request.Key.X;
    push.PageInfo[2] = request.Key.Y;
    push.PageInfo[3] = request.PhysicalLayer;
    push.MipInfo[0] = mapping.MipWidth(request.Key.Mip);
    push.MipInfo[1] = mapping.MipHeight(request.Key.Mip);
    push.MipInfo[2] = mapping.PhysicalSize();
    push.MipInfo[3] = static_cast<uint32>(mapping.Desc().Projection);
    push.WorldOrigin[0] = mapping.Desc().WorldMin.x;
    push.WorldOrigin[1] = mapping.Desc().WorldMin.y;
    push.WorldOrigin[2] = mapping.Desc().WorldMin.z;
    push.WorldExtent[0] = mapping.Desc().WorldMax.x - mapping.Desc().WorldMin.x;
    push.WorldExtent[1] = mapping.Desc().WorldMax.y - mapping.Desc().WorldMin.y;
    push.WorldExtent[2] = mapping.Desc().WorldMax.z - mapping.Desc().WorldMin.z;
    for (uint32 i = 0u; i < kRuntimeVirtualTextureMaxLayers; ++i)
    {
        const RuntimeVirtualTextureLayerConfig& config = inputs.LayerConfigs[i];
        push.LayerConfig[i][0] = config.Tiling;
        push.LayerConfig[i][1] = config.Weight;
        push.LayerConfig[i][2] = static_cast<float>(static_cast<int32>(config.WeightSource));
        push.LayerConfig[i][3] = 0.0f;
    }

    std::array<Rendering::DescriptorWrite, 8> writes{};
    writes[0].Binding = 0u;
    writes[0].Type = Rendering::DescriptorType::Sampler;
    writes[0].Sampler = m_RepeatSampler;
    for (uint32 i = 0u; i < kRuntimeVirtualTextureMaxLayers; ++i)
    {
        writes[1u + i].Binding = 1u;
        writes[1u + i].ArrayElement = i;
        writes[1u + i].Type = Rendering::DescriptorType::Texture;
        writes[1u + i].Texture = inputs.Layers[i];
    }
    writes[5].Binding = 2u;
    writes[5].Type = Rendering::DescriptorType::Texture;
    writes[5].Texture = inputs.WeightMap;
    writes[6].Binding = 3u;
    writes[6].Type = Rendering::DescriptorType::StorageImage;
    writes[6].View = cache.StorageView();
    writes[7].Binding = 4u;
    writes[7].Type = Rendering::DescriptorType::Sampler;
    writes[7].Sampler = m_ClampSampler;

    const Rendering::DescriptorSetHandle set =
        device.GetOrCreateDescriptorSet(m_Layout, writes, "RuntimeVirtualTexture.Projection");
    if (!set.IsValid())
        return false;

    const uint32 groups = (cache.PhysicalSize() + 7u) / 8u;
    cmd.SetPipeline(m_Pipeline);
    cmd.SetPushConstants(push);
    cmd.BindDescriptorSet(0u, set, m_Pipeline);
    cmd.Dispatch(groups, groups, 1u);
    return true;
}

} // namespace GameEngine::Engine::Renderer
