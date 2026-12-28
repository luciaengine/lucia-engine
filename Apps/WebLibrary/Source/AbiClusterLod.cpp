// ClusterLOD page streaming for a page's meshes: ge_cluster_lod_register, ge_cluster_lod_push_page,
// ge_cluster_lod_evict_page, ge_cluster_lod_set_queued, ge_cluster_lod_release and
// ge_cluster_lod_get_stats (Apps/WebLibrary/ts/src/abi.ts).
//
// Reuses PageStreaming::ResidentSlotPool for generational slot residency tracking, Types/FlatMap
// for handle lookup, and Types/Fnv1a for page payload verification, adding byte-budget accounting
// and LRU eviction on top of the slot pool.

#include "AbiClusterLod.h"

#include "AbiErrors.h"
#include "AbiLifecycle.h"

#include "PageStreaming/ResidentSlotPool.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define GE_CLUSTER_LOD_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define GE_CLUSTER_LOD_EXPORT
#endif

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

namespace GameEngine::WebLibrary
{

namespace
{

constexpr uint32_t kMaxClusterLodPages = 65536u;
constexpr uint32_t kMaxClusterLodBudgetBytes = 1024u * 1024u * 1024u;

/// ABI residency snapshot written by ge_cluster_lod_get_stats (32 bytes, 8 x uint32_t, exact layout
/// across wasm32 and 64-bit hosts).
struct PageClusterLodStats
{
    uint32_t ResidentPages = 0;
    uint32_t ResidentBytes = 0;
    uint32_t QueuedBytes = 0;
    uint32_t EvictedPages = 0;
    uint32_t DroppedPages = 0;
    uint32_t BudgetBytes = 0;
    uint32_t PageCount = 0;
    uint32_t AssetCount = 0;
};
static_assert(sizeof(PageClusterLodStats) == 32, "PageClusterLodStats is the ABI's 32-byte block");

struct ResidentPageEntry
{
    uint32_t PageIndex = 0;
    uint32_t ByteSize = 0;
    uint64_t ContentHash = 0;
    uint64_t LastAccess = 0;
    bool Occupied = false;
    std::vector<uint8_t> Payload;
};

struct ClusterLodAsset
{
    uint32_t PageCount = 0;
    uint32_t BudgetBytes = 0;
    uint64_t ResidentBytes = 0;
    uint64_t QueuedBytes = 0;
    uint64_t EvictedPages = 0;
    uint64_t DroppedPages = 0;
    uint64_t AccessCounter = 0;
    // Reuses Lucia's generational slot pool (framesInFlight = 0 because the CPU byte pool owns
    // payload lifetime synchronously with no in-flight GPU frame sampling the slot memory).
    PageStreaming::ResidentSlotPool<uint32_t> SlotPool;
    std::vector<ResidentPageEntry> Slots;
};

FlatMap<uint32_t, std::unique_ptr<ClusterLodAsset>> g_Assets;
uint32_t g_NextHandle = 1u;

uint32_t SaturatingU32(uint64_t value)
{
    return static_cast<uint32_t>(std::min<uint64_t>(value, std::numeric_limits<uint32_t>::max()));
}

ClusterLodAsset* FindAsset(uint32_t handle, std::string_view call)
{
    std::unique_ptr<ClusterLodAsset>* found = g_Assets.Find(handle);
    if (!found || !*found)
    {
        SetLastError("{}: {} is not a live ClusterLOD asset handle.", call, handle);
        return nullptr;
    }
    return found->get();
}

void ReleaseSlotEntry(ClusterLodAsset& asset, uint32_t slotIndex, uint32_t pageIndex, uint32_t generation)
{
    if (!asset.SlotPool.Release(pageIndex, generation))
        return;
    ResidentPageEntry& entry = asset.Slots[slotIndex];
    if (!entry.Occupied)
        return;
    asset.ResidentBytes = entry.ByteSize <= asset.ResidentBytes ? asset.ResidentBytes - entry.ByteSize : 0u;
    entry.Payload.clear();
    entry.Payload.shrink_to_fit();
    entry.ByteSize = 0;
    entry.ContentHash = 0;
    entry.LastAccess = 0;
    entry.PageIndex = 0;
    entry.Occupied = false;
    ++asset.EvictedPages;
}

bool EvictLeastRecentlyUsed(ClusterLodAsset& asset, uint32_t excludedPageIndex)
{
    uint32_t victimSlot = PageStreaming::kNoResidentSlot;
    uint64_t oldestAccess = std::numeric_limits<uint64_t>::max();
    for (uint32_t slot = 0; slot < asset.Slots.size(); ++slot)
    {
        const ResidentPageEntry& entry = asset.Slots[slot];
        if (!entry.Occupied || entry.PageIndex == excludedPageIndex)
            continue;
        if (entry.LastAccess < oldestAccess)
        {
            oldestAccess = entry.LastAccess;
            victimSlot = slot;
        }
    }
    if (victimSlot == PageStreaming::kNoResidentSlot)
        return false;
    const uint32_t victimPage = asset.Slots[victimSlot].PageIndex;
    const PageStreaming::ResidentSlotRef victimRef = asset.SlotPool.Find(victimPage);
    if (!victimRef.IsResident())
        return false;
    ReleaseSlotEntry(asset, victimSlot, victimPage, victimRef.Generation);
    return true;
}

} // namespace

void DropPageClusterLod()
{
    g_Assets.Clear();
}

} // namespace GameEngine::WebLibrary

