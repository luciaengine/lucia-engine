#pragma once

// Portable DirectX 12 query-pool layout and timestamp math helpers (compiled on
// every platform) plus the native ID3D12QueryHeap-backed IQueryPool implementation
// for Windows DX12 builds.

#include "Rendering/Core/Device.h"
#include "Rendering/Core/QueryPool.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32) && defined(GE_RENDERING_DX12)
#include <d3d12.h>
#include <wrl/client.h>
#endif

namespace GameEngine::Rendering::DX12
{

struct QueryPoolSliceLayout
{
    uint32_t TimestampPerFrame = 0u;
    uint32_t OcclusionPerFrame = 0u;
    uint32_t PipelineStatsPerFrame = 0u;
    uint32_t FramesInFlight = 1u;
    uint32_t TotalTimestampSlots = 0u;
    uint32_t TotalOcclusionSlots = 0u;
    uint32_t TotalPipelineStatsSlots = 0u;
    uint64_t TimestampReadbackBytes = 0u;
    uint64_t OcclusionReadbackBytes = 0u;
    uint64_t PipelineStatsReadbackBytes = 0u;

    uint32_t TimestampOffset(uint32_t frameSlot) const noexcept
    {
        return (frameSlot % FramesInFlight) * TimestampPerFrame;
    }

    uint32_t OcclusionOffset(uint32_t frameSlot) const noexcept
    {
        return (frameSlot % FramesInFlight) * OcclusionPerFrame;
    }

    uint32_t PipelineStatsOffset(uint32_t frameSlot) const noexcept
    {
        return (frameSlot % FramesInFlight) * PipelineStatsPerFrame;
    }
};

QueryPoolSliceLayout ComputeQueryPoolSliceLayout(const IQueryPool::Config& config) noexcept;
double ComputeTimestampPeriodNs(uint64_t timestampFrequencyHz) noexcept;
bool ComputeTimestampSpanTicks(uint64_t beginTick, uint64_t endTick, uint64_t& outTicks) noexcept;
double TimestampTicksToMs(uint64_t ticks, uint64_t timestampFrequencyHz) noexcept;

} // namespace GameEngine::Rendering::DX12

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

namespace GameEngine::Rendering
{

class DX12QueryPool final : public IQueryPool
{
  public:
    DX12QueryPool(ID3D12Device* device, ID3D12CommandQueue* directQueue, const Config& config = {});
    ~DX12QueryPool() override;

    bool Initialize() override;
    void Shutdown() override;

    void BeginFrame(uint32_t frameIndex) override;
    void InvalidateCachedTimestampResults(uint32_t frameIndex) override;
    void EndFrame() override;

    bool SupportsTimestamps(const CommandList* commandList) const override;
    uint32_t WriteTimestamp(CommandList* commandList, TimestampPoint point,
                            const std::string& name = "") override;
    TimestampSemantics GetTimestampSemantics() const override { return TimestampSemantics::PipelinePoint; }
    uint32_t GetTimestampUnitId(uint32_t /*queryIndex*/) const override { return kInvalidTimestampUnit; }
    bool GetTimestampSpanTicks(uint32_t beginQuery, uint32_t endQuery,
                               uint64_t& outTicks) const override;

    uint32_t BeginOcclusionQuery(CommandList* commandList, const std::string& name = "") override;
    void EndOcclusionQuery(CommandList* commandList, uint32_t queryIndex) override;

    bool SupportsPipelineStatistics() const override { return m_PipelineStatsHeap != nullptr; }
    uint32_t BeginPipelineStats(CommandList* commandList, const std::string& name = "") override;
    void EndPipelineStats(CommandList* commandList, uint32_t queryIndex) override;

    bool GetTimestampResult(uint32_t queryIndex, QueryResult& outResult) override;
    bool GetOcclusionResult(uint32_t queryIndex, QueryResult& outResult) override;
    bool GetPipelineStatsResult(uint32_t queryIndex, PipelineStatistics& outStatistics) const override;

    double GetTimestampPeriod() const override;
    double TimestampToMs(uint64_t timestamp) const override;
    std::vector<QueryResult> GetAllTimestampResults() const override;
    void ResetQueries(CommandList* commandList) override;
    bool IsValid() const override { return m_Valid; }
    void DebugPrintResults() const override;

    // Resolves queries recorded during the active frame into readback buffers before closing a command list.
    void ResolveCommandListQueries(ID3D12GraphicsCommandList* cmdList, IDevice::QueueType queueType);

  private:
    struct FrameSlice
    {
        uint32_t TimestampCount = 0u;
        uint32_t OcclusionCount = 0u;
        uint32_t PipelineStatsCount = 0u;
        uint32_t ResolvedTimestampCount = 0u;
        uint32_t ResolvedOcclusionCount = 0u;
        uint32_t ResolvedPipelineStatsCount = 0u;
        std::vector<std::string> TimestampNames;
        std::vector<std::string> OcclusionNames;
        std::vector<uint64_t> CachedTimestamps;
        std::vector<uint64_t> CachedOcclusions;
        std::vector<PipelineStatistics> CachedPipelineStats;
        bool TimestampCacheValid = false;
        bool OcclusionCacheValid = false;
        bool PipelineStatsCacheValid = false;
    };

    bool CreateQueryHeap(D3D12_QUERY_HEAP_TYPE type, uint32_t count,
                         Microsoft::WRL::ComPtr<ID3D12QueryHeap>& outHeap);
    bool CreateReadbackBuffer(uint64_t sizeBytes, Microsoft::WRL::ComPtr<ID3D12Resource>& outBuffer,
                              void*& outMapped);
    void ResolveSliceFromReadback(uint32_t frameSlot);

    ID3D12Device* m_Device = nullptr;
    ID3D12CommandQueue* m_DirectQueue = nullptr;
    Config m_Config{};
    DX12::QueryPoolSliceLayout m_Layout{};

    Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_TimestampHeap;
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_OcclusionHeap;
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_PipelineStatsHeap;

    Microsoft::WRL::ComPtr<ID3D12Resource> m_TimestampReadback;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_OcclusionReadback;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_PipelineStatsReadback;
    void* m_TimestampMapped = nullptr;
    void* m_OcclusionMapped = nullptr;
    void* m_PipelineStatsMapped = nullptr;

    uint64_t m_TimestampFrequencyHz = 0u;
    uint32_t m_CurrentFrame = 0u;
    std::vector<FrameSlice> m_Frames;
    mutable std::mutex m_Mutex;
    bool m_Valid = false;
};

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
