#include "DX12CommandList.h"

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12Device.h"
#include "DX12Mappings.h"
#include "DX12Pipeline.h"
#include "DX12RayTracingPipeline.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace GameEngine::Rendering
{

static_assert(sizeof(ColorLinear) == 4u * sizeof(float) &&
              offsetof(ColorLinear, r) == 0u &&
              offsetof(ColorLinear, g) == sizeof(float) &&
              offsetof(ColorLinear, b) == 2u * sizeof(float) &&
              offsetof(ColorLinear, a) == 3u * sizeof(float),
              "ColorLinear must match D3D12 ClearRenderTargetView FLOAT[4] layout");

#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList5_INTERFACE_DEFINED__)
static_assert(static_cast<uint32_t>(DX12::ShadingRateId::Rate2x2) == D3D12_SHADING_RATE_2X2);
static_assert(static_cast<uint32_t>(DX12::ShadingRateId::Rate4x4) == D3D12_SHADING_RATE_4X4);
static_assert(static_cast<uint32_t>(DX12::ShadingRateCombinerId::Passthrough) == D3D12_SHADING_RATE_COMBINER_PASSTHROUGH);
static_assert(static_cast<uint32_t>(DX12::ShadingRateCombinerId::Override) == D3D12_SHADING_RATE_COMBINER_OVERRIDE);
#endif
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
static_assert(DX12::BarrierSyncBits::kComputeShading == D3D12_BARRIER_SYNC_COMPUTE_SHADING);
static_assert(DX12::BarrierSyncBits::kRenderTarget == D3D12_BARRIER_SYNC_RENDER_TARGET);
static_assert(DX12::BarrierAccessBits::kUnorderedAccess == D3D12_BARRIER_ACCESS_UNORDERED_ACCESS);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::GenericRead) == D3D12_BARRIER_LAYOUT_GENERIC_READ);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::RenderTarget) == D3D12_BARRIER_LAYOUT_RENDER_TARGET);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::UnorderedAccess) == D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::DepthStencilWrite) == D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::DepthStencilRead) == D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_READ);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::ShaderResource) == D3D12_BARRIER_LAYOUT_SHADER_RESOURCE);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::CopySource) == D3D12_BARRIER_LAYOUT_COPY_SOURCE);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::CopyDest) == D3D12_BARRIER_LAYOUT_COPY_DEST);
static_assert(static_cast<uint32_t>(DX12::BarrierLayoutId::ShadingRateSource) == D3D12_BARRIER_LAYOUT_SHADING_RATE_SOURCE);
#endif

namespace
{
constexpr UINT kPixEventAnsiVersion = 2u;
uint32_t ComputeSubresourceIndex(uint32_t mip, uint32_t layer, uint32_t mipLevels) noexcept
{
    return mip + layer * std::max(1u, mipLevels);
}

uint64_t AlignUp64(uint64_t value, uint64_t alignment) noexcept
{
    if (alignment <= 1ull)
    {
        return value;
    }
    return (value + alignment - 1ull) & ~(alignment - 1ull);
}
} // namespace

DX12CommandList::DX12CommandList(DX12Device& device, IDevice::QueueType queue)
    : m_Device(device), m_QueueType(queue)
{
}

DX12CommandList::~DX12CommandList() = default;

D3D12_COMMAND_LIST_TYPE DX12CommandList::GetCommandListType() const noexcept
{
    switch (m_QueueType)
    {
    case IDevice::QueueType::Compute:  return D3D12_COMMAND_LIST_TYPE_COMPUTE;
    case IDevice::QueueType::Transfer: return D3D12_COMMAND_LIST_TYPE_COPY;
    case IDevice::QueueType::Graphics: return D3D12_COMMAND_LIST_TYPE_DIRECT;
    }
    return D3D12_COMMAND_LIST_TYPE_DIRECT;
}

bool DX12CommandList::EnsureNativeObjects()
{
    ID3D12Device* d3dDevice = m_Device.GetD3D12Device();
    if (d3dDevice == nullptr)
    {
        return false;
    }

    const D3D12_COMMAND_LIST_TYPE type = GetCommandListType();
    const uint32_t framesInFlight = std::min(m_Device.GetFramesInFlight(), IDevice::kMaxSupportedFramesInFlight);
    for (uint32_t i = 0; i < framesInFlight; ++i)
    {
        if (!m_Allocators[i])
        {
            const HRESULT hr = d3dDevice->CreateCommandAllocator(type, IID_PPV_ARGS(&m_Allocators[i]));
            if (FAILED(hr))
            {
                Logger::Log::Error("DX12CommandList: CreateCommandAllocator failed (hr=0x{:08x})",
                                   static_cast<uint32_t>(hr));
                return false;
            }
        }
    }

    if (!m_CommandList)
    {
        const HRESULT hr = d3dDevice->CreateCommandList(
            0u, type, m_Allocators[0].Get(), nullptr, IID_PPV_ARGS(&m_CommandList));
        if (FAILED(hr))
        {
            Logger::Log::Error("DX12CommandList: CreateCommandList failed (hr=0x{:08x})",
                               static_cast<uint32_t>(hr));
            return false;
        }
        m_CommandList.As(&m_CommandList1);
        m_CommandList.As(&m_CommandList4);
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList5_INTERFACE_DEFINED__)
        m_CommandList.As(&m_CommandList5);
#endif
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList6_INTERFACE_DEFINED__)
        m_CommandList.As(&m_CommandList6);
#endif
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
        m_CommandList.As(&m_CommandList7);
#endif
        m_CommandList->Close();
    }
    return true;
}

void DX12CommandList::Begin()
{
    if (!EnsureNativeObjects())
    {
        return;
    }

    m_ActiveAllocatorSlot = m_Device.GetFrameIndex() % std::max(1u, m_Device.GetFramesInFlight());
    ID3D12CommandAllocator* allocator = m_Allocators[m_ActiveAllocatorSlot].Get();
    HRESULT hr = allocator->Reset();
    if (FAILED(hr))
    {
        m_Device.RecordDeviceFailure(hr, "ID3D12CommandAllocator::Reset");
        return;
    }
    hr = m_CommandList->Reset(allocator, nullptr);
    if (FAILED(hr))
    {
        m_Device.RecordDeviceFailure(hr, "ID3D12GraphicsCommandList::Reset");
        return;
    }

    m_PendingBarriers.clear();
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
    m_PendingBufferBarriers.clear();
    m_PendingTextureBarriers.clear();
    m_PendingGlobalBarriers.clear();
#endif
    m_CurrentPipeline = INVALID_PIPELINE_HANDLE;
    m_CurrentRayTracingPipeline = nullptr;
    m_IsComputePipelineBound = false;
    m_IsRayTracingPipelineBound = false;
    m_BoundShadingRateImage = false;
    m_ActiveVertexStrides.clear();
    m_PendingResolves.clear();
    m_DescriptorHeapsBound = false;
    m_InRenderPass = false;
    m_Recorded = false;
    m_IsRecording = true;

    BindActiveDescriptorHeaps();
}

void DX12CommandList::End()
{
    if (!m_IsRecording || !m_CommandList)
    {
        return;
    }
    if (m_InRenderPass)
    {
        EndRenderPass();
    }
    FlushBarriers();
    m_Device.ResolveQueriesOnCommandList(m_CommandList.Get(), m_QueueType);

    const HRESULT hr = m_CommandList->Close();
    if (FAILED(hr))
    {
        Logger::Log::Error("DX12CommandList::End: Close failed (hr=0x{:08x})", static_cast<uint32_t>(hr));
        m_Device.RecordDeviceFailure(hr, "ID3D12GraphicsCommandList::Close");
        m_IsRecording = false;
        return;
    }
    m_IsRecording = false;
    m_Recorded = true;
}