using namespace GameEngine;
using namespace GameEngine::WebLibrary;

extern "C"
{

/// Registers a ClusterLOD streaming asset with `pageCount` addressable pages and a `byteBudget`
/// residency cap. Returns its handle (1 or greater), or 0 on failure.
GE_CLUSTER_LOD_EXPORT uint32_t ge_cluster_lod_register(uint32_t pageCount, uint32_t byteBudget)
{
    constexpr std::string_view kCall = "ge_cluster_lod_register";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return 0u;
    if (pageCount == 0u || pageCount > kMaxClusterLodPages)
    {
        SetLastError("{}: pageCount must be in 1..{} (got {}).", kCall, kMaxClusterLodPages, pageCount);
        return 0u;
    }
    if (byteBudget == 0u || byteBudget > kMaxClusterLodBudgetBytes)
    {
        SetLastError("{}: byteBudget must be in 1..{} bytes (got {}).", kCall, kMaxClusterLodBudgetBytes, byteBudget);
        return 0u;
    }
    auto asset = std::make_unique<ClusterLodAsset>();
    asset->PageCount = pageCount;
    asset->BudgetBytes = byteBudget;
    asset->SlotPool.Initialize(pageCount, 0u);
    asset->Slots.resize(pageCount);

    const uint32_t handle = g_NextHandle++;
    if (g_NextHandle == 0u)
        g_NextHandle = 1u;
    g_Assets.InsertOrAssign(handle, std::move(asset));
    return handle;
}

/// Feeds streamed page bytes into the asset's residency pool, validating bounds, byte budget and
/// optional FNV-1a 64 hash (expectedHashLo | (expectedHashHi << 32); pass 0, 0 to skip). Evicts
/// least-recently-used pages when needed to stay within the budget.
GE_CLUSTER_LOD_EXPORT int32_t ge_cluster_lod_push_page(uint32_t handle, uint32_t pageIndex, const uint8_t* bytes,
                                                       uint32_t byteCount, uint32_t expectedHashLo,
                                                       uint32_t expectedHashHi)
{
    constexpr std::string_view kCall = "ge_cluster_lod_push_page";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return kFailed;
    ClusterLodAsset* asset = FindAsset(handle, kCall);
    if (!asset)
        return kFailed;
    if (pageIndex >= asset->PageCount)
    {
        ++asset->DroppedPages;
        SetLastError("{}: pageIndex {} is out of range for asset {} (pageCount {}).", kCall, pageIndex, handle,
                     asset->PageCount);
        return kFailed;
    }
    if (!bytes || byteCount == 0u)
    {
        ++asset->DroppedPages;
        SetLastError("{}: page payload must be non-empty.", kCall);
        return kFailed;
    }
    if (byteCount > asset->BudgetBytes)
    {
        ++asset->DroppedPages;
        SetLastError("{}: page {} ({} bytes) exceeds asset {} budget ({} bytes).", kCall, pageIndex, byteCount,
                     handle, asset->BudgetBytes);
        return kFailed;
    }

    const uint64_t computedHash = Hashing::Fnv1a64(bytes, byteCount);
    const uint64_t expectedHash =
        static_cast<uint64_t>(expectedHashLo) | (static_cast<uint64_t>(expectedHashHi) << 32u);
    if (expectedHash != 0u && computedHash != expectedHash)
    {
        ++asset->DroppedPages;
        SetLastError("{}: page {} hash mismatch (expected 0x{:016x}, got 0x{:016x}).", kCall, pageIndex, expectedHash,
                     computedHash);
        return kFailed;
    }

    const PageStreaming::ResidentSlotRef existing = asset->SlotPool.Find(pageIndex);
    const uint64_t existingBytes = existing.IsResident() ? asset->Slots[existing.Slot].ByteSize : 0u;
    while ((existingBytes <= asset->ResidentBytes ? asset->ResidentBytes - existingBytes : 0u) + byteCount >
           asset->BudgetBytes)
    {
        if (!EvictLeastRecentlyUsed(*asset, pageIndex))
        {
            ++asset->DroppedPages;
            SetLastError("{}: could not free enough bytes in asset {} for page {}.", kCall, handle, pageIndex);
            return kFailed;
        }
    }

    const uint64_t accessTick = ++asset->AccessCounter;
    asset->SlotPool.BeginFrame(accessTick);
    const PageStreaming::ResidentSlotRef slotRef = asset->SlotPool.Acquire(pageIndex, 0.0f);
    if (!slotRef.IsResident())
    {
        ++asset->DroppedPages;
        SetLastError("{}: residency slot pool refused page {} in asset {}.", kCall, pageIndex, handle);
        return kFailed;
    }

    ResidentPageEntry& entry = asset->Slots[slotRef.Slot];
    const uint64_t previousBytes = entry.Occupied ? entry.ByteSize : 0u;
    entry.Payload.assign(bytes, bytes + byteCount);
    entry.PageIndex = pageIndex;
    entry.ByteSize = byteCount;
    entry.ContentHash = computedHash;
    entry.LastAccess = accessTick;
    entry.Occupied = true;
    asset->ResidentBytes = (previousBytes <= asset->ResidentBytes ? asset->ResidentBytes - previousBytes : 0u) +
                           byteCount;
    return kOk;
}

/// Marks `pageIndex` as most recently used in `handle` when resident.
GE_CLUSTER_LOD_EXPORT int32_t ge_cluster_lod_touch_page(uint32_t handle, uint32_t pageIndex)
{
    constexpr std::string_view kCall = "ge_cluster_lod_touch_page";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return kFailed;
    ClusterLodAsset* asset = FindAsset(handle, kCall);
    if (!asset)
        return kFailed;
    if (pageIndex >= asset->PageCount)
    {
        SetLastError("{}: pageIndex {} is out of range for asset {} (pageCount {}).", kCall, pageIndex, handle,
                     asset->PageCount);
        return kFailed;
    }
    const PageStreaming::ResidentSlotRef slotRef = asset->SlotPool.Find(pageIndex);
    if (slotRef.IsResident())
    {
        const uint64_t accessTick = ++asset->AccessCounter;
        asset->SlotPool.BeginFrame(accessTick);
        asset->SlotPool.Touch(pageIndex, 0.0f);
        asset->Slots[slotRef.Slot].LastAccess = accessTick;
    }
    return kOk;
}

/// Evicts `pageIndex` from `handle` if resident. Out-of-range pageIndex or unknown handle fails.
GE_CLUSTER_LOD_EXPORT int32_t ge_cluster_lod_evict_page(uint32_t handle, uint32_t pageIndex)
{
    constexpr std::string_view kCall = "ge_cluster_lod_evict_page";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return kFailed;
    ClusterLodAsset* asset = FindAsset(handle, kCall);
    if (!asset)
        return kFailed;
    if (pageIndex >= asset->PageCount)
    {
        SetLastError("{}: pageIndex {} is out of range for asset {} (pageCount {}).", kCall, pageIndex, handle,
                     asset->PageCount);
        return kFailed;
    }
    const PageStreaming::ResidentSlotRef slotRef = asset->SlotPool.Find(pageIndex);
    if (slotRef.IsResident())
        ReleaseSlotEntry(*asset, slotRef.Slot, pageIndex, slotRef.Generation);
    return kOk;
}

/// Records the number of bytes currently queued or in flight for `handle`.
GE_CLUSTER_LOD_EXPORT int32_t ge_cluster_lod_set_queued(uint32_t handle, uint32_t queuedBytes)
{
    constexpr std::string_view kCall = "ge_cluster_lod_set_queued";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return kFailed;
    ClusterLodAsset* asset = FindAsset(handle, kCall);
    if (!asset)
        return kFailed;
    asset->QueuedBytes = queuedBytes;
    return kOk;
}

/// Releases a ClusterLOD streaming asset and all of its resident pages.
GE_CLUSTER_LOD_EXPORT int32_t ge_cluster_lod_release(uint32_t handle)
{
    constexpr std::string_view kCall = "ge_cluster_lod_release";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return kFailed;
    if (!g_Assets.Erase(handle))
    {
        SetLastError("{}: {} is not a live ClusterLOD asset handle.", kCall, handle);
        return kFailed;
    }
    return kOk;
}

/// Writes residency stats for `handle` (or aggregated across all live assets when `handle` is 0)
/// into the 32-byte `outStats` block.
GE_CLUSTER_LOD_EXPORT int32_t ge_cluster_lod_get_stats(uint32_t handle, PageClusterLodStats* outStats)
{
    constexpr std::string_view kCall = "ge_cluster_lod_get_stats";
    const AbiCallScope scope(kCall);
    if (scope.Refused() || RefuseAfterShutdown(kCall))
        return kFailed;
    if (!outStats)
    {
        SetLastError("{} needs an output stats block.", kCall);
        return kFailed;
    }
    if (handle != 0u)
    {
        ClusterLodAsset* asset = FindAsset(handle, kCall);
        if (!asset)
            return kFailed;
        outStats->ResidentPages = asset->SlotPool.ResidentCount();
        outStats->ResidentBytes = SaturatingU32(asset->ResidentBytes);
        outStats->QueuedBytes = SaturatingU32(asset->QueuedBytes);
        outStats->EvictedPages = SaturatingU32(asset->EvictedPages);
        outStats->DroppedPages = SaturatingU32(asset->DroppedPages);
        outStats->BudgetBytes = asset->BudgetBytes;
        outStats->PageCount = asset->PageCount;
        outStats->AssetCount = 1u;
        return kOk;
    }

    uint64_t residentPages = 0u;
    uint64_t residentBytes = 0u;
    uint64_t queuedBytes = 0u;
    uint64_t evictedPages = 0u;
    uint64_t droppedPages = 0u;
    uint64_t budgetBytes = 0u;
    uint64_t pageCount = 0u;
    for (const auto& [assetHandle, asset] : g_Assets)
    {
        (void)assetHandle;
        if (!asset)
            continue;
        residentPages += asset->SlotPool.ResidentCount();
        residentBytes += asset->ResidentBytes;
        queuedBytes += asset->QueuedBytes;
        evictedPages += asset->EvictedPages;
        droppedPages += asset->DroppedPages;
        budgetBytes += asset->BudgetBytes;
        pageCount += asset->PageCount;
    }
    outStats->ResidentPages = SaturatingU32(residentPages);
    outStats->ResidentBytes = SaturatingU32(residentBytes);
    outStats->QueuedBytes = SaturatingU32(queuedBytes);
    outStats->EvictedPages = SaturatingU32(evictedPages);
    outStats->DroppedPages = SaturatingU32(droppedPages);
    outStats->BudgetBytes = SaturatingU32(budgetBytes);
    outStats->PageCount = SaturatingU32(pageCount);
    outStats->AssetCount = SaturatingU32(g_Assets.Size());
    return kOk;
}

} // extern "C"
