#include "DX12QueryPool.h"

#include <algorithm>

#if defined(_WIN32) && defined(GE_RENDERING_DX12)
#include "DX12CommandList.h"
#include "Logger/Logger.h"

#include <cstring>
#endif

namespace GameEngine::Rendering::DX12
{

QueryPoolSliceLayout ComputeQueryPoolSliceLayout(const IQueryPool::Config& config) noexcept
{
    QueryPoolSliceLayout layout{};
    layout.FramesInFlight = std::max(1u, config.FramesInFlight);
    layout.TimestampPerFrame = config.MaxTimestampQueries;
    layout.OcclusionPerFrame = config.MaxOcclusionQueries;
    layout.PipelineStatsPerFrame = config.MaxPipelineStatsQueries;
    layout.TotalTimestampSlots = layout.TimestampPerFrame * layout.FramesInFlight;
    layout.TotalOcclusionSlots = layout.OcclusionPerFrame * layout.FramesInFlight;
    layout.TotalPipelineStatsSlots = layout.PipelineStatsPerFrame * layout.FramesInFlight;
    layout.TimestampReadbackBytes = static_cast<uint64_t>(layout.TotalTimestampSlots) * sizeof(uint64_t);
    layout.OcclusionReadbackBytes = static_cast<uint64_t>(layout.TotalOcclusionSlots) * sizeof(uint64_t);
    // D3D12_QUERY_DATA_PIPELINE_STATISTICS consists of 11 UINT64 fields (88 bytes).
    layout.PipelineStatsReadbackBytes = static_cast<uint64_t>(layout.TotalPipelineStatsSlots) * 88ull;
    return layout;
}

double ComputeTimestampPeriodNs(uint64_t timestampFrequencyHz) noexcept
{
    if (timestampFrequencyHz == 0u)
    {
        return 0.0;
    }
    return 1000000000.0 / static_cast<double>(timestampFrequencyHz);
}

bool ComputeTimestampSpanTicks(uint64_t beginTick, uint64_t endTick, uint64_t& outTicks) noexcept
{
    if (endTick < beginTick)
    {
        outTicks = 0u;
        return false;
    }
    outTicks = endTick - beginTick;
    return true;
}

double TimestampTicksToMs(uint64_t ticks, uint64_t timestampFrequencyHz) noexcept
{
    if (timestampFrequencyHz == 0u)
    {
        return 0.0;
    }
    return (static_cast<double>(ticks) * 1000.0) / static_cast<double>(timestampFrequencyHz);
}

} // namespace GameEngine::Rendering::DX12

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

namespace GameEngine::Rendering
{

static_assert(sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS) == 88u,
              "QueryPoolSliceLayout pipeline-stats stride must match D3D12_QUERY_DATA_PIPELINE_STATISTICS");

DX12QueryPool::DX12QueryPool(ID3D12Device* device, ID3D12CommandQueue* directQueue, const Config& config)
    : m_Device(device), m_DirectQueue(directQueue), m_Config(config)
{
}

DX12QueryPool::~DX12QueryPool()
{
    Shutdown();
}

bool DX12QueryPool::CreateQueryHeap(D3D12_QUERY_HEAP_TYPE type, uint32_t count,
                                    Microsoft::WRL::ComPtr<ID3D12QueryHeap>& outHeap)
{
    outHeap.Reset();
    if (m_Device == nullptr || count == 0u)
    {
        return true;
    }
    D3D12_QUERY_HEAP_DESC desc{};
    desc.Type = type;
    desc.Count = count;
    desc.NodeMask = 0u;
    const HRESULT hr = m_Device->CreateQueryHeap(&desc, IID_PPV_ARGS(&outHeap));
    if (FAILED(hr))
    {
        Logger::Log::Warning("DX12QueryPool: CreateQueryHeap(type={}, count={}) failed (hr=0x{:08x})",
                             static_cast<uint32_t>(type), count, static_cast<uint32_t>(hr));
        return false;
    }
    return true;
}

bool DX12QueryPool::CreateReadbackBuffer(uint64_t sizeBytes,
                                         Microsoft::WRL::ComPtr<ID3D12Resource>& outBuffer,
                                         void*& outMapped)
{
    outBuffer.Reset();
    outMapped = nullptr;
    if (m_Device == nullptr || sizeBytes == 0u)
    {
        return true;
    }
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_READBACK;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = sizeBytes;
    desc.Height = 1u;
    desc.DepthOrArraySize = 1u;
    desc.MipLevels = 1u;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    const HRESULT hr = m_Device->CreateCommittedResource(
        &heapProps, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr, IID_PPV_ARGS(&outBuffer));
    if (FAILED(hr) || !outBuffer)
    {
        return false;
    }
    if (FAILED(outBuffer->Map(0u, nullptr, &outMapped)))
    {
        outBuffer.Reset();
        outMapped = nullptr;
        return false;
    }
    std::memset(outMapped, 0, static_cast<size_t>(sizeBytes));
    return true;
}

