#pragma once

#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

namespace GameEngine::Rendering
{

// ---------------------------------------------------------------------------
// 1. Compressed temporary-file spill store
// ---------------------------------------------------------------------------

struct SpillHandle
{
    uint64_t Id = 0u;
    std::size_t OriginalBytes = 0u;
    std::size_t StoredBytes = 0u;

    bool IsValid() const noexcept { return Id != 0u; }
    bool operator==(const SpillHandle& other) const = default;
};

/// Stores cold CPU mesh/texture payloads compressed (lossless byte-plane RLE)
/// in an auto-deleted temporary file, falling back to compressed RAM blobs when
/// GE_SPILL=0 or disk I/O is unavailable. Every restore verifies an FNV-1a64 checksum.
class TempSpillStore
{
public:
    explicit TempSpillStore(bool forceMemoryOnly = false);
    ~TempSpillStore();

    TempSpillStore(const TempSpillStore&) = delete;
    TempSpillStore& operator=(const TempSpillStore&) = delete;

    SpillHandle Spill(std::span<const uint8_t> rawBytes);
    bool Restore(SpillHandle handle, std::vector<uint8_t>& outRawBytes) const;
    void Release(SpillHandle handle);

    /// Closes and deletes the backing temporary file (releasing all stored records).
    void Shutdown();

    std::size_t SpilledRecordCount() const;
    std::size_t LogicalBytes() const;
    std::size_t StoredBytes() const;
    bool UsingDiskFile() const;
    std::filesystem::path BackingFilePath() const;

    /// Inject corruption into a record's checksum for regression testing.
    void CorruptRecordChecksumForTesting(SpillHandle handle);

private:
    struct Record
    {
        std::size_t OriginalBytes = 0u;
        std::size_t StoredBytes = 0u;
        uint64_t Checksum = 0u;
        uint64_t FileOffset = 0u;
        bool OnDisk = false;
        std::vector<uint8_t> MemoryBlob;
    };

    bool EnsureDiskFileLocked();

    mutable std::mutex m_Mutex;
    bool m_AllowDisk = true;
    std::filesystem::path m_TempFilePath;
    void* m_FileHandle = nullptr; // FILE* stored opaquely to keep header minimal
    uint64_t m_WriteCursor = 0u;
    uint64_t m_NextId = 1u;
    std::unordered_map<uint64_t, Record> m_Records;
    std::size_t m_TotalLogicalBytes = 0u;
    std::size_t m_TotalStoredBytes = 0u;
};

// ---------------------------------------------------------------------------
// 2. Deduplicated ref-counted vertex surface-row table
// ---------------------------------------------------------------------------

struct SurfaceRowDesc
{
    uint32_t BaseColorRgba = 0xFFFFFFFFu;
    uint8_t RoughnessByte = 128u;
    uint8_t MetallicByte = 0u;
    uint16_t MaterialSlot = 0u;
    uint8_t WearByte = 0u;
    uint8_t Flags = 0u;
    uint16_t Reserved = 0u;

    bool operator==(const SurfaceRowDesc& other) const = default;
};

class SurfaceRowTable;

/// Move-only RAII lease keeping a deduplicated SurfaceRowTable slot alive.
class SurfaceRowLease
{
public:
    SurfaceRowLease() = default;
    SurfaceRowLease(SurfaceRowTable* owner, uint32_t rowIndex) noexcept;
    ~SurfaceRowLease();

    SurfaceRowLease(const SurfaceRowLease&) = delete;
    SurfaceRowLease& operator=(const SurfaceRowLease&) = delete;
    SurfaceRowLease(SurfaceRowLease&& other) noexcept;
    SurfaceRowLease& operator=(SurfaceRowLease&& other) noexcept;

    bool IsValid() const noexcept { return m_Owner != nullptr; }
    uint32_t RowIndex() const noexcept { return m_RowIndex; }
    void Reset() noexcept;

private:
    SurfaceRowTable* m_Owner = nullptr;
    uint32_t m_RowIndex = 0u;
};

/// Deduplicates distinct per-vertex surface descriptors into compact table rows
/// so vertices store a 32-bit row index instead of repeating full material payloads.
class SurfaceRowTable
{
public:
    SurfaceRowLease Acquire(const SurfaceRowDesc& desc);
    std::vector<uint32_t> ConsumeDirtyRows();

    uint32_t ActiveRowCount() const;
    uint32_t Capacity() const;
    const SurfaceRowDesc& GetRow(uint32_t rowIndex) const;

private:
    friend class SurfaceRowLease;
    void ReleaseRow(uint32_t rowIndex) noexcept;

    struct DescHash
    {
        std::size_t operator()(const SurfaceRowDesc& d) const noexcept;
    };

    struct Slot
    {
        SurfaceRowDesc Desc{};
        uint32_t RefCount = 0u;
        bool Active = false;
    };

    mutable std::mutex m_Mutex;
    std::vector<Slot> m_Slots;
    std::vector<uint32_t> m_FreeList;
    std::unordered_map<SurfaceRowDesc, uint32_t, DescHash> m_ByDesc;
    std::vector<uint32_t> m_DirtyRows;
    uint32_t m_ActiveCount = 0u;
};

// ---------------------------------------------------------------------------
// 3. Distance-hysteresis LOD VRAM residency controller
// ---------------------------------------------------------------------------

struct LodLevelEntry
{
    float DisplayMaxDistance = 0.0f;
    std::size_t GpuBytes = 0u;
    bool Resident = true;
    SpillHandle Spill{};
};

struct LodResidencySet
{
    uint64_t SetId = 0u;
    std::array<float, 3> WorldPosition{};
    /// Levels ordered finest (index 0) to coarsest (back). The coarsest level is never evicted.
    std::vector<LodLevelEntry> Levels;
};

struct LodResidencyConfig
{
    float ParkMultiplier = 1.35f;
    float BringBackMultiplier = 1.15f;
};

struct LodResidencyStep
{
    uint32_t EvictedLevels = 0u;
    uint32_t RestoredLevels = 0u;
    std::size_t FreedGpuBytes = 0u;
    std::size_t RestoredGpuBytes = 0u;
};

/// Evicts distant fine LOD levels from VRAM (spilling payloads into TempSpillStore)
/// and restores them lazily with hysteresis and per-frame budget throttling.
class LodResidencyController
{
public:
    using EvictCallback = std::function<std::vector<uint8_t>(uint64_t setId, uint32_t levelIndex)>;
    using RestoreCallback = std::function<void(uint64_t setId, uint32_t levelIndex, std::span<const uint8_t> bytes)>;

    LodResidencyConfig Config() const noexcept { return m_Config; }
    explicit LodResidencyController(const LodResidencyConfig& config = {});

    void RegisterSet(LodResidencySet set);
    void RemoveSet(uint64_t setId, TempSpillStore& spill);
    const LodResidencySet* FindSet(uint64_t setId) const;

    LodResidencyStep Update(
        float cameraX,
        float cameraY,
        float cameraZ,
        uint32_t maxRestoresPerFrame,
        TempSpillStore& spill,
        const EvictCallback& onEvict,
        const RestoreCallback& onRestore);

    /// Immediately restores any evicted coarsest fallback levels so nothing draws blank.
    uint32_t FillMissingCoarsest(TempSpillStore& spill, const RestoreCallback& onRestore);

    std::size_t ResidentGpuBytes() const;

private:
    LodResidencyConfig m_Config{};
    std::unordered_map<uint64_t, LodResidencySet> m_Sets;
};

} // namespace GameEngine::Rendering
