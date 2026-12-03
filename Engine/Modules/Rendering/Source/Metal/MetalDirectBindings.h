#pragma once

#include "MetalArgumentBufferLayout.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"

#include <vector>

namespace GameEngine::Rendering
{
// Direct Metal resources have independent buffer, texture and sampler tables.
// Assign across every set so separate descriptor sets cannot alias a table slot.
// Compact the vertex buffer table independently because vertex fetch also occupies that stage's indices.
inline std::vector<MetalArgumentBufferLayout> ComputeMetalDirectBindings(
    const std::vector<MetalArgumentBufferLayout>& layouts)
{
    auto result = layouts;
    uint32_t buffer = 0, vertexBuffer = 0, texture = 0, sampler = 0;
    for (auto& layout : result)
    {
        for (auto& slot : layout.Slots)
        {
            if (slot.BufferId != MetalArgumentSlot::kUnused)
            {
                slot.BufferId = buffer;
                buffer += slot.Count;
                if (slot.ShaderStages == 0 || (slot.ShaderStages & kShaderStageVertex) != 0)
                {
                    slot.DirectVertexBufferId = vertexBuffer;
                    vertexBuffer += slot.Count;
                }
            }
            if (slot.TextureId != MetalArgumentSlot::kUnused) { slot.TextureId = texture; texture += slot.Count; }
            if (slot.SamplerId != MetalArgumentSlot::kUnused) { slot.SamplerId = sampler; sampler += slot.Count; }
        }
    }
    return result;
}
// The vertex table shares Metal's buffer indices with the engine's vertex streams.
inline constexpr uint32_t kMetalDirectVertexBufferSizesIndex = kMetalVertexBufferBaseIndex - VertexBinding::Count;
inline constexpr uint32_t kMetalDirectBufferSizesIndex = 25;

inline bool MetalDirectVertexBufferFits(const MetalArgumentSlot& slot)
{
    return slot.DirectVertexBufferId == MetalArgumentSlot::kUnused ||
           slot.DirectVertexBufferId + slot.Count <= kMetalDirectVertexBufferSizesIndex;
}
}