bool DX12QueryPool::Initialize()
{
    if (m_Valid)
    {
        return true;
    }
    if (m_Device == nullptr || m_DirectQueue == nullptr)
    {
        return false;
    }

    m_Layout = DX12::ComputeQueryPoolSliceLayout(m_Config);
    if (FAILED(m_DirectQueue->GetTimestampFrequency(&m_TimestampFrequencyHz)))
    {
        m_TimestampFrequencyHz = 0u;
    }

    if (m_Layout.TotalTimestampSlots > 0u)
    {
        if (!CreateQueryHeap(D3D12_QUERY_HEAP_TYPE_TIMESTAMP, m_Layout.TotalTimestampSlots, m_TimestampHeap) ||
            !CreateReadbackBuffer(m_Layout.TimestampReadbackBytes, m_TimestampReadback, m_TimestampMapped))
        {
            Shutdown();
            return false;
        }
    }

    if (m_Layout.TotalOcclusionSlots > 0u)
    {
        if (!CreateQueryHeap(D3D12_QUERY_HEAP_TYPE_OCCLUSION, m_Layout.TotalOcclusionSlots, m_OcclusionHeap) ||
            !CreateReadbackBuffer(m_Layout.OcclusionReadbackBytes, m_OcclusionReadback, m_OcclusionMapped))
        {
            m_OcclusionHeap.Reset();
            m_OcclusionReadback.Reset();
            m_OcclusionMapped = nullptr;
        }
    }

    if (m_Layout.TotalPipelineStatsSlots > 0u)
    {
        if (!CreateQueryHeap(D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS,
                             m_Layout.TotalPipelineStatsSlots, m_PipelineStatsHeap) ||
            !CreateReadbackBuffer(m_Layout.PipelineStatsReadbackBytes, m_PipelineStatsReadback,
                                  m_PipelineStatsMapped))
        {
            m_PipelineStatsHeap.Reset();
            m_PipelineStatsReadback.Reset();
            m_PipelineStatsMapped = nullptr;
        }
    }

    m_Frames.resize(m_Layout.FramesInFlight);
    for (FrameSlice& slice : m_Frames)
    {
        slice.TimestampNames.resize(m_Layout.TimestampPerFrame);
        slice.OcclusionNames.resize(m_Layout.OcclusionPerFrame);
        slice.CachedTimestamps.assign(m_Layout.TimestampPerFrame, 0u);
        slice.CachedOcclusions.assign(m_Layout.OcclusionPerFrame, 0u);
        slice.CachedPipelineStats.assign(m_Layout.PipelineStatsPerFrame, PipelineStatistics{});
    }
    m_CurrentFrame = 0u;
    m_Valid = true;
    return true;
}

void DX12QueryPool::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto unmap = [](Microsoft::WRL::ComPtr<ID3D12Resource>& buf, void*& ptr)
    {
        if (buf && ptr != nullptr)
        {
            buf->Unmap(0u, nullptr);
        }
        ptr = nullptr;
        buf.Reset();
    };
    unmap(m_TimestampReadback, m_TimestampMapped);
    unmap(m_OcclusionReadback, m_OcclusionMapped);
    unmap(m_PipelineStatsReadback, m_PipelineStatsMapped);
    m_TimestampHeap.Reset();
    m_OcclusionHeap.Reset();
    m_PipelineStatsHeap.Reset();
    m_Frames.clear();
    m_TimestampFrequencyHz = 0u;
    m_Valid = false;
}

