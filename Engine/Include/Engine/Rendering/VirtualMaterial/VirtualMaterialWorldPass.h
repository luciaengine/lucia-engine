#pragma once

#include "Engine/Rendering/VirtualMaterial/VirtualMaterialViewInputs.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"

namespace GameEngine::Engine::Renderer
{

struct ResolvedPassResources;

/// Enables `MaterialKeyword::VirtualMaterialTextures` on a pass when valid per-view
/// virtual material inputs have been published for the frame.
Rendering::MaterialKeyword ContributeVirtualMaterials(const VirtualMaterialViewInputs& inputs,
                                                      Rendering::MaterialKeyword keywords);

/// Declares RenderGraph read edges on the view's virtual material pools and page table buffer.
void ReadVirtualMaterialInputs(Rendering::RenderGraph::RGPassBuilder& pass,
                               const VirtualMaterialViewInputs& inputs,
                               Rendering::MaterialKeyword keywords);

/// Binds set-0 virtual material pool textures, sampler, and page-table slice into `resources`.
void BindVirtualMaterialInputs(const Rendering::RenderGraph::RGFrame& frame,
                               const VirtualMaterialViewInputs& inputs,
                               Rendering::MaterialKeyword keywords,
                               ResolvedPassResources& resources);

} // namespace GameEngine::Engine::Renderer