void DX12CommandList::BindActiveDescriptorHeaps()
{
    if (!m_IsRecording || m_QueueType == IDevice::QueueType::Transfer || m_DescriptorHeapsBound)
    {
        return;
    }
    ID3D12DescriptorHeap* heaps[2]{};
    uint32_t heapCount = 0u;
    if (ID3D12DescriptorHeap* resHeap = m_Device.GetShaderVisibleResourceHeap())
    {
        heaps[heapCount++] = resHeap;
    }
    if (ID3D12DescriptorHeap* sampHeap = m_Device.GetShaderVisibleSamplerHeap())
    {
        heaps[heapCount++] = sampHeap;
    }
    if (heapCount > 0u)
    {
        m_CommandList->SetDescriptorHeaps(heapCount, heaps);
        m_DescriptorHeapsBound = true;
    }
}

void DX12CommandList::FlushBarriers()
{
    if (!m_IsRecording)
    {
        return;
    }
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
    if (m_CommandList7 && m_Device.SupportsEnhancedBarriers() &&
        (!m_PendingBufferBarriers.empty() || !m_PendingTextureBarriers.empty() || !m_PendingGlobalBarriers.empty()))
    {
        std::vector<D3D12_BARRIER_GROUP> groups;
        groups.reserve(3u);
        if (!m_PendingGlobalBarriers.empty())
        {
            D3D12_BARRIER_GROUP g{};
            g.Type = D3D12_BARRIER_TYPE_GLOBAL;
            g.NumBarriers = static_cast<UINT32>(m_PendingGlobalBarriers.size());
            g.pGlobalBarriers = m_PendingGlobalBarriers.data();
            groups.push_back(g);
        }
        if (!m_PendingBufferBarriers.empty())
        {
            D3D12_BARRIER_GROUP g{};
            g.Type = D3D12_BARRIER_TYPE_BUFFER;
            g.NumBarriers = static_cast<UINT32>(m_PendingBufferBarriers.size());
            g.pBufferBarriers = m_PendingBufferBarriers.data();
            groups.push_back(g);
        }
        if (!m_PendingTextureBarriers.empty())
        {
            D3D12_BARRIER_GROUP g{};
            g.Type = D3D12_BARRIER_TYPE_TEXTURE;
            g.NumBarriers = static_cast<UINT32>(m_PendingTextureBarriers.size());
            g.pTextureBarriers = m_PendingTextureBarriers.data();
            groups.push_back(g);
        }
        m_CommandList7->Barrier(static_cast<UINT32>(groups.size()), groups.data());
        m_PendingGlobalBarriers.clear();
        m_PendingBufferBarriers.clear();
        m_PendingTextureBarriers.clear();
    }
#endif
    if (!m_PendingBarriers.empty())
    {
        m_CommandList->ResourceBarrier(static_cast<UINT>(m_PendingBarriers.size()), m_PendingBarriers.data());
        m_PendingBarriers.clear();
    }
}

void DX12CommandList::SetPipeline(PipelineHandle pipeline)
{
    if (!m_IsRecording)
    {
        return;
    }
    DX12PipelineObject* obj = m_Device.GetPipelineObject(pipeline);
    if (obj == nullptr || !obj->PipelineState || !obj->RootSignature)
    {
        return;
    }

    BindActiveDescriptorHeaps();
    m_CommandList->SetPipelineState(obj->PipelineState.Get());
    m_CurrentPipeline = pipeline;
    m_CurrentRayTracingPipeline = nullptr;
    m_IsComputePipelineBound = (obj->Type == PipelineType::Compute);
    m_IsRayTracingPipelineBound = false;

    if (m_IsComputePipelineBound)
    {
        m_CommandList->SetComputeRootSignature(obj->RootSignature.Get());
        m_ActiveVertexStrides.clear();
    }
    else
    {
        m_CommandList->SetGraphicsRootSignature(obj->RootSignature.Get());
        m_CommandList->IASetPrimitiveTopology(obj->Topology);
        m_ActiveVertexStrides = obj->VertexBindingStrides;
    }
}

void DX12CommandList::SetVertexBuffer(BufferHandle buffer, uint32_t slot)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* buf = m_Device.GetBufferObject(buffer);
    if (buf == nullptr || !buf->Resource)
    {
        return;
    }

    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = buf->Resource->GetGPUVirtualAddress();
    view.SizeInBytes = static_cast<UINT>(buf->SizeBytes);
    view.StrideInBytes = (slot < m_ActiveVertexStrides.size()) ? m_ActiveVertexStrides[slot] : 0u;
    m_CommandList->IASetVertexBuffers(slot, 1u, &view);
}

void DX12CommandList::SetIndexBuffer(BufferHandle buffer, IndexType indexType)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* buf = m_Device.GetBufferObject(buffer);
    if (buf == nullptr || !buf->Resource)
    {
        return;
    }

    D3D12_INDEX_BUFFER_VIEW view{};
    view.BufferLocation = buf->Resource->GetGPUVirtualAddress();
    view.SizeInBytes = static_cast<UINT>(buf->SizeBytes);
    view.Format = static_cast<DXGI_FORMAT>(DX12::ToDxgiIndexFormat(indexType));
    m_CommandList->IASetIndexBuffer(&view);
}

void DX12CommandList::ApplyPushConstants(uint32_t offsetBytes, size_t sizeBytes, const void* data)
{
    if (!m_IsRecording || data == nullptr || sizeBytes == 0u || (offsetBytes % 4u) != 0u)
    {
        return;
    }

    const uint32_t offsetDwords = offsetBytes / 4u;
    const uint32_t countDwords = static_cast<uint32_t>((sizeBytes + 3u) / 4u);

    if (m_IsRayTracingPipelineBound && m_CurrentRayTracingPipeline != nullptr)
    {
        const DX12::RootSignaturePlan& plan = m_CurrentRayTracingPipeline->GetRootPlan();
        if (plan.RootConstantParamIndex != UINT32_MAX &&
            offsetDwords + countDwords <= plan.RootConstantCount32Bit)
        {
            m_CommandList->SetComputeRoot32BitConstants(
                plan.RootConstantParamIndex, countDwords, data, offsetDwords);
        }
        return;
    }

    DX12PipelineObject* obj = m_Device.GetPipelineObject(m_CurrentPipeline);
    if (obj == nullptr || obj->RootPlan.RootConstantParamIndex == UINT32_MAX)
    {
        return;
    }
    if (offsetDwords + countDwords > obj->RootPlan.RootConstantCount32Bit)
    {
        Logger::Log::Warning("DX12CommandList: root constant write exceeds planned DWORD count ({} + {} > {})",
                             offsetDwords, countDwords, obj->RootPlan.RootConstantCount32Bit);
        return;
    }

    if (m_IsComputePipelineBound)
    {
        m_CommandList->SetComputeRoot32BitConstants(
            obj->RootPlan.RootConstantParamIndex, countDwords, data, offsetDwords);
    }
    else
    {
        m_CommandList->SetGraphicsRoot32BitConstants(
            obj->RootPlan.RootConstantParamIndex, countDwords, data, offsetDwords);
    }
}

void DX12CommandList::SetConstants(uint32_t /*slot*/, size_t size, const void* data)
{
    ApplyPushConstants(0u, size, data);
}

