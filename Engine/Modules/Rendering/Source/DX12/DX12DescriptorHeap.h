#pragma once

// Thread-safe CPU-side descriptor heap index and handle allocator for DirectX 12.
// Partitioned into an optional persistent free-list region and a per-frame linear
// transient ring so RTV, DSV, CBV/SRV/UAV (CPU staging + shader-visible), and
// Sampler heaps share one tested, Win32-header-free implementation.

#include <cstdint>
#include <mutex>
#include <vector>

namespace GameEngine::Rendering::DX12
{

enum class DescriptorHeapKind : uint8_t
{
    Rtv = 0,
    Dsv = 1,
    CbvSrvUav = 2,
    Sampler = 3,
};

struct DescriptorAllocation
{
    DescriptorHeapKind Kind = DescriptorHeapKind::CbvSrvUav;
    uint32_t Index = 0;
    uint32_t Count = 0;
    uint64_t CpuHandle = 0;
    uint64_t GpuHandle = 0;
    bool ShaderVisible = false;
    bool IsTransient = false;
    uint32_t FrameSlot = 0;

    bool IsValid() const noexcept { return Count > 0u; }
};

struct DescriptorHeapConfig
{
    DescriptorHeapKind Kind = DescriptorHeapKind::CbvSrvUav;
    uint32_t PersistentCapacity = 0;
    uint32_t TransientPerFrameCapacity = 0;
    uint32_t FramesInFlight = 3;
    uint32_t DescriptorSizeBytes = 32;
    uint64_t CpuBaseHandle = 0;
    uint64_t GpuBaseHandle = 0;
    bool ShaderVisible = false;
};

struct DescriptorHeapStats
{
    uint32_t TotalCapacity = 0;
    uint32_t PersistentCapacity = 0;
    uint32_t PersistentLiveCount = 0;
    uint32_t PersistentPeakCount = 0;
    uint32_t PersistentFreeSlots = 0;
    uint32_t TransientCapacity = 0;
    uint32_t TransientAllocatedInActiveFrame = 0;
    uint32_t TransientTotalAllocated = 0;
    uint32_t TransientWrapCount = 0;
    uint32_t FailedAllocations = 0;
};

class DescriptorHeapAllocator
{
  public:
    DescriptorHeapAllocator() = default;

    bool Initialize(const DescriptorHeapConfig& config);
    void Shutdown();

    bool IsInitialized() const noexcept;
    DescriptorHeapKind GetKind() const noexcept { return m_Config.Kind; }
    uint32_t GetDescriptorSizeBytes() const noexcept { return m_Config.DescriptorSizeBytes; }
    bool IsShaderVisible() const noexcept { return m_Config.ShaderVisible; }

    // Allocates a contiguous persistent block using a first-fit free list with coalescing.
    bool AllocatePersistent(uint32_t count, DescriptorAllocation& outAlloc, uint32_t alignment = 1u);
    void FreePersistent(const DescriptorAllocation& alloc);

    // Advances the active transient ring slot and resets that slot's linear cursor.
    void BeginFrame(uint32_t frameSlot);
    void ResetTransientFrame(uint32_t frameSlot);

    // Linearly allocates from the active frame's transient slice with optional alignment.
    bool AllocateTransient(uint32_t count, DescriptorAllocation& outAlloc, uint32_t alignment = 1u);

    uint64_t ComputeCpuHandle(uint32_t index) const noexcept;
    uint64_t ComputeGpuHandle(uint32_t index) const noexcept;

    DescriptorHeapStats GetStats() const;
    bool HasLeaks() const;

  private:
    struct FreeBlock
    {
        uint32_t Start = 0;
        uint32_t Count = 0;
    };

    DescriptorAllocation MakeAllocation(uint32_t index, uint32_t count, bool isTransient,
                                        uint32_t frameSlot) const noexcept;
    void CoalesceFreeListLocked();

    mutable std::mutex m_Mutex;
    DescriptorHeapConfig m_Config{};
    bool m_Initialized = false;

    uint32_t m_TotalCapacity = 0;
    uint32_t m_TransientBaseIndex = 0;
    uint32_t m_ActiveFrameSlot = 0;

    std::vector<FreeBlock> m_FreeBlocks;
    uint32_t m_PersistentLiveCount = 0;
    uint32_t m_PersistentPeakCount = 0;

    std::vector<uint32_t> m_TransientCursors;
    uint32_t m_TransientWrapCount = 0;
    uint32_t m_FailedAllocations = 0;
};

struct BindlessPoolStats
{
    uint32_t Capacity = 0u;
    uint32_t LiveCount = 0u;
    uint32_t PendingRetireCount = 0u;
    uint32_t FreeCount = 0u;
    uint32_t HighWaterMark = 0u;
};

// Thread-safe generational bindless slot pool with fence-based deferred reclamation.
// Ensures recycled descriptor indices advance their generation counter so stale handles
// never alias newly registered textures or buffers while earlier frames are in flight.
class BindlessSlotPool
{
  public:
    BindlessSlotPool() = default;

    bool Initialize(uint32_t capacity);
    void Shutdown();

    bool Allocate(uint32_t& outSlot, uint32_t& outGeneration);
    bool IsLive(uint32_t slot, uint32_t generation) const;
    bool Retire(uint32_t slot, uint32_t generation, uint64_t fenceValue);
    uint32_t ReclaimCompleted(uint64_t completedFenceValue);

    BindlessPoolStats GetStats() const;

  private:
    struct RetiredEntry
    {
        uint32_t Slot = 0u;
        uint64_t FenceValue = 0u;
    };

    mutable std::mutex m_Mutex;
    uint32_t m_Capacity = 0u;
    uint32_t m_NextFreshSlot = 0u;
    uint32_t m_LiveCount = 0u;
    uint32_t m_HighWaterMark = 0u;
    std::vector<uint32_t> m_Generations;
    std::vector<uint8_t> m_LiveFlags;
    std::vector<uint32_t> m_FreeList;
    std::vector<RetiredEntry> m_PendingRetire;
};

} // namespace GameEngine::Rendering::DX12
