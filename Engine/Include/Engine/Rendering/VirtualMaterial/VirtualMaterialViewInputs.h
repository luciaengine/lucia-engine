#pragma once

#include "Rendering/Core/Handle.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <cstdint>

namespace GameEngine::Engine::Renderer
{

/// Per-view frame-local VirtualMaterial resources published during declaration so world
/// and forward passes declare RenderGraph read edges and bind set-0 descriptors safely.
struct VirtualMaterialViewInputs
{
    Rendering::RenderGraph::RGTexture ColorPool{};
    Rendering::RenderGraph::RGTexture NormalPool{};
    Rendering::RenderGraph::RGTexture OrmPool{};
    Rendering::RenderGraph::RGBuffer PageTable{};
    uint64_t PageTableOffset = 0;
    uint64_t PageTableBytes = 0;
    Rendering::SamplerHandle PoolSampler{};

    bool IsValid() const
    {
        return ColorPool.IsValid() && NormalPool.IsValid() && OrmPool.IsValid() &&
               PageTable.IsValid() && PageTableBytes > 0 && PoolSampler.IsValid();
    }
};

} // namespace GameEngine::Engine::Renderer