void DX12CommandList::SetConstants(uint32_t /*slot*/, uint32_t offset, size_t size, const void* data)
{
    ApplyPushConstants(offset, size, data);
}

bool DX12CommandList::SetPushConstantsByName(const char* rangeName, const void* data, size_t size, uint32_t offset)
{
    if (rangeName == nullptr || data == nullptr)
    {
        return false;
    }
    DX12PipelineObject* obj = m_Device.GetPipelineObject(m_CurrentPipeline);
    if (obj == nullptr)
    {
        return false;
    }
    for (uint32_t i = 0; i < obj->PushRanges.size(); ++i)
    {
        if (obj->PushRanges[i].Name == rangeName)
        {
            return SetPushConstantsById(i, data, size, offset);
        }
    }
    return false;
}

bool DX12CommandList::SetPushConstantsById(uint32_t rangeId, const void* data, size_t size, uint32_t offset)
{
    DX12PipelineObject* obj = m_Device.GetPipelineObject(m_CurrentPipeline);
    if (obj == nullptr || rangeId >= obj->PushRanges.size() || data == nullptr)
    {
        return false;
    }
    const DX12PushRange& range = obj->PushRanges[rangeId];
    if (offset + size > range.Size)
    {
        return false;
    }
    ApplyPushConstants(range.Offset + offset, size, data);
    return true;
}

void DX12CommandList::BindDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet, PipelineHandle pipeline)
{
    if (!m_IsRecording)
    {
        return;
    }
    DX12PipelineObject* obj = m_Device.GetPipelineObject(pipeline.IsValid() ? pipeline : m_CurrentPipeline);
    if (obj == nullptr)
    {
        return;
    }
    BindActiveDescriptorHeaps();

    for (size_t paramIndex = 0; paramIndex < obj->RootPlan.Parameters.size(); ++paramIndex)
    {
        const DX12::RootParameterPlan& param = obj->RootPlan.Parameters[paramIndex];
        if (param.Kind != DX12::RootParameterKind::DescriptorTable || param.DescriptorSetIndex != set)
        {
            continue;
        }
        const D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle =
            m_Device.ResolveDescriptorTableGpuHandle(descriptorSet, param);
        if (gpuHandle.ptr == 0u)
        {
            continue;
        }
        if (obj->Type == PipelineType::Compute)
        {
            m_CommandList->SetComputeRootDescriptorTable(static_cast<UINT>(paramIndex), gpuHandle);
        }
        else
        {
            m_CommandList->SetGraphicsRootDescriptorTable(static_cast<UINT>(paramIndex), gpuHandle);
        }
    }
}

void DX12CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount)
{
    Draw(vertexCount, instanceCount, 0u, 0u);
}

void DX12CommandList::Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
}

void DX12CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount)
{
    DrawIndexed(indexCount, instanceCount, 0u, 0, 0u);
}

void DX12CommandList::DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex,
                                  int32_t vertexOffset, uint32_t firstInstance)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->DrawIndexedInstanced(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
}

void DX12CommandList::DrawMeshTasks(uint32_t taskCount)
{
    if (!m_IsRecording || m_IsComputePipelineBound || taskCount == 0u)
    {
        return;
    }
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList6_INTERFACE_DEFINED__)
    if (m_CommandList6 && m_Device.GetCapabilities().supportsMeshShaders)
    {
        FlushBarriers();
        m_CommandList6->DispatchMesh(taskCount, 1u, 1u);
        return;
    }
#endif
    if (!m_LoggedMeshNoop)
    {
        Logger::Log::Warning("DX12CommandList::DrawMeshTasks skipped: hardware mesh shaders unavailable");
        m_LoggedMeshNoop = true;
    }
}

void DX12CommandList::DrawMeshTasksIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* args = m_Device.GetBufferObject(argsBuffer);
    ID3D12CommandSignature* sig = m_Device.GetDispatchMeshIndirectSignature();
    if (args == nullptr || !args->Resource || sig == nullptr)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->ExecuteIndirect(sig, 1u, args->Resource.Get(), argsOffsetBytes, nullptr, 0u);
}

void DX12CommandList::DrawIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* args = m_Device.GetBufferObject(commandBuffer);
    ID3D12CommandSignature* sig = m_Device.GetOrCreateIndirectSignature(DX12::IndirectSignatureKind::Draw, stride);
    if (args == nullptr || !args->Resource || sig == nullptr)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->ExecuteIndirect(sig, drawCount, args->Resource.Get(), 0u, nullptr, 0u);
}

void DX12CommandList::DrawIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* args = m_Device.GetBufferObject(commandBuffer);
    ID3D12CommandSignature* sig =
        m_Device.GetOrCreateIndirectSignature(DX12::IndirectSignatureKind::DrawIndexed, stride);
    if (args == nullptr || !args->Resource || sig == nullptr)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->ExecuteIndirect(sig, drawCount, args->Resource.Get(), 0u, nullptr, 0u);
}

void DX12CommandList::DrawIndexedIndirectCount(BufferHandle commandBuffer, BufferHandle countBuffer,
                                               uint32_t maxDrawCount, uint32_t stride,
                                               size_t commandBufferOffset, size_t countBufferOffset)
{
    if (!m_IsRecording || m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* args = m_Device.GetBufferObject(commandBuffer);
    DX12BufferObject* count = m_Device.GetBufferObject(countBuffer);
    ID3D12CommandSignature* sig =
        m_Device.GetOrCreateIndirectSignature(DX12::IndirectSignatureKind::DrawIndexedCount, stride);
    if (args == nullptr || !args->Resource || count == nullptr || !count->Resource || sig == nullptr)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->ExecuteIndirect(sig, maxDrawCount, args->Resource.Get(), commandBufferOffset,
                                   count->Resource.Get(), countBufferOffset);
}

void DX12CommandList::DrawIndexedIndirectWithConstantCount(BufferHandle commandBuffer, BufferHandle /*countBuffer*/,
                                                           uint32_t drawCount, uint32_t stride,
                                                           size_t commandBufferOffset)
{
    if (!m_IsRecording || m_IsComputePipelineBound || drawCount == 0u)
    {
        return;
    }
    DX12BufferObject* args = m_Device.GetBufferObject(commandBuffer);
    ID3D12CommandSignature* sig =
        m_Device.GetOrCreateIndirectSignature(DX12::IndirectSignatureKind::DrawIndexed, stride);
    if (args == nullptr || !args->Resource || sig == nullptr)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->ExecuteIndirect(sig, drawCount, args->Resource.Get(), commandBufferOffset, nullptr, 0u);
}

void DX12CommandList::Dispatch(uint32_t x, uint32_t y, uint32_t z)
{
    if (!m_IsRecording || !m_IsComputePipelineBound)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->Dispatch(x, y, z);
}

void DX12CommandList::DispatchIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes)
{
    if (!m_IsRecording || !m_IsComputePipelineBound)
    {
        return;
    }
    DX12BufferObject* args = m_Device.GetBufferObject(argsBuffer);
    ID3D12CommandSignature* sig = m_Device.GetDispatchIndirectSignature();
    if (args == nullptr || !args->Resource || sig == nullptr)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->ExecuteIndirect(sig, 1u, args->Resource.Get(), argsOffsetBytes, nullptr, 0u);
}

