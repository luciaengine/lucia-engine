#include "Engine/Rendering/VirtualMaterial/VirtualMaterialWorldPass.h"

#include "Engine/Rendering/MaterialBinder.h"
#include "Types/StringId.h"

namespace GameEngine::Engine::Renderer
{
namespace RenderGraph = Rendering::RenderGraph;
using Rendering::MaterialKeyword;

MaterialKeyword ContributeVirtualMaterials(const VirtualMaterialViewInputs& inputs,
                                                      MaterialKeyword keywords)
{
    keywords = keywords & ~MaterialKeyword::VirtualMaterialTextures;
    if (!inputs.IsValid())
        return keywords;
    return keywords | MaterialKeyword::VirtualMaterialTextures;
}

void ReadVirtualMaterialInputs(RenderGraph::RGPassBuilder& pass,
                               const VirtualMaterialViewInputs& inputs,
                               MaterialKeyword keywords)
{
    if (!inputs.IsValid() || !Rendering::HasKeyword(keywords, MaterialKeyword::VirtualMaterialTextures))
        return;
    pass.Read(inputs.ColorPool, RenderGraph::RGTextureRead::Sampled);
    pass.Read(inputs.NormalPool, RenderGraph::RGTextureRead::Sampled);
    pass.Read(inputs.OrmPool, RenderGraph::RGTextureRead::Sampled);
    pass.Read(inputs.PageTable, RenderGraph::RGBufferRead::Storage);
}

namespace
{
void UpsertBuffer(ResolvedPassResources& resources, StringId name, Rendering::BufferHandle buffer,
                  uint64_t offset, uint64_t range)
{
    for (ResolvedPassResources::BufferEntry& entry : resources.Buffers)
    {
        if (entry.Name == name)
        {
            entry = {name, buffer, offset, range};
            return;
        }
    }
    resources.Buffers.PushBack({name, buffer, offset, range});
}

void UpsertTexture(ResolvedPassResources& resources, StringId name, Rendering::TextureHandle texture,
                   Rendering::SamplerHandle sampler)
{
    for (ResolvedPassResources::TextureEntry& entry : resources.Textures)
    {
        if (entry.Name == name)
        {
            entry = {name, texture, sampler};
            return;
        }
    }
    resources.Textures.PushBack({name, texture, sampler});
}
} // namespace

void BindVirtualMaterialInputs(const RenderGraph::RGFrame& frame,
                               const VirtualMaterialViewInputs& inputs,
                               MaterialKeyword keywords,
                               ResolvedPassResources& resources)
{
    if (!inputs.IsValid() || !Rendering::HasKeyword(keywords, MaterialKeyword::VirtualMaterialTextures))
        return;

    const Rendering::TextureHandle colorPool = frame.PhysicalTexture(inputs.ColorPool);
    const Rendering::TextureHandle normalPool = frame.PhysicalTexture(inputs.NormalPool);
    const Rendering::TextureHandle ormPool = frame.PhysicalTexture(inputs.OrmPool);
    const Rendering::BufferHandle pageTable = frame.PhysicalBuffer(inputs.PageTable);
    if (!colorPool.IsValid() || !normalPool.IsValid() || !ormPool.IsValid() || !pageTable.IsValid())
        return;

    UpsertBuffer(resources, HashStringId("VirtualMaterialPageTableBuffer"), pageTable,
                 inputs.PageTableOffset, inputs.PageTableBytes);
    UpsertTexture(resources, HashStringId("ge_virtualMaterialColorPoolTex"), colorPool,
                  inputs.PoolSampler);
    UpsertTexture(resources, HashStringId("ge_virtualMaterialNormalPoolTex"), normalPool,
                  inputs.PoolSampler);
    UpsertTexture(resources, HashStringId("ge_virtualMaterialOrmPoolTex"), ormPool,
                  inputs.PoolSampler);
    UpsertTexture(resources, HashStringId("ge_virtualMaterialSampler"),
                  Rendering::TextureHandle{}, inputs.PoolSampler);
}

} // namespace GameEngine::Engine::Renderer
