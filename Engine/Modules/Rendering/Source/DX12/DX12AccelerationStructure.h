#pragma once

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "Rendering/Core/AccelerationStructure.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Rendering
{

class DX12Device;

// DirectX 12 DXR 1.1 acceleration-structure backend implementing
// IAccelerationStructureBackend with shared BLAS pool, per-frame disjoint
// scratch arena, deferred fence-stamped destruction, optional two-phase
// compaction, and TLAS SRV descriptor writes for DescriptorType::AccelerationStructure.
class DX12AccelerationStructures final : public IAccelerationStructureBackend
{
  public:
    explicit DX12AccelerationStructures(DX12Device& device);
    ~DX12AccelerationStructures() override;

    DX12AccelerationStructures(const DX12AccelerationStructures&) = delete;
    DX12AccelerationStructures& operator=(const DX12AccelerationStructures&) = delete;

    bool Initialize();
    void Shutdown();

    AccelerationStructureHandle CreateBlas(const BlasTriangleGeometry& geometry) override;
    bool ReserveBlasScratch(AccelerationStructureHandle blas) override;
    void RecordPreBuildBarrier(CommandList& cmd) override;
    void RecordBlasBuild(CommandList& cmd,
                         AccelerationStructureHandle blas,
                         const BlasTriangleGeometry& geometry) override;
    void RecordBlasBuildBatch(CommandList& cmd, std::span<const BlasBuildRequest> builds) override;
    uint64_t GetBlasDeviceAddress(AccelerationStructureHandle blas) const override;
    void DestroyBlas(AccelerationStructureHandle blas) override;
    uint64_t ReleaseAllStructures() override;

    TlasSlotHandle AcquireTlasSlot(const char* debugName) override;
    void ReleaseTlasSlot(TlasSlotHandle slot) override;
    bool PrepareTlas(TlasSlotHandle slot, uint32_t instanceCount) override;
    void RecordTlasBuild(CommandList& cmd,
                         TlasSlotHandle slot,
                         BufferHandle instanceBuffer,
                         uint64_t instanceBufferOffset,
                         uint32_t instanceCount) override;
    bool IsTlasBuilt(TlasSlotHandle slot) const override;
    uint64_t GetTlasDeviceAddress(TlasSlotHandle slot) const override;

    void CollectGarbage() override;
    uint64_t GetTotalBlasMemoryBytes() const override;
    uint32_t GetLiveBlasCount() const override;

    void PreparePendingCompactions(std::vector<BlasCompactionOp>& outOps) override;
    void RecordBlasCompactions(CommandList& cmd, std::span<const BlasCompactionOp> ops) override;
    uint32_t GetCompactedBlasCount() const override;

    bool WriteTlasSrvDescriptor(TlasSlotHandle slot, D3D12_CPU_DESCRIPTOR_HANDLE dstHandle) const;

  private:
    struct BlasEntry
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
        Microsoft::WRL::ComPtr<ID3D12Resource> CompactedResource;
        Microsoft::WRL::ComPtr<ID3D12Resource> PostBuildInfoBuffer;
        Microsoft::WRL::ComPtr<ID3D12Resource> PostBuildReadbackBuffer;
        uint64_t SizeBytes = 0u;
        uint64_t ScratchSizeBytes = 0u;
        uint64_t UpdateScratchSizeBytes = 0u;
        uint64_t ReservedScratchOffset = 0u;
        uint64_t PostBuildInfoFrame = 0u;
        bool HasReservedScratch = false;
        bool Built = false;
        bool AllowUpdate = false;
        bool AllowCompaction = false;
        bool CompactionInfoPending = false;
        bool CompactionScheduled = false;
        bool Compacted = false;
        bool Alive = false;
    };

    struct TlasEntry
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
        Microsoft::WRL::ComPtr<ID3D12Resource> Scratch;
        uint32_t Capacity = 0u;
        uint64_t ResultBytes = 0u;
        uint64_t ScratchBytes = 0u;
        bool Built = false;
        bool Alive = false;
        std::string DebugName;
    };

    struct RetiredResource
    {
        uint64_t RetireFrame = 0u;
        uint64_t SizeBytes = 0u;
        Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
    };

    bool EnsureScratchCapacity(uint64_t requiredBytes);
    D3D12_RAYTRACING_GEOMETRY_DESC MakeGeometryDesc(const BlasTriangleGeometry& geometry) const noexcept;

    DX12Device& m_Device;
    Microsoft::WRL::ComPtr<ID3D12Device5> m_Device5;

    mutable std::mutex m_Mutex;
    std::vector<BlasEntry> m_BlasEntries;
    std::vector<TlasEntry> m_TlasSlots;
    std::vector<RetiredResource> m_Retired;

    Microsoft::WRL::ComPtr<ID3D12Resource> m_BlasScratchBuffer;
    uint64_t m_BlasScratchCapacity = 0u;
    uint64_t m_BlasScratchCursor = 0u;

    uint64_t m_CurrentFrame = 0u;
    uint64_t m_TotalBlasBytes = 0u;
    uint32_t m_LiveBlasCount = 0u;
    uint32_t m_CompactedBlasCount = 0u;
};

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
