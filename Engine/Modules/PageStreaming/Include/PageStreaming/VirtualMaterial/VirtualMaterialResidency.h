// Virtual Material Texture residency, versioned page tables, budget planner & LRU pool per
// docs/development/virtual-material-textures.mdx and streaming design adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#pragma once

#include "PageStreaming/ResidentSlotPool.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "Types/FlatMap.h"

#include <optional>
#include <span>
#include <vector>

namespace GameEngine::PageStreaming
{

struct VirtualMaterialPoolBudget
{
    uint64 MaterialTextureBudgetBytes = 64ull * 1024ull * 1024ull;
    uint32 DeviceMaxArrayLayers = 2048u;
    uint32 ProfileLayerCap = 1024u;
    uint32 MinUsableLayers = 16u;
    uint32 FramesInFlight = 3u;
    uint32 MaxReadsPerFrame = 32u;
    uint32 MaxUploadsPerFrame = 16u;
    uint32 MaxTableUpdatesPerFrame = 32u;
    uint32 MaxPagesPerDrawRequest = 16u;
    VirtualMaterialEncoding Encoding = VirtualMaterialEncoding::Bc7Bc5;
    uint64 UploadStagingBytes = 4ull * 1024ull * 1024ull;
    uint64 AlignmentOverheadBytes = 256ull * 1024ull;
};

struct VirtualMaterialPoolPlan
{
    uint32 PhysicalLayers = 0;
    uint64 PoolBytes = 0;
    uint64 ReservedBytes = 0;
    bool UseConventionalFallback = true;
};

/// Computes usable physical layer count and memory reservation from device/profile caps and
/// material texture budget, accounting for pinned tail + page tables + staging + alignment.
VirtualMaterialPoolPlan PlanVirtualMaterialPool(const VirtualMaterialPoolBudget& budget,
                                                  uint64 pinnedTailAndTableBytes);

inline constexpr uint32 kVirtualMaterialDirectoryMagic = 0x564D5444u;

struct VirtualMaterialPackedBundleRange
{
    uint32 BundleId = 0;
    uint32 FirstWord = 0;
    uint32 WordCount = 0;
};

/// Versioned page-table snapshot ring supporting N frames in flight without reading modified
/// mappings from newer frames.
class VirtualMaterialPageTableRing
{
  public:
    explicit VirtualMaterialPageTableRing(uint32 framesInFlight = 3u);

    void Reset(uint32 framesInFlight);
    void ConfigureBundle(const VirtualMaterialBundleHeader& header);
    void RemoveBundle(uint32 bundleId);

    void SetMapping(uint32 bundleId, uint8 mipLevel, uint32 pageX, uint32 pageY,
                    uint32 physicalLayer, uint8 residentMip);
    void ClearMapping(uint32 bundleId, uint8 mipLevel, uint32 pageX, uint32 pageY);

    void PublishFrame(uint64 frameIndex);

    /// Looks up `(requestedMip, pageX, pageY)` in `versionFrame` (or latest if nullopt),
    /// climbing parent mips up to the bundle's pinned tail if not resident.
    VirtualMaterialResolvedPage Resolve(uint32 bundleId, uint8 requestedMip, uint32 pageX,
                                        uint32 pageY,
                                        std::optional<uint64> versionFrame = std::nullopt) const;

    /// Computes physical layer + clamped interior/gutter tile UV for normalized [u, v] in [0, 1].
    VirtualMaterialPhysicalSample ResolvePhysicalSample(
        uint32 bundleId, float32 u, float32 v, uint8 requestedMip,
        std::optional<uint64> versionFrame = std::nullopt) const;

    /// Resolves fine/coarse mip pair and collapses to one sample when both hit the same parent.
    VirtualMaterialTrilinearSample ResolveTrilinearPair(
        uint32 bundleId, float32 u, float32 v, float32 mipLod,
        std::optional<uint64> versionFrame = std::nullopt) const;

    /// Packs a bundle's mip metadata and page-table entries into a flat uint32 array matching
    /// `Engine/Modules/Rendering/Shaders/Includes/virtual_material_lookup.glsl`:
    ///   [0..3]: MipCount, TailStartMip, LogicalPageSize (128), GutterTexels (4)
    ///   [4 + m*4 .. +3]: Width, Height, PagesX, EntryBaseWord (for each mip m)
    ///   [EntryBaseWord ..]: PagesX * PagesY packed PackPageEntry(layer, mip) words (or kNoPage)
    bool PackBundleTableWords(uint32 bundleId, std::vector<uint32>& outWords,
                              std::optional<uint64> versionFrame = std::nullopt) const;