void DX12QueryPool::ResolveSliceFromReadback(uint32_t frameSlot)
{
    FrameSlice& slice = m_Frames[frameSlot];
    if (m_TimestampMapped != nullptr && slice.TimestampCount > 0u)
    {
        const auto* src = static_cast<const uint64_t*>(m_TimestampMapped) + m_Layout.TimestampOffset(frameSlot);
        std::memcpy(slice.CachedTimestamps.data(), src, slice.TimestampCount * sizeof(uint64_t));
        slice.TimestampCacheValid = true;
    }
    else
    {
        slice.TimestampCacheValid = false;
    }

    if (m_OcclusionMapped != nullptr && slice.OcclusionCount > 0u)
    {
        const auto* src = static_cast<const uint64_t*>(m_OcclusionMapped) + m_Layout.OcclusionOffset(frameSlot);
        std::memcpy(slice.CachedOcclusions.data(), src, slice.OcclusionCount * sizeof(uint64_t));
        slice.OcclusionCacheValid = true;
    }
    else
    {
        slice.OcclusionCacheValid = false;
    }

    if (m_PipelineStatsMapped != nullptr && slice.PipelineStatsCount > 0u)
    {
        const auto* src = static_cast<const D3D12_QUERY_DATA_PIPELINE_STATISTICS*>(m_PipelineStatsMapped) +
                          m_Layout.PipelineStatsOffset(frameSlot);
        for (uint32_t i = 0u; i < slice.PipelineStatsCount; ++i)
        {
            PipelineStatistics& dst = slice.CachedPipelineStats[i];
            dst.InputAssemblyVertices = src[i].IAVertices;
            dst.InputAssemblyPrimitives = src[i].IAPrimitives;
            dst.VertexShaderInvocations = src[i].VSInvocations;
            dst.ClippingInvocations = src[i].CInvocations;
            dst.ClippingPrimitives = src[i].CPrimitives;
            dst.FragmentShaderInvocations = src[i].PSInvocations;
            dst.ComputeShaderInvocations = src[i].CSInvocations;
        }
        slice.PipelineStatsCacheValid = true;
    }
    else
    {
        slice.PipelineStatsCacheValid = false;
    }
}

void DX12QueryPool::BeginFrame(uint32_t frameIndex)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return;
    }
    m_CurrentFrame = frameIndex % static_cast<uint32_t>(m_Frames.size());
    ResolveSliceFromReadback(m_CurrentFrame);

    FrameSlice& slice = m_Frames[m_CurrentFrame];
    slice.TimestampCount = 0u;
    slice.OcclusionCount = 0u;
    slice.PipelineStatsCount = 0u;
    slice.ResolvedTimestampCount = 0u;
    slice.ResolvedOcclusionCount = 0u;
    slice.ResolvedPipelineStatsCount = 0u;
}

void DX12QueryPool::InvalidateCachedTimestampResults(uint32_t frameIndex)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return;
    }
    m_Frames[frameIndex % static_cast<uint32_t>(m_Frames.size())].TimestampCacheValid = false;
}

void DX12QueryPool::EndFrame()
{
}

bool DX12QueryPool::SupportsTimestamps(const CommandList* commandList) const
{
    if (!m_Valid || !m_TimestampHeap || m_TimestampFrequencyHz == 0u)
    {
        return false;
    }
    if (commandList == nullptr)
    {
        return true;
    }
    const auto* dxCmd = static_cast<const DX12CommandList*>(commandList);
    return dxCmd->GetQueueType() == IDevice::QueueType::Graphics ||
           dxCmd->GetQueueType() == IDevice::QueueType::Compute;
}

uint32_t DX12QueryPool::WriteTimestamp(CommandList* commandList, TimestampPoint /*point*/,
                                       const std::string& name)
{
    if (!SupportsTimestamps(commandList) || commandList == nullptr)
    {
        return UINT32_MAX;
    }
    auto* dxCmd = static_cast<DX12CommandList*>(commandList);
    ID3D12GraphicsCommandList* native = dxCmd->GetNativeCommandList();
    if (native == nullptr)
    {
        return UINT32_MAX;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (slice.TimestampCount >= m_Layout.TimestampPerFrame)
    {
        return UINT32_MAX;
    }
    const uint32_t localIdx = slice.TimestampCount++;
    slice.TimestampNames[localIdx] = name;
    const uint32_t heapIdx = m_Layout.TimestampOffset(m_CurrentFrame) + localIdx;
    native->EndQuery(m_TimestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, heapIdx);
    return localIdx;
}

bool DX12QueryPool::GetTimestampSpanTicks(uint32_t beginQuery, uint32_t endQuery, uint64_t& outTicks) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return false;
    }
    const FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (!slice.TimestampCacheValid ||
        beginQuery >= slice.CachedTimestamps.size() ||
        endQuery >= slice.CachedTimestamps.size())
    {
        return false;
    }
    return DX12::ComputeTimestampSpanTicks(
        slice.CachedTimestamps[beginQuery], slice.CachedTimestamps[endQuery], outTicks);
}