void DX12CommandList::BindRayTracingPipeline(IRayTracingPipeline* pipeline)
{
    if (!m_IsRecording)
    {
        return;
    }
    auto* dxPipeline = dynamic_cast<DX12RayTracingPipeline*>(pipeline);
    if (dxPipeline == nullptr || !dxPipeline->IsValid() || !m_CommandList4)
    {
        m_CurrentRayTracingPipeline = nullptr;
        m_IsRayTracingPipelineBound = false;
        if (!m_LoggedDxrNoop)
        {
            Logger::Log::Info("DX12CommandList::BindRayTracingPipeline: DXR 1.1 pipeline unavailable");
            m_LoggedDxrNoop = true;
        }
        return;
    }
    BindActiveDescriptorHeaps();
    if (ID3D12RootSignature* rootSig = dxPipeline->GetGlobalRootSignature())
    {
        m_CommandList->SetComputeRootSignature(rootSig);
    }
    m_CommandList4->SetPipelineState1(dxPipeline->GetStateObject());
    m_CurrentRayTracingPipeline = dxPipeline;
    m_IsRayTracingPipelineBound = true;
    m_IsComputePipelineBound = false;
}

void DX12CommandList::BindRayTracingDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet)
{
    if (!m_IsRecording || !m_IsRayTracingPipelineBound || m_CurrentRayTracingPipeline == nullptr)
    {
        return;
    }
    BindActiveDescriptorHeaps();
    const DX12::RootSignaturePlan& plan = m_CurrentRayTracingPipeline->GetRootPlan();
    for (size_t paramIndex = 0u; paramIndex < plan.Parameters.size(); ++paramIndex)
    {
        const DX12::RootParameterPlan& param = plan.Parameters[paramIndex];
        if (param.Kind != DX12::RootParameterKind::DescriptorTable || param.DescriptorSetIndex != set)
        {
            continue;
        }
        const D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle =
            m_Device.ResolveDescriptorTableGpuHandle(descriptorSet, param);
        if (gpuHandle.ptr != 0u)
        {
            m_CommandList->SetComputeRootDescriptorTable(static_cast<UINT>(paramIndex), gpuHandle);
        }
    }
}

void DX12CommandList::TraceRays(const DispatchRaysDesc& desc)
{
    if (!m_IsRecording || !m_IsRayTracingPipelineBound || !m_CommandList4)
    {
        return;
    }
    D3D12_DISPATCH_RAYS_DESC nativeDesc{};
    if (!DX12RayTracingPipeline::BuildNativeDispatchRaysDesc(m_Device, desc, nativeDesc))
    {
        return;
    }
    FlushBarriers();
    m_CommandList4->DispatchRays(&nativeDesc);
}

void DX12CommandList::CopyBuffer(BufferHandle src, BufferHandle dst, size_t size, size_t srcOffset, size_t dstOffset)
{
    if (!m_IsRecording || size == 0u)
    {
        return;
    }
    DX12BufferObject* srcBuf = m_Device.GetBufferObject(src);
    DX12BufferObject* dstBuf = m_Device.GetBufferObject(dst);
    if (srcBuf == nullptr || !srcBuf->Resource || dstBuf == nullptr || !dstBuf->Resource)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->CopyBufferRegion(dstBuf->Resource.Get(), dstOffset, srcBuf->Resource.Get(), srcOffset, size);
}

void DX12CommandList::CopyTexture(TextureHandle src, TextureHandle dst)
{
    if (!m_IsRecording)
    {
        return;
    }
    DX12TextureObject* srcTex = m_Device.GetTextureObject(src);
    DX12TextureObject* dstTex = m_Device.GetTextureObject(dst);
    if (srcTex == nullptr || !srcTex->Resource || dstTex == nullptr || !dstTex->Resource)
    {
        return;
    }
    FlushBarriers();
    m_CommandList->CopyResource(dstTex->Resource.Get(), srcTex->Resource.Get());
}

bool DX12CommandList::CopyDepthArrayLayer(TextureHandle src, TextureHandle dst, uint32_t layer)
{
    if (!m_IsRecording)
    {
        return false;
    }
    DX12TextureObject* srcTex = m_Device.GetTextureObject(src);
    DX12TextureObject* dstTex = m_Device.GetTextureObject(dst);
    if (srcTex == nullptr || !srcTex->Resource || dstTex == nullptr || !dstTex->Resource)
    {
        return false;
    }
    if (layer >= srcTex->ArrayLayers || layer >= dstTex->ArrayLayers)
    {
        return false;
    }
    CopyTextureLayer(src, layer, dst, layer);
    return true;
}

void DX12CommandList::CopyTextureLayer(TextureHandle src, uint32_t srcLayer, TextureHandle dst, uint32_t dstLayer)
{
    if (!m_IsRecording)
    {
        return;
    }
    DX12TextureObject* srcTex = m_Device.GetTextureObject(src);
    DX12TextureObject* dstTex = m_Device.GetTextureObject(dst);
    if (srcTex == nullptr || !srcTex->Resource || dstTex == nullptr || !dstTex->Resource)
    {
        return;
    }
    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = srcTex->Resource.Get();
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = ComputeSubresourceIndex(0u, srcLayer, srcTex->MipLevels);

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = dstTex->Resource.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = ComputeSubresourceIndex(0u, dstLayer, dstTex->MipLevels);

    FlushBarriers();
    m_CommandList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
}

bool DX12CommandList::CopyTextureRegions(TextureHandle src, TextureHandle dst,
                                         std::span<const TextureRegionCopy> regions)
{
    if (!m_IsRecording || regions.empty())
    {
        return false;
    }
    DX12TextureObject* srcTex = m_Device.GetTextureObject(src);
    DX12TextureObject* dstTex = m_Device.GetTextureObject(dst);
    if (srcTex == nullptr || !srcTex->Resource || dstTex == nullptr || !dstTex->Resource)
    {
        return false;
    }

    FlushBarriers();
    for (const TextureRegionCopy& r : regions)
    {
        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = srcTex->Resource.Get();
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = ComputeSubresourceIndex(0u, r.SrcLayer, srcTex->MipLevels);

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = dstTex->Resource.Get();
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dstLoc.SubresourceIndex = ComputeSubresourceIndex(0u, r.DstLayer, dstTex->MipLevels);

        D3D12_BOX box{};
        box.left = r.SrcX;
        box.top = r.SrcY;
        box.front = 0u;
        box.right = r.SrcX + r.Width;
        box.bottom = r.SrcY + r.Height;
        box.back = 1u;

        m_CommandList->CopyTextureRegion(&dstLoc, r.DstX, r.DstY, 0u, &srcLoc, &box);
    }
    return true;
}