    /// Packs all configured bundles in the selected frame snapshot sequentially into `outWords`
    /// (ascending by bundle ID) and emits each bundle's word offset and length in `outBundles`.
    bool PackFrameTableWords(std::vector<uint32>& outWords,
                             std::vector<VirtualMaterialPackedBundleRange>& outBundles,
                             std::optional<uint64> versionFrame = std::nullopt) const;

    /// Packs all configured bundles with a leading V2 O(1) LUT + sorted binary-search directory
    /// (or V3 when `layerFadeWeights` is non-empty, appending a trailing per-layer fade table):
    ///   [0]: kVirtualMaterialDirectoryMagicV2 ('VMTE') or kVirtualMaterialDirectoryMagicV3 ('VMTF')
    ///   [1]: BundleCount
    ///   [2]: DebugMode
    ///   [3]: MipBiasBits
    ///   [4]: DirectLutSize (0..kVirtualMaterialDirectLutCap)
    ///   V3 only: [5]: FadeTableWordOffset, [6]: FadeLayerCount
    ///   [lutBase .. lutBase + DirectLutSize - 1]: BaseWord for bundleId == index (or kNoPage)
    ///   [lutBase + DirectLutSize .. + BundleCount * 2 - 1]: (BundleId, BaseWord) sorted ascending
    bool PackFrameTableWordsWithDirectory(std::vector<uint32>& outWords,
                                          std::vector<VirtualMaterialPackedBundleRange>& outBundles,
                                          std::optional<uint64> versionFrame = std::nullopt,
                                          uint32 debugMode = 0u,
                                          float32 mipBias = 0.0f,
                                          std::span<const uint8> layerFadeWeights = {}) const;

    uint64 LatestPublishedFrame() const { return m_LatestPublishedFrame; }
    uint64 TableVersion() const { return m_TableVersion; }
    uint64 TableByteSize() const;

  private:
    struct MipLayout
    {
        uint32 Width = 0;
        uint32 Height = 0;
        uint32 PagesX = 0;
        uint32 PagesY = 0;
        uint32 Offset = 0;
    };

    struct BundleTable
    {
        uint32 BundleId = 0;
        uint8 MipCount = 0;
        uint8 TailStartMip = 0;
        VirtualMaterialWrapMode WrapMode = VirtualMaterialWrapMode::Clamp;
        std::vector<MipLayout> Mips;
        std::vector<uint32> Entries;
    };

    struct FrameSnapshot
    {
        uint64 FrameIndex = 0;
        bool Valid = false;
        FlatMap<uint32, BundleTable> Bundles;
    };

    const FlatMap<uint32, BundleTable>* FindSnapshot(std::optional<uint64> versionFrame) const;
    static VirtualMaterialResolvedPage ResolveInBundle(const BundleTable& bundle,
                                                       uint8 requestedMip, uint32 pageX,
                                                       uint32 pageY);
    static uint32 AppendBundleTableWords(const BundleTable& bundle, std::vector<uint32>& inOutWords);
    bool PackFrameTableWordsInternal(bool includeDirectoryHeader, uint32 debugMode, float32 mipBias,
                                     std::span<const uint8> layerFadeWeights,
                                     std::vector<uint32>& outWords,
                                     std::vector<VirtualMaterialPackedBundleRange>& outBundles,
                                     std::optional<uint64> versionFrame) const;

    uint32 m_FramesInFlight = 3u;
    uint64 m_LatestPublishedFrame = 0u;
    uint64 m_TableVersion = 1u;
    FlatMap<uint32, BundleTable> m_Staging;
    std::vector<FrameSnapshot> m_Ring;
};

struct VirtualMaterialLoadRequest
{
    VirtualMaterialPageKey Key{};
    uint32 SlotGeneration = 0;
    uint32 PriorityRank = 0;
    float32 DistanceSq = 0.0f;
    uint32 PhysicalSlot = kNoPage;
};

/// Coordinates virtual material bundle admission, conventional-to-virtual dual allocation
/// tracking, deduplicated UV/feedback demand, coarser-ancestor-first read prioritization,
/// quarantine-safe eviction, and late-completion validation.
class VirtualMaterialResidencyManager
{
  public:
    explicit VirtualMaterialResidencyManager(const VirtualMaterialPoolBudget& budget = {});

