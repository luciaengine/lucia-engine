#include "Rendering/Core/MeshResidencySpill.h"

#include "Platform/Environment.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace GameEngine::Rendering
{
namespace
{

uint64_t CurrentProcessId() noexcept
{
#if defined(_WIN32)
    return static_cast<uint64_t>(_getpid());
#else
    return static_cast<uint64_t>(getpid());
#endif
}

// Lossless byte-stream PackBits-style RLE codec (zero external dependencies).
std::vector<uint8_t> CompressRle(std::span<const uint8_t> input)
{
    std::vector<uint8_t> out;
    out.reserve(input.size() / 2u + 16u);
    std::size_t i = 0u;
    while (i < input.size())
    {
        // Measure identical run length (up to 128 bytes).
        std::size_t run = 1u;
        while (i + run < input.size() && run < 128u && input[i + run] == input[i])
        {
            ++run;
        }
        if (run >= 3u)
        {
            out.push_back(static_cast<uint8_t>(0x80u | (run - 1u)));
            out.push_back(input[i]);
            i += run;
            continue;
        }
        // Literal segment until next run of >= 3 identical bytes or 128 bytes.
        const std::size_t litStart = i;
        std::size_t litLen = 0u;
        while (i < input.size() && litLen < 128u)
        {
            if (i + 2u < input.size() && input[i] == input[i + 1u] && input[i] == input[i + 2u])
            {
                break;
            }
            ++i;
            ++litLen;
        }
        out.push_back(static_cast<uint8_t>(litLen - 1u));
        out.insert(out.end(), input.begin() + static_cast<std::ptrdiff_t>(litStart),
                   input.begin() + static_cast<std::ptrdiff_t>(litStart + litLen));
    }
    return out;
}

bool DecompressRle(std::span<const uint8_t> input, std::size_t expectedSize, std::vector<uint8_t>& out)
{
    out.clear();
    out.reserve(expectedSize);
    std::size_t i = 0u;
    while (i < input.size())
    {
        const uint8_t header = input[i++];
        const std::size_t count = static_cast<std::size_t>(header & 0x7Fu) + 1u;
        if ((header & 0x80u) != 0u)
        {
            if (i >= input.size() || out.size() + count > expectedSize)
                return false;
            const uint8_t value = input[i++];
            out.insert(out.end(), count, value);
        }
        else
        {
            if (i + count > input.size() || out.size() + count > expectedSize)
                return false;
            out.insert(out.end(), input.begin() + static_cast<std::ptrdiff_t>(i),
                       input.begin() + static_cast<std::ptrdiff_t>(i + count));
            i += count;
        }
    }
    return out.size() == expectedSize;
}

float DistanceToCamera(const std::array<float, 3>& p, float cx, float cy, float cz) noexcept
{
    const float dx = p[0] - cx;
    const float dy = p[1] - cy;
    const float dz = p[2] - cz;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

// ---------------------------------------------------------------------------
// TempSpillStore
// ---------------------------------------------------------------------------

TempSpillStore::TempSpillStore(bool forceMemoryOnly)
{
    m_AllowDisk = !forceMemoryOnly && Platform::EnvironmentSwitchEnabled("GE_SPILL", true);
}

TempSpillStore::~TempSpillStore()
{
    Shutdown();
}

bool TempSpillStore::EnsureDiskFileLocked()
{
    if (m_FileHandle != nullptr)
        return true;
    if (!m_AllowDisk)
        return false;

    static std::atomic<uint64_t> gFileSeq{1u};
    const uint64_t seq = gFileSeq.fetch_add(1u, std::memory_order_relaxed);
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::temp_directory_path(ec);
    if (ec)
    {
        m_AllowDisk = false;
        return false;
    }

    m_TempFilePath = dir / ("lucia_spill_" + std::to_string(CurrentProcessId()) + "_" + std::to_string(seq) + ".tmp");
    FILE* fp = std::fopen(m_TempFilePath.string().c_str(), "w+b");
    if (fp == nullptr)
    {
        m_TempFilePath.clear();
        m_AllowDisk = false;
        return false;
    }
    m_FileHandle = fp;
    m_WriteCursor = 0u;
    return true;
}

SpillHandle TempSpillStore::Spill(std::span<const uint8_t> rawBytes)
{
    const uint64_t checksum = Hashing::Fnv1a64(rawBytes.data(), rawBytes.size());
    std::vector<uint8_t> compressed = CompressRle(rawBytes);

    std::lock_guard<std::mutex> lock(m_Mutex);
    const uint64_t id = m_NextId++;
    Record rec{};
    rec.OriginalBytes = rawBytes.size();
    rec.StoredBytes = compressed.size();
    rec.Checksum = checksum;

    if (!compressed.empty() && EnsureDiskFileLocked())
    {
        FILE* fp = static_cast<FILE*>(m_FileHandle);
        if (std::fseek(fp, 0, SEEK_END) == 0)
        {
            const uint64_t offset = m_WriteCursor;
            const std::size_t written = std::fwrite(compressed.data(), 1u, compressed.size(), fp);
            if (written == compressed.size() && std::fflush(fp) == 0)
            {
                rec.FileOffset = offset;
                rec.OnDisk = true;
                m_WriteCursor += compressed.size();
            }
        }
    }

    if (!rec.OnDisk)
    {
        rec.MemoryBlob = std::move(compressed);
    }

    m_TotalLogicalBytes += rec.OriginalBytes;
    m_TotalStoredBytes += rec.StoredBytes;
    m_Records.emplace(id, std::move(rec));
    return SpillHandle{id, rawBytes.size(), m_Records[id].StoredBytes};
}

bool TempSpillStore::Restore(SpillHandle handle, std::vector<uint8_t>& outRawBytes) const
{
    outRawBytes.clear();
    if (!handle.IsValid())
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Records.find(handle.Id);
    if (it == m_Records.end())
        return false;
    const Record& rec = it->second;

    std::vector<uint8_t> compressed;
    if (rec.OnDisk)
    {
        if (m_FileHandle == nullptr)
            return false;
        FILE* fp = static_cast<FILE*>(m_FileHandle);
        compressed.resize(rec.StoredBytes);
        if (std::fseek(fp, static_cast<long>(rec.FileOffset), SEEK_SET) != 0)
            return false;
        if (std::fread(compressed.data(), 1u, rec.StoredBytes, fp) != rec.StoredBytes)
            return false;
    }
    else
    {
        compressed = rec.MemoryBlob;
    }

    if (!DecompressRle(compressed, rec.OriginalBytes, outRawBytes))
    {
        outRawBytes.clear();
        return false;
    }
    const uint64_t actualChecksum = Hashing::Fnv1a64(outRawBytes.data(), outRawBytes.size());
    if (actualChecksum != rec.Checksum)
    {
        outRawBytes.clear();
        return false;
    }
    return true;
}

void TempSpillStore::Release(SpillHandle handle)
{
    if (!handle.IsValid())
        return;

    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Records.find(handle.Id);
    if (it == m_Records.end())
        return;
    m_TotalLogicalBytes -= it->second.OriginalBytes;
    m_TotalStoredBytes -= it->second.StoredBytes;
    m_Records.erase(it);
}

void TempSpillStore::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_FileHandle != nullptr)
    {
        std::fclose(static_cast<FILE*>(m_FileHandle));
        m_FileHandle = nullptr;
    }
    if (!m_TempFilePath.empty())
    {
        std::error_code ec;
        std::filesystem::remove(m_TempFilePath, ec);
        m_TempFilePath.clear();
    }
    m_Records.clear();
    m_TotalLogicalBytes = 0u;
    m_TotalStoredBytes = 0u;
    m_WriteCursor = 0u;
}

std::size_t TempSpillStore::SpilledRecordCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Records.size();
}