void DX12CommandList::FillBuffer(BufferHandle dst, size_t offset, size_t size, uint32_t value)
{
    if (!m_IsRecording || size == 0u || m_QueueType == IDevice::QueueType::Transfer)
    {
        return;
    }
    DX12BufferObject* buf = m_Device.GetBufferObject(dst);
    ID3D12Device* d3dDevice = m_Device.GetD3D12Device();
    if (buf == nullptr || !buf->Resource || d3dDevice == nullptr ||
        (offset % sizeof(uint32_t)) != 0u || (size % sizeof(uint32_t)) != 0u ||
        offset >= buf->SizeBytes || size > (buf->SizeBytes - offset))
    {
        return;
    }

    DX12::DescriptorHeapAllocator& cpuAllocPool = m_Device.GetCpuResourceAllocator();
    DX12::DescriptorHeapAllocator& gpuAllocPool = m_Device.GetShaderResourceAllocator();
    DX12::DescriptorAllocation cpuAlloc{};
    DX12::DescriptorAllocation gpuAlloc{};
    if (!cpuAllocPool.AllocatePersistent(1u, cpuAlloc) || !gpuAllocPool.AllocateTransient(1u, gpuAlloc))
    {
        if (cpuAlloc.IsValid())
        {
            cpuAllocPool.FreePersistent(cpuAlloc);
        }
        return;
    }

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = DXGI_FORMAT_R32_TYPELESS;
    uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uav.Buffer.FirstElement = offset / sizeof(uint32_t);
    uav.Buffer.NumElements = static_cast<UINT>(size / sizeof(uint32_t));
    uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;

    const D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle{static_cast<SIZE_T>(cpuAlloc.CpuHandle)};
    const D3D12_CPU_DESCRIPTOR_HANDLE gpuDstCpu{static_cast<SIZE_T>(gpuAlloc.CpuHandle)};
    d3dDevice->CreateUnorderedAccessView(buf->Resource.Get(), nullptr, &uav, cpuHandle);
    d3dDevice->CopyDescriptorsSimple(1u, gpuDstCpu, cpuHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    BindActiveDescriptorHeaps();
    FlushBarriers();
    const UINT values[4] = {value, value, value, value};
    m_CommandList->ClearUnorderedAccessViewUint(
        D3D12_GPU_DESCRIPTOR_HANDLE{gpuAlloc.GpuHandle}, cpuHandle, buf->Resource.Get(), values, 0u, nullptr);
    // ClearUnorderedAccessViewUint consumes the non-shader-visible CPU handle at record time;
    // the shader-visible transient slot remains live until the frame fence retires.
    cpuAllocPool.FreePersistent(cpuAlloc);
}

void DX12CommandList::CopyTextureToBuffer(TextureHandle srcTexture, BufferHandle dstBuffer,
                                          uint32_t width, uint32_t height, uint32_t SrcX, uint32_t SrcY,
                                          size_t DstOffsetBytes, size_t dstRowPitchBytes)
{
    CopyTextureSubresourceToBuffer(srcTexture, 0u, 0u, dstBuffer, width, height, SrcX, SrcY,
                                   DstOffsetBytes, dstRowPitchBytes, 1u, 0u);
}

void DX12CommandList::CopyTextureSubresourceToBuffer(TextureHandle srcTexture, uint32_t mip, uint32_t layer,
                                                     BufferHandle dstBuffer, uint32_t width, uint32_t height,
                                                     uint32_t SrcX, uint32_t SrcY, size_t DstOffsetBytes,
                                                     size_t dstRowPitchBytes, uint32_t depth,
                                                     size_t /*dstSlicePitchBytes*/)
{
    if (!m_IsRecording || width == 0u || height == 0u || depth == 0u)
    {
        return;
    }
    DX12TextureObject* srcTex = m_Device.GetTextureObject(srcTexture);
    DX12BufferObject* dstBuf = m_Device.GetBufferObject(dstBuffer);
    if (srcTex == nullptr || !srcTex->Resource || dstBuf == nullptr || !dstBuf->Resource)
    {
        return;
    }

    const DX12::FormatInfo fmtInfo = DX12::GetFormatInfo(srcTex->Format);
    const uint32_t tightRowBytes = fmtInfo.IsCompressed
                                       ? ((width + fmtInfo.BlockWidth - 1u) / fmtInfo.BlockWidth) *
                                             fmtInfo.BytesPerTexelOrBlock
                                       : width * fmtInfo.BytesPerTexelOrBlock;
    const uint32_t rowPitch = static_cast<uint32_t>(
        dstRowPitchBytes > 0u ? dstRowPitchBytes
                              : AlignUp64(tightRowBytes, DX12::kTextureCopyRowPitchAlignmentBytes));
    if ((rowPitch % DX12::kTextureCopyRowPitchAlignmentBytes) != 0u)
    {
        Logger::Log::Error("DX12CommandList::CopyTextureSubresourceToBuffer: rowPitch {} is not 256-byte aligned",
                           rowPitch);
        return;
    }

    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = srcTex->Resource.Get();
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = ComputeSubresourceIndex(mip, layer, srcTex->MipLevels);

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = dstBuf->Resource.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Offset = DstOffsetBytes;
    dstLoc.PlacedFootprint.Footprint.Format = srcTex->NativeFormat;
    dstLoc.PlacedFootprint.Footprint.Width = width;
    dstLoc.PlacedFootprint.Footprint.Height = height;
    dstLoc.PlacedFootprint.Footprint.Depth = depth;
    dstLoc.PlacedFootprint.Footprint.RowPitch = rowPitch;

    D3D12_BOX box{};
    box.left = SrcX;
    box.top = SrcY;
    box.front = 0u;
    box.right = SrcX + width;
    box.bottom = SrcY + height;
    box.back = depth;

    FlushBarriers();
    m_CommandList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, &box);
}

void DX12CommandList::ClearColorImageSubresource(TextureHandle texture, uint32_t mip, uint32_t layer,
                                                 const ColorLinear& color)
{
    if (!m_IsRecording)
    {
        return;
    }
    DX12TextureObject* tex = m_Device.GetTextureObject(texture);
    if (tex == nullptr || !tex->Resource)
    {
        return;
    }
    if (mip == 0u && layer == 0u && tex->RtvAlloc.IsValid())
    {
        FlushBarriers();
        m_CommandList->ClearRenderTargetView(
            D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(tex->RtvAlloc.CpuHandle)}, &color.r, 0u, nullptr);
        return;
    }
    if ((static_cast<TextureUsage>(tex->Usage) & TextureUsage::RenderTarget) != TextureUsage::None)
    {
        DX12::DescriptorAllocation rtvAlloc{};
        if (m_Device.AllocateTransientRtv(rtvAlloc))
        {
            TextureViewDesc viewDesc{};
            viewDesc.baseMip = mip;
            viewDesc.levelCount = 1u;
            viewDesc.baseLayer = layer;
            viewDesc.layerCount = 1u;
            const D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{static_cast<SIZE_T>(rtvAlloc.CpuHandle)};
            if (m_Device.CreateSubresourceRtv(texture, viewDesc, rtvHandle))
            {
                FlushBarriers();
                m_CommandList->ClearRenderTargetView(rtvHandle, &color.r, 0u, nullptr);
            }
            m_Device.RetireDescriptorAllocation(rtvAlloc);
        }
        return;
    }
    if ((static_cast<TextureUsage>(tex->Usage) & TextureUsage::UnorderedAccess) != TextureUsage::None &&
        m_QueueType != IDevice::QueueType::Transfer)
    {
        DX12::DescriptorAllocation cpuAlloc{};
        DX12::DescriptorAllocation gpuAlloc{};
        if (m_Device.GetCpuResourceAllocator().AllocatePersistent(1u, cpuAlloc) &&
            m_Device.GetShaderResourceAllocator().AllocateTransient(1u, gpuAlloc))
        {
            const D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle{static_cast<SIZE_T>(cpuAlloc.CpuHandle)};
            if (m_Device.CreateSubresourceUav(texture, mip, layer, cpuHandle))
            {
                m_Device.GetD3D12Device()->CopyDescriptorsSimple(
                    1u, D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(gpuAlloc.CpuHandle)},
                    cpuHandle, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                BindActiveDescriptorHeaps();
                FlushBarriers();
                m_CommandList->ClearUnorderedAccessViewFloat(
                    D3D12_GPU_DESCRIPTOR_HANDLE{gpuAlloc.GpuHandle}, cpuHandle,
                    tex->Resource.Get(), &color.r, 0u, nullptr);
            }
            m_Device.GetCpuResourceAllocator().FreePersistent(cpuAlloc);
        }
        else if (cpuAlloc.IsValid())
        {
            m_Device.GetCpuResourceAllocator().FreePersistent(cpuAlloc);
        }
    }
}