uint32_t DX12QueryPool::BeginOcclusionQuery(CommandList* commandList, const std::string& name)
{
    if (!m_Valid || !m_OcclusionHeap || commandList == nullptr)
    {
        return UINT32_MAX;
    }
    auto* dxCmd = static_cast<DX12CommandList*>(commandList);
    ID3D12GraphicsCommandList* native = dxCmd->GetNativeCommandList();
    if (native == nullptr || dxCmd->GetQueueType() != IDevice::QueueType::Graphics)
    {
        return UINT32_MAX;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (slice.OcclusionCount >= m_Layout.OcclusionPerFrame)
    {
        return UINT32_MAX;
    }
    const uint32_t localIdx = slice.OcclusionCount++;
    slice.OcclusionNames[localIdx] = name;
    const uint32_t heapIdx = m_Layout.OcclusionOffset(m_CurrentFrame) + localIdx;
    native->BeginQuery(m_OcclusionHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, heapIdx);
    return localIdx;
}

void DX12QueryPool::EndOcclusionQuery(CommandList* commandList, uint32_t queryIndex)
{
    if (!m_Valid || !m_OcclusionHeap || commandList == nullptr || queryIndex == UINT32_MAX)
    {
        return;
    }
    auto* dxCmd = static_cast<DX12CommandList*>(commandList);
    ID3D12GraphicsCommandList* native = dxCmd->GetNativeCommandList();
    if (native == nullptr || queryIndex >= m_Layout.OcclusionPerFrame)
    {
        return;
    }
    const uint32_t heapIdx = m_Layout.OcclusionOffset(m_CurrentFrame) + queryIndex;
    native->EndQuery(m_OcclusionHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION, heapIdx);
}

uint32_t DX12QueryPool::BeginPipelineStats(CommandList* commandList, const std::string& /*name*/)
{
    if (!m_Valid || !m_PipelineStatsHeap || commandList == nullptr)
    {
        return UINT32_MAX;
    }
    auto* dxCmd = static_cast<DX12CommandList*>(commandList);
    ID3D12GraphicsCommandList* native = dxCmd->GetNativeCommandList();
    if (native == nullptr || dxCmd->GetQueueType() != IDevice::QueueType::Graphics)
    {
        return UINT32_MAX;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (slice.PipelineStatsCount >= m_Layout.PipelineStatsPerFrame)
    {
        return UINT32_MAX;
    }
    const uint32_t localIdx = slice.PipelineStatsCount++;
    const uint32_t heapIdx = m_Layout.PipelineStatsOffset(m_CurrentFrame) + localIdx;
    native->BeginQuery(m_PipelineStatsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, heapIdx);
    return localIdx;
}

void DX12QueryPool::EndPipelineStats(CommandList* commandList, uint32_t queryIndex)
{
    if (!m_Valid || !m_PipelineStatsHeap || commandList == nullptr || queryIndex == UINT32_MAX)
    {
        return;
    }
    auto* dxCmd = static_cast<DX12CommandList*>(commandList);
    ID3D12GraphicsCommandList* native = dxCmd->GetNativeCommandList();
    if (native == nullptr || queryIndex >= m_Layout.PipelineStatsPerFrame)
    {
        return;
    }
    const uint32_t heapIdx = m_Layout.PipelineStatsOffset(m_CurrentFrame) + queryIndex;
    native->EndQuery(m_PipelineStatsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, heapIdx);
}

bool DX12QueryPool::GetTimestampResult(uint32_t queryIndex, QueryResult& outResult)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return false;
    }
    const FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (!slice.TimestampCacheValid || queryIndex >= slice.CachedTimestamps.size())
    {
        outResult = {};
        return false;
    }
    outResult.Value = slice.CachedTimestamps[queryIndex];
    outResult.Available = true;
    outResult.Name = queryIndex < slice.TimestampNames.size() ? slice.TimestampNames[queryIndex] : "";
    outResult.Type = QueryType::Timestamp;
    return true;
}

bool DX12QueryPool::GetOcclusionResult(uint32_t queryIndex, QueryResult& outResult)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return false;
    }
    const FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (!slice.OcclusionCacheValid || queryIndex >= slice.CachedOcclusions.size())
    {
        outResult = {};
        return false;
    }
    outResult.Value = slice.CachedOcclusions[queryIndex];
    outResult.Available = true;
    outResult.Name = queryIndex < slice.OcclusionNames.size() ? slice.OcclusionNames[queryIndex] : "";
    outResult.Type = QueryType::Occlusion;
    return true;
}

bool DX12QueryPool::GetPipelineStatsResult(uint32_t queryIndex, PipelineStatistics& outStatistics) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return false;
    }
    const FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (!slice.PipelineStatsCacheValid || queryIndex >= slice.CachedPipelineStats.size())
    {
        outStatistics = {};
        return false;
    }
    outStatistics = slice.CachedPipelineStats[queryIndex];
    return true;
}