std::size_t TempSpillStore::LogicalBytes() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_TotalLogicalBytes;
}

std::size_t TempSpillStore::StoredBytes() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_TotalStoredBytes;
}

bool TempSpillStore::UsingDiskFile() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_FileHandle != nullptr;
}

std::filesystem::path TempSpillStore::BackingFilePath() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_TempFilePath;
}

void TempSpillStore::CorruptRecordChecksumForTesting(SpillHandle handle)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_Records.find(handle.Id);
    if (it != m_Records.end())
    {
        it->second.Checksum ^= 0xFFu;
    }
}

// ---------------------------------------------------------------------------
// SurfaceRowTable
// ---------------------------------------------------------------------------

SurfaceRowLease::SurfaceRowLease(SurfaceRowTable* owner, uint32_t rowIndex) noexcept
    : m_Owner(owner), m_RowIndex(rowIndex)
{
}

SurfaceRowLease::~SurfaceRowLease()
{
    Reset();
}

SurfaceRowLease::SurfaceRowLease(SurfaceRowLease&& other) noexcept
    : m_Owner(other.m_Owner), m_RowIndex(other.m_RowIndex)
{
    other.m_Owner = nullptr;
    other.m_RowIndex = 0u;
}

SurfaceRowLease& SurfaceRowLease::operator=(SurfaceRowLease&& other) noexcept
{
    if (this != &other)
    {
        Reset();
        m_Owner = other.m_Owner;
        m_RowIndex = other.m_RowIndex;
        other.m_Owner = nullptr;
        other.m_RowIndex = 0u;
    }
    return *this;
}