void DX12CommandList::CopyBufferToTextureSubresource(BufferHandle srcBuffer, TextureHandle dstTexture,
                                                     uint32_t mip, uint32_t layer, uint32_t width, uint32_t height,
                                                     size_t srcOffsetBytes, size_t srcRowPitchBytes, uint32_t depth,
                                                     size_t /*srcSlicePitchBytes*/, uint32_t dstX, uint32_t dstY,
                                                     ResourceState /*currentState*/)
{
    if (!m_IsRecording || width == 0u || height == 0u || depth == 0u)
    {
        return;
    }
    DX12BufferObject* srcBuf = m_Device.GetBufferObject(srcBuffer);
    DX12TextureObject* dstTex = m_Device.GetTextureObject(dstTexture);
    if (srcBuf == nullptr || !srcBuf->Resource || dstTex == nullptr || !dstTex->Resource)
    {
        return;
    }

    const DX12::FormatInfo fmtInfo = DX12::GetFormatInfo(dstTex->Format);
    const uint32_t tightRowBytes = fmtInfo.IsCompressed
                                       ? ((width + fmtInfo.BlockWidth - 1u) / fmtInfo.BlockWidth) *
                                             fmtInfo.BytesPerTexelOrBlock
                                       : width * fmtInfo.BytesPerTexelOrBlock;
    const uint32_t rowPitch = static_cast<uint32_t>(
        srcRowPitchBytes > 0u ? srcRowPitchBytes
                              : AlignUp64(tightRowBytes, DX12::kTextureCopyRowPitchAlignmentBytes));
    if ((rowPitch % DX12::kTextureCopyRowPitchAlignmentBytes) != 0u)
    {
        Logger::Log::Error("DX12CommandList::CopyBufferToTextureSubresource: rowPitch {} is not 256-byte aligned",
                           rowPitch);
        return;
    }

    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = srcBuf->Resource.Get();
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLoc.PlacedFootprint.Offset = srcOffsetBytes;
    srcLoc.PlacedFootprint.Footprint.Format = dstTex->NativeFormat;
    srcLoc.PlacedFootprint.Footprint.Width = width;
    srcLoc.PlacedFootprint.Footprint.Height = height;
    srcLoc.PlacedFootprint.Footprint.Depth = depth;
    srcLoc.PlacedFootprint.Footprint.RowPitch = rowPitch;

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = dstTex->Resource.Get();
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = ComputeSubresourceIndex(mip, layer, dstTex->MipLevels);

    FlushBarriers();
    m_CommandList->CopyTextureRegion(&dstLoc, dstX, dstY, 0u, &srcLoc, nullptr);
}

void DX12CommandList::BlitImageMip(TextureHandle texture, uint32_t srcMip, uint32_t dstMip,
                                   uint32_t layer)
{
    if (!m_IsRecording || m_QueueType == IDevice::QueueType::Transfer)
    {
        return;
    }
    DX12TextureObject* tex = m_Device.GetTextureObject(texture);
    if (tex == nullptr || !tex->Resource || srcMip >= tex->MipLevels || dstMip >= tex->MipLevels ||
        layer >= tex->ArrayLayers)
    {
        return;
    }
    const MipBlitPipelineState mipPso = m_Device.EnsureMipBlitPipeline();
    if (!mipPso.Valid())
    {
        return;
    }

    DX12::DescriptorAllocation srvAlloc{};
    DX12::DescriptorAllocation uavAlloc{};
    if (!m_Device.GetShaderResourceAllocator().AllocateTransient(1u, srvAlloc) ||
        !m_Device.GetShaderResourceAllocator().AllocateTransient(1u, uavAlloc))
    {
        return;
    }

    if (!m_Device.CreateSubresourceSrv(texture, srcMip, layer,
                                       D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(srvAlloc.CpuHandle)}) ||
        !m_Device.CreateSubresourceUav(texture, dstMip, layer,
                                       D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(uavAlloc.CpuHandle)}))
    {
        return;
    }

    const uint32_t dstW = std::max(1u, tex->Width >> dstMip);
    const uint32_t dstH = std::max(1u, tex->Height >> dstMip);
    const UINT dims[2] = {dstW, dstH};

    BindActiveDescriptorHeaps();
    FlushBarriers();
    m_CommandList->SetPipelineState(mipPso.PipelineState);
    m_CommandList->SetComputeRootSignature(mipPso.RootSignature);
    m_CommandList->SetComputeRoot32BitConstants(0u, 2u, dims, 0u);
    m_CommandList->SetComputeRootDescriptorTable(1u, D3D12_GPU_DESCRIPTOR_HANDLE{srvAlloc.GpuHandle});
    m_CommandList->SetComputeRootDescriptorTable(2u, D3D12_GPU_DESCRIPTOR_HANDLE{uavAlloc.GpuHandle});
    m_CommandList->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);

    D3D12_RESOURCE_BARRIER uavBarrier{};
    uavBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uavBarrier.UAV.pResource = tex->Resource.Get();
    m_CommandList->ResourceBarrier(1u, &uavBarrier);

    m_CurrentPipeline = INVALID_PIPELINE_HANDLE;
    m_CurrentRayTracingPipeline = nullptr;
    m_IsComputePipelineBound = true;
    m_IsRayTracingPipelineBound = false;
}