double DX12QueryPool::GetTimestampPeriod() const
{
    return DX12::ComputeTimestampPeriodNs(m_TimestampFrequencyHz);
}

double DX12QueryPool::TimestampToMs(uint64_t timestamp) const
{
    return DX12::TimestampTicksToMs(timestamp, m_TimestampFrequencyHz);
}

std::vector<QueryResult> DX12QueryPool::GetAllTimestampResults() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::vector<QueryResult> out;
    if (!m_Valid || m_Frames.empty())
    {
        return out;
    }
    const FrameSlice& slice = m_Frames[m_CurrentFrame];
    if (!slice.TimestampCacheValid)
    {
        return out;
    }
    out.reserve(slice.CachedTimestamps.size());
    for (size_t i = 0u; i < slice.CachedTimestamps.size(); ++i)
    {
        QueryResult r{};
        r.Value = slice.CachedTimestamps[i];
        r.Available = true;
        r.Name = i < slice.TimestampNames.size() ? slice.TimestampNames[i] : "";
        r.Type = QueryType::Timestamp;
        out.push_back(std::move(r));
    }
    return out;
}

void DX12QueryPool::ResetQueries(CommandList* /*commandList*/)
{
    // Direct3D 12 query heaps do not require explicit GPU reset commands before reuse.
}

void DX12QueryPool::DebugPrintResults() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Valid || m_Frames.empty())
    {
        return;
    }
    const FrameSlice& slice = m_Frames[m_CurrentFrame];
    Logger::Log::Info("DX12QueryPool: frame={} freq={}Hz ts={} occ={} pstats={}",
                      m_CurrentFrame, m_TimestampFrequencyHz,
                      slice.TimestampCount, slice.OcclusionCount, slice.PipelineStatsCount);
}

void DX12QueryPool::ResolveCommandListQueries(ID3D12GraphicsCommandList* cmdList, IDevice::QueueType queueType)
{
    if (!m_Valid || cmdList == nullptr || queueType == IDevice::QueueType::Transfer)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    FrameSlice& slice = m_Frames[m_CurrentFrame];

    if (m_TimestampHeap && m_TimestampReadback && slice.TimestampCount > slice.ResolvedTimestampCount)
    {
        const uint32_t start = slice.ResolvedTimestampCount;
        const uint32_t count = slice.TimestampCount - start;
        const uint32_t heapIdx = m_Layout.TimestampOffset(m_CurrentFrame) + start;
        const uint64_t byteOffset = static_cast<uint64_t>(heapIdx) * sizeof(uint64_t);
        cmdList->ResolveQueryData(m_TimestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
                                  heapIdx, count, m_TimestampReadback.Get(), byteOffset);
        slice.ResolvedTimestampCount = slice.TimestampCount;
    }

    if (queueType == IDevice::QueueType::Graphics)
    {
        if (m_OcclusionHeap && m_OcclusionReadback && slice.OcclusionCount > slice.ResolvedOcclusionCount)
        {
            const uint32_t start = slice.ResolvedOcclusionCount;
            const uint32_t count = slice.OcclusionCount - start;
            const uint32_t heapIdx = m_Layout.OcclusionOffset(m_CurrentFrame) + start;
            const uint64_t byteOffset = static_cast<uint64_t>(heapIdx) * sizeof(uint64_t);
            cmdList->ResolveQueryData(m_OcclusionHeap.Get(), D3D12_QUERY_TYPE_OCCLUSION,
                                      heapIdx, count, m_OcclusionReadback.Get(), byteOffset);
            slice.ResolvedOcclusionCount = slice.OcclusionCount;
        }

        if (m_PipelineStatsHeap && m_PipelineStatsReadback &&
            slice.PipelineStatsCount > slice.ResolvedPipelineStatsCount)
        {
            const uint32_t start = slice.ResolvedPipelineStatsCount;
            const uint32_t count = slice.PipelineStatsCount - start;
            const uint32_t heapIdx = m_Layout.PipelineStatsOffset(m_CurrentFrame) + start;
            const uint64_t byteOffset = static_cast<uint64_t>(heapIdx) * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
            cmdList->ResolveQueryData(m_PipelineStatsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS,
                                      heapIdx, count, m_PipelineStatsReadback.Get(), byteOffset);
            slice.ResolvedPipelineStatsCount = slice.PipelineStatsCount;
        }
    }
}

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
