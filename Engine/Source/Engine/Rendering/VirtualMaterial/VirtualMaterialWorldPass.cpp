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

    resources.Buffers.PushBack(
        {HashStringId("VirtualMaterialPageTableBuffer"), pageTable, inputs.PageTableOffset, inputs.PageTableBytes});
    resources.Textures.PushBack(
        {HashStringId("ge_virtualMaterialColorPoolTex"), colorPool, inputs.PoolSampler});
    resources.Textures.PushBack(
        {HashStringId("ge_virtualMaterialNormalPoolTex"), normalPool, inputs.PoolSampler});
    resources.Textures.PushBack(
        {HashStringId("ge_virtualMaterialOrmPoolTex"), ormPool, inputs.PoolSampler});
    resources.Textures.PushBack(
        {HashStringId("ge_virtualMaterialSampler"), Rendering::TextureHandle{}, inputs.PoolSampler});
}

} // namespace GameEngine::Engine::Renderer