void DX12CommandList::BeginRenderPass(const RenderPassDesc& desc)
{
    if (!m_IsRecording || m_QueueType != IDevice::QueueType::Graphics)
    {
        return;
    }
    FlushBarriers();
    m_PendingResolves.clear();

    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 8> rtvHandles{};
    uint32_t rtvCount = 0u;
    uint32_t passWidth = 0u;
    uint32_t passHeight = 0u;

    for (uint32_t i = 0; i < std::min(desc.colorTargetCount, 8u); ++i)
    {
        DX12TextureObject* colorTex = m_Device.GetTextureObject(desc.colorTargets[i]);
        if (colorTex == nullptr || !colorTex->Resource)
        {
            continue;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        uint32_t activeMip = 0u;
        uint32_t activeLayer = 0u;
        if (desc.useColorView[i])
        {
            DX12::DescriptorAllocation viewAlloc{};
            if (!m_Device.AllocateTransientRtv(viewAlloc))
            {
                continue;
            }
            rtv = D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(viewAlloc.CpuHandle)};
            if (!m_Device.CreateSubresourceRtv(desc.colorTargets[i], desc.colorViewDesc[i], rtv))
            {
                m_Device.RetireDescriptorAllocation(viewAlloc);
                continue;
            }
            m_Device.RetireDescriptorAllocation(viewAlloc);
            activeMip = desc.colorViewDesc[i].baseMip;
            activeLayer = desc.colorViewDesc[i].baseLayer;
        }
        else if (colorTex->RtvAlloc.IsValid())
        {
            rtv = D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(colorTex->RtvAlloc.CpuHandle)};
        }
        else
        {
            continue;
        }

        rtvHandles[rtvCount++] = rtv;
        if (passWidth == 0u)
        {
            passWidth = std::max(1u, colorTex->Width >> activeMip);
            passHeight = std::max(1u, colorTex->Height >> activeMip);
        }
        if (desc.colorLoadOp[i] == RenderPassDesc::LoadOp::Clear)
        {
            m_CommandList->ClearRenderTargetView(rtv, &desc.clearColorValue[i].r, 0u, nullptr);
        }

        if (desc.resolveColorTargets[i].IsValid() && colorTex->SampleCount > 1u)
        {
            const uint32_t dstMip = desc.useColorResolveView[i] ? desc.colorResolveViewDesc[i].baseMip : 0u;
            const uint32_t dstLayer = desc.useColorResolveView[i] ? desc.colorResolveViewDesc[i].baseLayer : 0u;
            if (DX12TextureObject* dstTex = m_Device.GetTextureObject(desc.resolveColorTargets[i]);
                dstTex && dstTex->Resource)
            {
                PendingResolve res{};
                res.SrcTexture = desc.colorTargets[i];
                res.DstTexture = desc.resolveColorTargets[i];
                res.SrcSubresource = ComputeSubresourceIndex(activeMip, activeLayer, colorTex->MipLevels);
                res.DstSubresource = ComputeSubresourceIndex(dstMip, dstLayer, dstTex->MipLevels);
                res.Format = static_cast<DXGI_FORMAT>(DX12::ToDxgiFormat(colorTex->Format));
                m_PendingResolves.push_back(res);
            }
        }
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle{};
    D3D12_CPU_DESCRIPTOR_HANDLE* dsvPtr = nullptr;
    if (desc.depthTarget.IsValid())
    {
        DX12TextureObject* depthTex = m_Device.GetTextureObject(desc.depthTarget);
        if (depthTex != nullptr && depthTex->Resource)
        {
            bool hasDsv = false;
            uint32_t depthMip = 0u;
            if (desc.useDepthView || desc.depthReadOnly)
            {
                DX12::DescriptorAllocation dsvAlloc{};
                if (m_Device.AllocateTransientDsv(dsvAlloc))
                {
                    dsvHandle = D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(dsvAlloc.CpuHandle)};
                    TextureViewDesc vd = desc.useDepthView ? desc.depthViewDesc : TextureViewDesc{};
                    hasDsv = m_Device.CreateSubresourceDsv(desc.depthTarget, vd, desc.depthReadOnly, dsvHandle);
                    m_Device.RetireDescriptorAllocation(dsvAlloc);
                    depthMip = vd.baseMip;
                }
            }
            else if (depthTex->DsvAlloc.IsValid())
            {
                dsvHandle = D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(depthTex->DsvAlloc.CpuHandle)};
                hasDsv = true;
            }

            if (hasDsv)
            {
                dsvPtr = &dsvHandle;
                if (passWidth == 0u)
                {
                    passWidth = std::max(1u, depthTex->Width >> depthMip);
                    passHeight = std::max(1u, depthTex->Height >> depthMip);
                }
                D3D12_CLEAR_FLAGS clearFlags = static_cast<D3D12_CLEAR_FLAGS>(0);
                if (!desc.depthReadOnly && desc.depthLoadOp == RenderPassDesc::LoadOp::Clear)
                {
                    clearFlags |= D3D12_CLEAR_FLAG_DEPTH;
                }
                if (desc.stencilLoadOp == RenderPassDesc::LoadOp::Clear)
                {
                    clearFlags |= D3D12_CLEAR_FLAG_STENCIL;
                }
                if (clearFlags != static_cast<D3D12_CLEAR_FLAGS>(0))
                {
                    m_CommandList->ClearDepthStencilView(dsvHandle, clearFlags, desc.clearDepthValue,
                                                         static_cast<UINT8>(desc.clearStencilValue), 0u, nullptr);
                }
            }
        }
    }

    m_CommandList->OMSetRenderTargets(rtvCount, rtvCount > 0u ? rtvHandles.data() : nullptr, FALSE, dsvPtr);
    if (passWidth > 0u && passHeight > 0u)
    {
        SetViewport(0.0f, 0.0f, static_cast<float>(passWidth), static_cast<float>(passHeight));
        SetScissor(0u, 0u, passWidth, passHeight);
    }

#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList5_INTERFACE_DEFINED__)
    if (desc.shadingRateImage.IsValid() && m_CommandList5 &&
        m_Device.GetCapabilities().supportsVariableRateShadingImage)
    {
        if (DX12TextureObject* vrsTex = m_Device.GetTextureObject(desc.shadingRateImage); vrsTex && vrsTex->Resource)
        {
            m_CommandList5->RSSetShadingRateImage(vrsTex->Resource.Get());
            m_BoundShadingRateImage = true;
        }
    }
#endif
    m_InRenderPass = true;
}