    void OnDeviceRebuild(uint32 maxDeviceLayers = 0u);

    /// Admits a cooked bundle. Keeps `conventionalDuplicateBytes` charged until retired.
    /// Returns false if budget cannot accommodate tail + usable pool (caller uses conventional).
    bool AdmitBundle(const VirtualMaterialBundleHeader& header,
                     uint64 conventionalDuplicateBytes = 0u);

    void RetireConventionalAllocation(uint32 bundleId, uint64 retireAfterFrame);

    /// Bumps bundle revision, invalidating pending reads from the prior revision and releasing
    /// fine mappings cleanly through the slot quarantine.
    void ReloadBundle(uint32 bundleId, const VirtualMaterialBundleHeader& newHeader);

    /// Marks the bundle's coarse tail pinned & ready to fall back onto.
    bool MarkTailResident(uint32 bundleId, uint32 physicalLayerForTail);

    void SubmitUvDemand(uint32 bundleId, float32 uMin, float32 vMin, float32 uMax, float32 vMax,
                        uint8 desiredMip, float32 projectedCoverage, float32 distanceSq);

    void SubmitFeedbackRequests(std::span<const VirtualMaterialPageKey> feedback,
                                float32 baseDistanceSq);

    /// Advances quarantine & conventional retirements and selects up to `MaxReadsPerFrame`
    /// prioritized missing pages (coarser ancestors first, then higher coverage / nearer).
    std::vector<VirtualMaterialLoadRequest> BeginFrame(uint64 frameIndex);

    /// Publishes an uploaded page into the staging page table if revision & generation match.
    /// Returns true if accepted & published; false if stale/discarded or over table-update cap.
    bool CompleteUpload(const VirtualMaterialPageKey& key, uint32 expectedSlotGeneration);

    /// Releases a pending upload slot reservation when a frame aborts before GPU upload execution.
    bool CancelPendingUpload(const VirtualMaterialPageKey& key, uint32 expectedSlotGeneration);

    void EndFramePublish(uint64 frameIndex);

    const VirtualMaterialPageTableRing& PageTables() const { return m_PageTables; }
    uint64 PageTableVersion() const { return m_PageTables.TableVersion(); }
    const VirtualMaterialPoolPlan& PoolPlan() const { return m_Plan; }
    ResidentSlotRef FindResidentSlot(const VirtualMaterialPageKey& key) const
    {
        return m_SlotPool.Find(key);
    }

    uint64 ReservedConventionalBytes() const { return m_TotalConventionalBytes; }
    uint64 TotalResidentAndTableBytes() const;
    uint32 BundleRevision(uint32 bundleId) const;
    bool IsBundleVirtualReady(uint32 bundleId) const;
    size_t QueuedDemandCount() const { return m_PendingDemand.Size(); }
    uint32 ResidentFinePageCount() const { return m_SlotPool.ResidentCount(); }
    uint32 QuarantinedSlotCount() const { return m_SlotPool.QuarantinedCount(); }
    void CollectResidentFineLayers(std::vector<uint32>& outLayers) const;

  private:
    struct BundleState
    {
        VirtualMaterialBundleHeader Header;
        uint32 Revision = 1u;
        uint64 TailBytes = 0u;
        uint64 ConventionalBytes = 0u;
        uint64 RetireAfterFrame = UINT64_MAX;
        bool TailResident = false;
        uint32 TailLayer = kNoPage;
    };

    struct DemandEntry
    {
        float32 ProjectedCoverage = 0.0f;
        float32 DistanceSq = 0.0f;
        bool IsCoarseAncestor = false;
    };

    void RecomputePoolPlan();

    VirtualMaterialPoolBudget m_Budget;
    VirtualMaterialPoolPlan m_Plan;
    ResidentSlotPool<VirtualMaterialPageKey> m_SlotPool;
    VirtualMaterialPageTableRing m_PageTables;
    FlatMap<uint32, BundleState> m_Bundles;
    FlatMap<VirtualMaterialPageKey, DemandEntry> m_PendingDemand;
    FlatMap<VirtualMaterialPageKey, uint32> m_LiveMappings;
    uint64 m_CurrentFrame = 0u;
    uint64 m_TotalTailBytes = 0u;
    uint64 m_TotalConventionalBytes = 0u;
    uint32 m_UploadsPublishedThisFrame = 0u;
    uint32 m_TableUpdatesThisFrame = 0u;
};

} // namespace GameEngine::PageStreaming