void SurfaceRowLease::Reset() noexcept
{
    if (m_Owner != nullptr)
    {
        m_Owner->ReleaseRow(m_RowIndex);
        m_Owner = nullptr;
        m_RowIndex = 0u;
    }
}

std::size_t SurfaceRowTable::DescHash::operator()(const SurfaceRowDesc& d) const noexcept
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, d.BaseColorRgba);
    h = Hashing::Fnv1a64Value(h, d.RoughnessByte);
    h = Hashing::Fnv1a64Value(h, d.MetallicByte);
    h = Hashing::Fnv1a64Value(h, d.MaterialSlot);
    h = Hashing::Fnv1a64Value(h, d.WearByte);
    h = Hashing::Fnv1a64Value(h, d.Flags);
    return static_cast<std::size_t>(h);
}

SurfaceRowLease SurfaceRowTable::Acquire(const SurfaceRowDesc& desc)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const auto it = m_ByDesc.find(desc);
    if (it != m_ByDesc.end())
    {
        ++m_Slots[it->second].RefCount;
        return SurfaceRowLease(this, it->second);
    }

    uint32_t rowIndex = 0u;
    if (!m_FreeList.empty())
    {
        rowIndex = m_FreeList.back();
        m_FreeList.pop_back();
    }
    else
    {
        rowIndex = static_cast<uint32_t>(m_Slots.size());
        m_Slots.emplace_back();
    }

    Slot& slot = m_Slots[rowIndex];
    slot.Desc = desc;
    slot.RefCount = 1u;
    slot.Active = true;
    m_ByDesc.emplace(desc, rowIndex);
    m_DirtyRows.push_back(rowIndex);
    ++m_ActiveCount;
    return SurfaceRowLease(this, rowIndex);
}

void SurfaceRowTable::ReleaseRow(uint32_t rowIndex) noexcept
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (rowIndex >= m_Slots.size())
        return;
    Slot& slot = m_Slots[rowIndex];
    if (!slot.Active || slot.RefCount == 0u)
        return;
    --slot.RefCount;
    if (slot.RefCount == 0u)
    {
        m_ByDesc.erase(slot.Desc);
        slot.Active = false;
        m_FreeList.push_back(rowIndex);
        --m_ActiveCount;
    }
}

std::vector<uint32_t> SurfaceRowTable::ConsumeDirtyRows()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::vector<uint32_t> out;
    out.swap(m_DirtyRows);
    return out;
}

uint32_t SurfaceRowTable::ActiveRowCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_ActiveCount;
}

uint32_t SurfaceRowTable::Capacity() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return static_cast<uint32_t>(m_Slots.size());
}

const SurfaceRowDesc& SurfaceRowTable::GetRow(uint32_t rowIndex) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Slots.at(rowIndex).Desc;
}

// ---------------------------------------------------------------------------
// LodResidencyController
// ---------------------------------------------------------------------------

LodResidencyController::LodResidencyController(const LodResidencyConfig& config)
    : m_Config(config)
{
    m_Config.BringBackMultiplier = std::max(1.0f, m_Config.BringBackMultiplier);
    m_Config.ParkMultiplier = std::max(m_Config.BringBackMultiplier, m_Config.ParkMultiplier);
}

void LodResidencyController::RegisterSet(LodResidencySet set)
{
    m_Sets.insert_or_assign(set.SetId, std::move(set));
}

void LodResidencyController::RemoveSet(uint64_t setId, TempSpillStore& spill)
{
    const auto it = m_Sets.find(setId);
    if (it == m_Sets.end())
        return;
    for (LodLevelEntry& level : it->second.Levels)
    {
        if (level.Spill.IsValid())
        {
            spill.Release(level.Spill);
            level.Spill = {};
        }
    }
    m_Sets.erase(it);
}