void DX12CommandList::EndRenderPass()
{
    if (!m_IsRecording || !m_InRenderPass)
    {
        return;
    }
    FlushBarriers();

#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList5_INTERFACE_DEFINED__)
    if (m_BoundShadingRateImage && m_CommandList5)
    {
        m_CommandList5->RSSetShadingRateImage(nullptr);
        m_BoundShadingRateImage = false;
    }
#endif

    for (const PendingResolve& res : m_PendingResolves)
    {
        DX12TextureObject* srcTex = m_Device.GetTextureObject(res.SrcTexture);
        DX12TextureObject* dstTex = m_Device.GetTextureObject(res.DstTexture);
        if (srcTex == nullptr || !srcTex->Resource || dstTex == nullptr || !dstTex->Resource)
        {
            continue;
        }
        D3D12_RESOURCE_BARRIER pre[2]{};
        pre[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pre[0].Transition = {srcTex->Resource.Get(), res.SrcSubresource,
                             D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE};
        pre[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        pre[1].Transition = {dstTex->Resource.Get(), res.DstSubresource,
                             D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_DEST};
        m_CommandList->ResourceBarrier(2u, pre);

        m_CommandList->ResolveSubresource(dstTex->Resource.Get(), res.DstSubresource,
                                          srcTex->Resource.Get(), res.SrcSubresource, res.Format);

        D3D12_RESOURCE_BARRIER post[2]{};
        post[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        post[0].Transition = {srcTex->Resource.Get(), res.SrcSubresource,
                              D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
        post[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        post[1].Transition = {dstTex->Resource.Get(), res.DstSubresource,
                              D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET};
        m_CommandList->ResourceBarrier(2u, post);
    }
    m_PendingResolves.clear();
    m_InRenderPass = false;
}

void DX12CommandList::SetViewport(float x, float y, float width, float height)
{
    if (!m_IsRecording || m_QueueType != IDevice::QueueType::Graphics)
    {
        return;
    }
    D3D12_VIEWPORT vp{};
    vp.TopLeftX = x;
    vp.TopLeftY = y;
    vp.Width = width;
    vp.Height = height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    m_CommandList->RSSetViewports(1u, &vp);
}

void DX12CommandList::SetScissor(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    if (!m_IsRecording || m_QueueType != IDevice::QueueType::Graphics)
    {
        return;
    }
    D3D12_RECT rect{};
    rect.left = static_cast<LONG>(x);
    rect.top = static_cast<LONG>(y);
    rect.right = static_cast<LONG>(x + width);
    rect.bottom = static_cast<LONG>(y + height);
    m_CommandList->RSSetScissorRects(1u, &rect);
}

void DX12CommandList::SetDepthBounds(float minDepth, float maxDepth)
{
    if (m_IsRecording && m_CommandList1)
    {
        m_CommandList1->OMSetDepthBounds(minDepth, maxDepth);
    }
}

void DX12CommandList::SetPrimitiveTopology(PrimitiveTopology topology)
{
    if (m_IsRecording && m_QueueType == IDevice::QueueType::Graphics)
    {
        m_CommandList->IASetPrimitiveTopology(
            static_cast<D3D_PRIMITIVE_TOPOLOGY>(DX12::ToDx12PrimitiveTopology(topology)));
    }
}

void DX12CommandList::SetShadingRate(ShadingRate rate, ShadingRateCombiner primitiveCombiner,
                                     ShadingRateCombiner imageCombiner)
{
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList5_INTERFACE_DEFINED__)
    if (!m_IsRecording || !m_CommandList5 || !m_Device.GetCapabilities().supportsVariableRateShading)
    {
        return;
    }
    const D3D12_SHADING_RATE_COMBINER combiners[2] = {
        static_cast<D3D12_SHADING_RATE_COMBINER>(DX12::ToDx12ShadingRateCombiner(primitiveCombiner)),
        static_cast<D3D12_SHADING_RATE_COMBINER>(DX12::ToDx12ShadingRateCombiner(imageCombiner)),
    };
    m_CommandList5->RSSetShadingRate(
        static_cast<D3D12_SHADING_RATE>(DX12::ToDx12ShadingRate(rate)), combiners);
#else
    (void)rate;
    (void)primitiveCombiner;
    (void)imageCombiner;
#endif
}

void DX12CommandList::Barrier(const ResourceBarrier& barrier)
{
    if (!m_IsRecording)
    {
        return;
    }

    ID3D12Resource* resource = nullptr;
    uint32_t mipLevels = 1u;
    uint32_t arrayLayers = 1u;
    if (barrier.type == ResourceBarrier::Buffer)
    {
        if (DX12BufferObject* buf = m_Device.GetBufferObject(barrier.bufferHandle))
        {
            resource = buf->Resource.Get();
        }
    }
    else if (barrier.type == ResourceBarrier::Texture)
    {
        if (DX12TextureObject* tex = m_Device.GetTextureObject(barrier.textureHandle))
        {
            resource = tex->Resource.Get();
            mipLevels = tex->MipLevels;
            arrayLayers = tex->ArrayLayers;
        }
    }
    else if (barrier.type == ResourceBarrier::Memory)
    {
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
        if (m_CommandList7 && m_Device.SupportsEnhancedBarriers())
        {
            D3D12_GLOBAL_BARRIER gb{};
            gb.SyncBefore = D3D12_BARRIER_SYNC_ALL;
            gb.SyncAfter = D3D12_BARRIER_SYNC_ALL;
            gb.AccessBefore = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
            gb.AccessAfter = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
            m_PendingGlobalBarriers.push_back(gb);
            return;
        }
#endif
        D3D12_RESOURCE_BARRIER uav{};
        uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uav.UAV.pResource = nullptr;
        m_PendingBarriers.push_back(uav);
        return;
    }

    if (resource == nullptr)
    {
        return;
    }

#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
    if (m_CommandList7 && m_Device.SupportsEnhancedBarriers())
    {
        const DX12::EnhancedBarrierState beforeE = DX12::ToDx12EnhancedBarrierState(barrier.stateBefore);
        const DX12::EnhancedBarrierState afterE = DX12::ToDx12EnhancedBarrierState(barrier.stateAfter);
        if (barrier.type == ResourceBarrier::Buffer)
        {
            D3D12_BUFFER_BARRIER bb{};
            bb.SyncBefore = static_cast<D3D12_BARRIER_SYNC>(beforeE.Sync);
            bb.SyncAfter = static_cast<D3D12_BARRIER_SYNC>(afterE.Sync);
            bb.AccessBefore = static_cast<D3D12_BARRIER_ACCESS>(beforeE.Access);
            bb.AccessAfter = static_cast<D3D12_BARRIER_ACCESS>(afterE.Access);
            bb.pResource = resource;
            bb.Offset = 0u;
            bb.Size = UINT64_MAX;
            m_PendingBufferBarriers.push_back(bb);
        }
        else
        {
            D3D12_TEXTURE_BARRIER tb{};
            tb.SyncBefore = static_cast<D3D12_BARRIER_SYNC>(beforeE.Sync);
            tb.SyncAfter = static_cast<D3D12_BARRIER_SYNC>(afterE.Sync);
            tb.AccessBefore = static_cast<D3D12_BARRIER_ACCESS>(beforeE.Access);
            tb.AccessAfter = static_cast<D3D12_BARRIER_ACCESS>(afterE.Access);
            tb.LayoutBefore = static_cast<D3D12_BARRIER_LAYOUT>(beforeE.Layout);
            tb.LayoutAfter = static_cast<D3D12_BARRIER_LAYOUT>(afterE.Layout);
            tb.pResource = resource;
            const DX12::TextureBarrierSubresourcePlan subPlan = DX12::PlanTextureBarrierSubresources(
                barrier.subresource.baseMip, barrier.subresource.levelCount,
                barrier.subresource.baseLayer, barrier.subresource.layerCount,
                mipLevels, arrayLayers);
            tb.Subresources.IndexOrFirstMipLevel = subPlan.IndexOrFirstMipLevel;
            tb.Subresources.NumMipLevels = subPlan.NumMipLevels;
            tb.Subresources.FirstArraySlice = subPlan.FirstArraySlice;
            tb.Subresources.NumArraySlices = subPlan.NumArraySlices;
            tb.Subresources.FirstPlane = subPlan.FirstPlane;
            tb.Subresources.NumPlanes = subPlan.NumPlanes;
            tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
            m_PendingTextureBarriers.push_back(tb);
        }
        return;
    }
#endif

    const D3D12_RESOURCE_STATES before = static_cast<D3D12_RESOURCE_STATES>(
        DX12::ToDx12ResourceState(barrier.stateBefore));
    const D3D12_RESOURCE_STATES after = static_cast<D3D12_RESOURCE_STATES>(
        DX12::ToDx12ResourceState(barrier.stateAfter));

    if (before == after)
    {
        if (after == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            D3D12_RESOURCE_BARRIER uav{};
            uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            uav.UAV.pResource = resource;
            m_PendingBarriers.push_back(uav);
        }
        return;
    }

    D3D12_RESOURCE_BARRIER transition{};
    transition.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    transition.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    transition.Transition.pResource = resource;
    transition.Transition.StateBefore = before;
    transition.Transition.StateAfter = after;

    if (barrier.type == ResourceBarrier::Texture &&
        (barrier.subresource.levelCount == 1u && barrier.subresource.layerCount == 1u))
    {
        transition.Transition.Subresource =
            ComputeSubresourceIndex(barrier.subresource.baseMip, barrier.subresource.baseLayer, mipLevels);
    }
    else
    {
        transition.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }

    m_PendingBarriers.push_back(transition);
}

void DX12CommandList::BarrierBatch(const std::vector<ResourceBarrier>& barriers)
{
    for (const ResourceBarrier& barrier : barriers)
    {
        Barrier(barrier);
    }
    FlushBarriers();
}

void DX12CommandList::BeginEvent(const char* name)
{
    if (!m_IsRecording || name == nullptr)
    {
        return;
    }
    m_CommandList->BeginEvent(kPixEventAnsiVersion, name, static_cast<UINT>(std::strlen(name) + 1u));
}

void DX12CommandList::EndEvent()
{
    if (m_IsRecording)
    {
        m_CommandList->EndEvent();
    }
}

void DX12CommandList::SetMarker(const char* name)
{
    if (!m_IsRecording || name == nullptr)
    {
        return;
    }
    m_CommandList->SetMarker(kPixEventAnsiVersion, name, static_cast<UINT>(std::strlen(name) + 1u));
}

void DX12CommandList::GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight)
{
    m_Device.GetTextureSize(texture, outWidth, outHeight);
}

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
