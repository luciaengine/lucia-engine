#include "Metal4Support.h"

#include "Rendering/Core/BarrierMapping.h"
#include "Rendering/Core/CommandList.h"

#include "Platform/Environment.h"

#include <objc/runtime.h>

namespace GameEngine::Rendering
{

namespace
{
constexpr MTL::Stages kShaderStages =
    MTL::StageVertex | MTL::StageFragment | MTL::StageObject | MTL::StageMesh | MTL::StageDispatch;
// Copies and fills run in the blit stage, the word fill runs as a dispatch, and transfer clears and
// scaled mip blits run as render passes.
constexpr MTL::Stages kTransferStages = MTL::StageBlit | MTL::StageDispatch | MTL::StageFragment;
// Draw arguments are read where the draw starts; dispatch arguments and the indirect-count
// translation read them in the dispatch stage.
constexpr MTL::Stages kIndirectArgumentStages =
    MTL::StageVertex | MTL::StageObject | MTL::StageMesh | MTL::StageDispatch;

MTL::Stages StagesForState(ResourceState state)
{
    switch (state)
    {
    case ResourceState::Undefined:
        return 0;
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
        return MTL::StageVertex;
    case ResourceState::ConstantBuffer:
    case ResourceState::ShaderResource:
    case ResourceState::UnorderedAccess:
    case ResourceState::DepthSampled:
        // Acceleration-structure builds read vertex and index data and write the structures.
        return kShaderStages | MTL::StageAccelerationStructure;
    case ResourceState::RenderTarget:
    case ResourceState::DepthWrite:
    case ResourceState::DepthRead:
    case ResourceState::ShadingRateImage:
        // Attachment loads, stores, depth tests and shading-rate reads belong to the fragment stage.
        return MTL::StageFragment;
    case ResourceState::CopySource:
    case ResourceState::CopyDest:
        return kTransferStages;
    case ResourceState::IndirectArgs:
        return kIndirectArgumentStages;
    case ResourceState::Common:
    default:
        return MTL::StageAll;
    }
}

bool StateWrites(ResourceState state)
{
    switch (state)
    {
    case ResourceState::Common:
    case ResourceState::UnorderedAccess:
    case ResourceState::RenderTarget:
    case ResourceState::DepthWrite:
    case ResourceState::CopyDest:
        return true;
    default:
        return false;
    }
}

bool AccessWrites(uint64_t accessMask, ResourceState state)
{
    constexpr uint64_t kWriteAccess = static_cast<uint64_t>(ResourceAccessMask::ColorAttachmentWrite) |
                                      static_cast<uint64_t>(ResourceAccessMask::DepthStencilWrite) |
                                      static_cast<uint64_t>(ResourceAccessMask::ShaderWrite) |
                                      static_cast<uint64_t>(ResourceAccessMask::TransferWrite);
    return accessMask != 0 ? (accessMask & kWriteAccess) != 0 : StateWrites(state);
}

bool HasStage(uint64_t mask, PipelineStageMask stage)
{
    return (mask & static_cast<uint64_t>(stage)) != 0;
}

MTL::Stages StagesForEngineMask(uint64_t mask)
{
    MTL::Stages stages = 0;
    if (HasStage(mask, PipelineStageMask::GraphicsVertex))
        stages |= MTL::StageVertex;
    if (HasStage(mask, PipelineStageMask::GraphicsMesh))
        stages |= MTL::StageObject | MTL::StageMesh;
    if (HasStage(mask, PipelineStageMask::GraphicsFragment) || HasStage(mask, PipelineStageMask::GraphicsColor) ||
        HasStage(mask, PipelineStageMask::GraphicsDepth))
        stages |= MTL::StageFragment;
    if (HasStage(mask, PipelineStageMask::ComputeShader))
        stages |= MTL::StageDispatch;
    if (HasStage(mask, PipelineStageMask::Transfer))
        stages |= kTransferStages;
    if (HasStage(mask, PipelineStageMask::DrawIndirect))
    {
        // Dispatch-only indirect barriers (ComputeShader without graphics vertex/mesh stages)
        // avoid stalling vertex, object, and mesh stages in later render passes.
        const bool computeIndirectOnly = HasStage(mask, PipelineStageMask::ComputeShader) &&
                                         !HasStage(mask, PipelineStageMask::GraphicsVertex) &&
                                         !HasStage(mask, PipelineStageMask::GraphicsMesh);
        stages |= computeIndirectOnly ? MTL::StageDispatch : kIndirectArgumentStages;
    }
    return stages;
}
} // namespace

void Metal4PendingBarrierBuckets::Add(MTL::Stages after, MTL::Stages before, MTL4::VisibilityOptions visibility)
{
    if (after == 0 || before == 0)
        return;
    for (uint32_t i = 0; i < m_Count; ++i)
    {
        Metal4PendingBarrierEntry& entry = m_Entries[i];
        if (entry.Visibility != visibility)
            continue;
        if (entry.Before == before)
        {
            entry.After |= after;
            return;
        }
        if (entry.After == after)
        {
            entry.Before |= before;
            return;
        }
    }
    if (m_Count < kMaxBuckets)
    {
        m_Entries[m_Count++] = {after, before, visibility};
        return;
    }
    // Overflow fallback: conservatively merge into the last bucket.
    Metal4PendingBarrierEntry& tail = m_Entries[kMaxBuckets - 1];
    tail.After |= after;
    tail.Before |= before;
    tail.Visibility |= visibility;
}

void Metal4PendingBarrierBuckets::Clear()
{
    m_Count = 0;
}

MTL::Stages Metal4PendingBarrierBuckets::AllAfterStages() const
{
    MTL::Stages stages = 0;
    for (uint32_t i = 0; i < m_Count; ++i)
        stages |= m_Entries[i].After;
    return stages;
}

MTL::Stages Metal4PendingBarrierBuckets::AllBeforeStages() const
{
    MTL::Stages stages = 0;
    for (uint32_t i = 0; i < m_Count; ++i)
        stages |= m_Entries[i].Before;
    return stages;
}

uint32_t Metal4PendingBarrierBuckets::DrainForEncoder(MTL::Stages encoderStages, Metal4PendingBarrierEntry* out,
                                                      uint32_t maxOut)
{
    uint32_t emitted = 0;
    uint32_t writeIndex = 0;
    for (uint32_t i = 0; i < m_Count; ++i)
    {
        Metal4PendingBarrierEntry entry = m_Entries[i];
        const MTL::Stages before = entry.Before & encoderStages;
        if (before != 0 && entry.After != 0)
        {
            if (emitted < maxOut)
            {
                out[emitted++] = {entry.After, before, entry.Visibility};
            }
            else if (maxOut > 0)
            {
                Metal4PendingBarrierEntry& tail = out[maxOut - 1];
                tail.After |= entry.After;
                tail.Before |= before;
                tail.Visibility |= entry.Visibility;
            }
            entry.Before &= ~encoderStages;
        }
        if (entry.Before != 0 && entry.After != 0)
            m_Entries[writeIndex++] = entry;
    }
    m_Count = writeIndex;
    return emitted;
}

bool IsMetal4Available(MTL::Device* device)
{
    // The compatibility subset (GE_FORCE_COMPAT) binds resources one by one, which only the Metal 3
    // path records.
    if (device == nullptr || Platform::EnvironmentSwitchEnabled("GE_METAL_DISABLE_METAL4", false) ||
        Platform::EnvironmentSwitchEnabled("GE_FORCE_COMPAT", false))
    {
        return false;
    }
    // The selector check keeps an older OS with a newer SDK on the Metal 3 path.
    const bool hasQueueApi = class_respondsToSelector(object_getClass(reinterpret_cast<id>(device)),
                                                      sel_registerName("newMTL4CommandQueue"));
    return hasQueueApi && device->supportsFamily(MTL::GPUFamilyMetal4) &&
           device->argumentBuffersSupport() >= MTL::ArgumentBuffersTier2;
}

MTL::Stages Metal4BarrierSourceStages(const ResourceBarrier& barrier)
{
    return barrier.srcStageMask != 0 ? StagesForEngineMask(barrier.srcStageMask)
                                     : StagesForState(barrier.stateBefore);
}

MTL::Stages Metal4BarrierDestinationStages(const ResourceBarrier& barrier)
{
    return barrier.dstStageMask != 0 ? StagesForEngineMask(barrier.dstStageMask)
                                     : StagesForState(barrier.stateAfter);
}

bool Metal4BarrierSourceWrites(const ResourceBarrier& barrier)
{
    return AccessWrites(barrier.srcAccessMask, barrier.stateBefore);
}

bool Metal4BarrierDestinationWrites(const ResourceBarrier& barrier)
{
    return AccessWrites(barrier.dstAccessMask, barrier.stateAfter);
}

MTL4::VisibilityOptions Metal4BarrierVisibility(const ResourceBarrier& barrier)
{
    return Metal4BarrierSourceWrites(barrier) ? MTL4::VisibilityOptionDevice : MTL4::VisibilityOptionNone;
}

bool Metal4BarrierFeedsArguments(const ResourceBarrier& barrier)
{
    return barrier.stateAfter == ResourceState::IndirectArgs ||
           HasStage(barrier.dstStageMask, PipelineStageMask::DrawIndirect);
}

MTL::Stages Metal4StagesForEngineMask(uint64_t mask)
{
    return StagesForEngineMask(mask);
}

} // namespace GameEngine::Rendering