const LodResidencySet* LodResidencyController::FindSet(uint64_t setId) const
{
    const auto it = m_Sets.find(setId);
    return it != m_Sets.end() ? &it->second : nullptr;
}

LodResidencyStep LodResidencyController::Update(
    float cameraX,
    float cameraY,
    float cameraZ,
    uint32_t maxRestoresPerFrame,
    TempSpillStore& spill,
    const EvictCallback& onEvict,
    const RestoreCallback& onRestore)
{
    LodResidencyStep step{};

    struct RestoreCandidate
    {
        uint64_t SetId = 0u;
        uint32_t LevelIndex = 0u;
        float Distance = 0.0f;
    };
    std::vector<RestoreCandidate> restoreQueue;

    for (auto& [setId, set] : m_Sets)
    {
        if (set.Levels.size() <= 1u)
            continue;

        const float dist = DistanceToCamera(set.WorldPosition, cameraX, cameraY, cameraZ);
        const std::size_t coarsestIndex = set.Levels.size() - 1u;

        for (std::size_t lvl = 0u; lvl < coarsestIndex; ++lvl)
        {
            LodLevelEntry& entry = set.Levels[lvl];
            const float parkDist = entry.DisplayMaxDistance * m_Config.ParkMultiplier;
            const float bringBackDist = entry.DisplayMaxDistance * m_Config.BringBackMultiplier;

            if (entry.Resident && dist > parkDist)
            {
                if (onEvict)
                {
                    const std::vector<uint8_t> payload = onEvict(setId, static_cast<uint32_t>(lvl));
                    entry.Spill = spill.Spill(payload);
                }
                entry.Resident = false;
                ++step.EvictedLevels;
                step.FreedGpuBytes += entry.GpuBytes;
            }
            else if (!entry.Resident && dist <= bringBackDist)
            {
                restoreQueue.push_back(RestoreCandidate{setId, static_cast<uint32_t>(lvl), dist});
            }
        }
    }

    std::sort(restoreQueue.begin(), restoreQueue.end(),
              [](const RestoreCandidate& a, const RestoreCandidate& b) { return a.Distance < b.Distance; });

    for (const RestoreCandidate& cand : restoreQueue)
    {
        if (step.RestoredLevels >= maxRestoresPerFrame)
            break;
        LodResidencySet& set = m_Sets.at(cand.SetId);
        LodLevelEntry& entry = set.Levels[cand.LevelIndex];
        std::vector<uint8_t> restored;
        if (entry.Spill.IsValid())
        {
            if (spill.Restore(entry.Spill, restored) && onRestore)
            {
                onRestore(cand.SetId, cand.LevelIndex, restored);
            }
            spill.Release(entry.Spill);
            entry.Spill = {};
        }
        entry.Resident = true;
        ++step.RestoredLevels;
        step.RestoredGpuBytes += entry.GpuBytes;
    }

    return step;
}

uint32_t LodResidencyController::FillMissingCoarsest(TempSpillStore& spill, const RestoreCallback& onRestore)
{
    uint32_t restoredCount = 0u;
    for (auto& [setId, set] : m_Sets)
    {
        if (set.Levels.empty())
            continue;
        const uint32_t coarsestIndex = static_cast<uint32_t>(set.Levels.size() - 1u);
        LodLevelEntry& entry = set.Levels[coarsestIndex];
        if (!entry.Resident)
        {
            std::vector<uint8_t> restored;
            if (entry.Spill.IsValid())
            {
                if (spill.Restore(entry.Spill, restored) && onRestore)
                {
                    onRestore(setId, coarsestIndex, restored);
                }
                spill.Release(entry.Spill);
                entry.Spill = {};
            }
            entry.Resident = true;
            ++restoredCount;
        }
    }
    return restoredCount;
}

std::size_t LodResidencyController::ResidentGpuBytes() const
{
    std::size_t total = 0u;
    for (const auto& [setId, set] : m_Sets)
    {
        (void)setId;
        for (const LodLevelEntry& entry : set.Levels)
        {
            if (entry.Resident)
                total += entry.GpuBytes;
        }
    }
    return total;
}

} // namespace GameEngine::Rendering
