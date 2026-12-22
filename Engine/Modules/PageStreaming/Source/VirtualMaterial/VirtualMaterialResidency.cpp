// Virtual Material Texture residency, versioned page tables, budget planner & LRU pool per
// docs/development/virtual-material-textures.mdx and streaming design adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <tuple>

namespace GameEngine::PageStreaming
{
namespace
{

uint32 PageLinearIndex(uint32 pageX, uint32 pageY, uint32 pagesX)
{
    return pageY * pagesX + pageX;
}

uint32 ClampU32(uint32 v, uint32 lo, uint32 hi)
{
    return std::max(lo, std::min(v, hi));
}

} // namespace

VirtualMaterialPoolPlan PlanVirtualMaterialPool(const VirtualMaterialPoolBudget& budget,
                                                  uint64 pinnedTailAndTableBytes)
{
    VirtualMaterialPoolPlan plan;
    const uint64 fixedOverhead =
        pinnedTailAndTableBytes + budget.UploadStagingBytes + budget.AlignmentOverheadBytes;
    if (budget.MaterialTextureBudgetBytes <= fixedOverhead)
    {
        plan.PhysicalLayers = 0u;
        plan.PoolBytes = 0u;
        plan.ReservedBytes = fixedOverhead;
        plan.UseConventionalFallback = true;
        return plan;
    }

    const uint64 availForPool = budget.MaterialTextureBudgetBytes - fixedOverhead;
    const uint64 bytesPerLayer = VirtualMaterialPagePayloadBytes(budget.Encoding);
    const uint64 budgetLayers = availForPool / bytesPerLayer;
    const uint32 capLayers = std::min(budget.DeviceMaxArrayLayers, budget.ProfileLayerCap);
    const uint32 usableLayers =
        static_cast<uint32>(std::min<uint64>(capLayers, budgetLayers));

    if (usableLayers < budget.MinUsableLayers)
    {
        plan.PhysicalLayers = 0u;
        plan.PoolBytes = 0u;
        plan.ReservedBytes = fixedOverhead;
        plan.UseConventionalFallback = true;
        return plan;
    }

    plan.PhysicalLayers = usableLayers;
    plan.PoolBytes = static_cast<uint64>(usableLayers) * bytesPerLayer;
    plan.ReservedBytes = fixedOverhead + plan.PoolBytes;
    plan.UseConventionalFallback = false;
    return plan;
}

VirtualMaterialPageTableRing::VirtualMaterialPageTableRing(uint32 framesInFlight)
{
    Reset(framesInFlight);
}

void VirtualMaterialPageTableRing::Reset(uint32 framesInFlight)
{
    m_FramesInFlight = framesInFlight;
    m_LatestPublishedFrame = 0u;
    m_Staging.Clear();
    m_Ring.assign(static_cast<size_t>(framesInFlight) + 1u, FrameSnapshot{});
    ++m_TableVersion;
}

void VirtualMaterialPageTableRing::ConfigureBundle(const VirtualMaterialBundleHeader& header)
{
    BundleTable table;
    table.BundleId = header.BundleId;
    table.MipCount = header.MipCount;
    table.TailStartMip = header.TailStartMip;
    table.WrapMode = header.WrapMode;
    table.Mips.resize(header.Mips.size());

    uint32 totalEntries = 0u;
    for (size_t i = 0; i < header.Mips.size(); ++i)
    {
        MipLayout layout;
        layout.Width = header.Mips[i].Width;
        layout.Height = header.Mips[i].Height;
        layout.PagesX = header.Mips[i].PagesX;
        layout.PagesY = header.Mips[i].PagesY;
        layout.Offset = totalEntries;
        totalEntries += layout.PagesX * layout.PagesY;
        table.Mips[i] = layout;
    }
    table.Entries.assign(totalEntries, kNoPage);
    m_Staging.InsertOrAssign(header.BundleId, std::move(table));
    ++m_TableVersion;
}

void VirtualMaterialPageTableRing::RemoveBundle(uint32 bundleId)
{
    if (m_Staging.Erase(bundleId))
        ++m_TableVersion;
}

void VirtualMaterialPageTableRing::SetMapping(uint32 bundleId, uint8 mipLevel, uint32 pageX,
                                              uint32 pageY, uint32 physicalLayer,
                                              uint8 residentMip)
{
    BundleTable* table = m_Staging.Find(bundleId);
    if (!table || mipLevel >= table->Mips.size())
        return;
    const MipLayout& mip = table->Mips[mipLevel];
    if (pageX >= mip.PagesX || pageY >= mip.PagesY)
        return;

    const uint32 packed = PackPageEntry(physicalLayer, residentMip);
    uint32& slot = table->Entries[mip.Offset + PageLinearIndex(pageX, pageY, mip.PagesX)];
    if (slot != packed)
    {
        slot = packed;
        ++m_TableVersion;
    }
}

void VirtualMaterialPageTableRing::ClearMapping(uint32 bundleId, uint8 mipLevel, uint32 pageX,
                                                uint32 pageY)
{
    BundleTable* table = m_Staging.Find(bundleId);
    if (!table || mipLevel >= table->Mips.size())
        return;
    const MipLayout& mip = table->Mips[mipLevel];
    if (pageX >= mip.PagesX || pageY >= mip.PagesY)
        return;

    uint32& slot = table->Entries[mip.Offset + PageLinearIndex(pageX, pageY, mip.PagesX)];
    if (slot != kNoPage)
    {
        slot = kNoPage;
        ++m_TableVersion;
    }
}

void VirtualMaterialPageTableRing::PublishFrame(uint64 frameIndex)
{
    if (m_Ring.empty())
        m_Ring.resize(1u);
    const size_t slot = static_cast<size_t>(frameIndex % m_Ring.size());
    m_Ring[slot].FrameIndex = frameIndex;
    m_Ring[slot].Valid = true;
    m_Ring[slot].Bundles = m_Staging;
    m_LatestPublishedFrame = frameIndex;
}

const FlatMap<uint32, VirtualMaterialPageTableRing::BundleTable>*
VirtualMaterialPageTableRing::FindSnapshot(std::optional<uint64> versionFrame) const
{
    if (!versionFrame.has_value())
        return &m_Staging;

    for (const FrameSnapshot& snap : m_Ring)
    {
        if (snap.Valid && snap.FrameIndex == *versionFrame)
            return &snap.Bundles;
    }
    return nullptr;
}

VirtualMaterialResolvedPage VirtualMaterialPageTableRing::ResolveInBundle(
    const BundleTable& bundle, uint8 requestedMip, uint32 pageX, uint32 pageY)
{
    VirtualMaterialResolvedPage out;
    if (bundle.Mips.empty())
        return out;

    uint8 mip = static_cast<uint8>(
        std::min<uint32>(requestedMip, static_cast<uint32>(bundle.Mips.size() - 1u)));
    uint32 px = ClampU32(pageX, 0u, std::max(1u, bundle.Mips[mip].PagesX) - 1u);
    uint32 py = ClampU32(pageY, 0u, std::max(1u, bundle.Mips[mip].PagesY) - 1u);

    while (mip < bundle.Mips.size())
    {
        const MipLayout& layout = bundle.Mips[mip];
        const uint32 cx = ClampU32(px, 0u, std::max(1u, layout.PagesX) - 1u);
        const uint32 cy = ClampU32(py, 0u, std::max(1u, layout.PagesY) - 1u);
        const uint32 entry =
            bundle.Entries[layout.Offset + PageLinearIndex(cx, cy, layout.PagesX)];
        if (entry != kNoPage)
        {
            out.PhysicalLayer = PageEntrySlot(entry);
            out.ResidentMip = static_cast<uint8>(PageEntryLevel(entry));
            out.IsFallback = (mip != requestedMip);
            return out;
        }
        if (mip + 1u >= bundle.Mips.size())
            break;
        ++mip;
        px /= 2u;
        py /= 2u;
    }

    return out;
}

VirtualMaterialResolvedPage VirtualMaterialPageTableRing::Resolve(
    uint32 bundleId, uint8 requestedMip, uint32 pageX, uint32 pageY,
    std::optional<uint64> versionFrame) const
{
    const auto* bundles = FindSnapshot(versionFrame);
    if (!bundles)
        return {};
    const BundleTable* bundle = bundles->Find(bundleId);
    if (!bundle)
        return {};
    return ResolveInBundle(*bundle, requestedMip, pageX, pageY);
}

VirtualMaterialPhysicalSample VirtualMaterialPageTableRing::ResolvePhysicalSample(
    uint32 bundleId, float32 u, float32 v, uint8 requestedMip,
    std::optional<uint64> versionFrame) const
{
    VirtualMaterialPhysicalSample out;
    const auto* bundles = FindSnapshot(versionFrame);
    if (!bundles)
        return out;
    const BundleTable* bundle = bundles->Find(bundleId);
    if (!bundle || bundle->Mips.empty())
        return out;

    const bool repeatWrap = (bundle->WrapMode == VirtualMaterialWrapMode::Repeat);
    const float32 uc = repeatWrap ? (u - std::floor(u)) : Math::Clamp01(u);
    const float32 vc = repeatWrap ? (v - std::floor(v)) : Math::Clamp01(v);

    const uint8 reqMip = static_cast<uint8>(
        std::min<uint32>(requestedMip, static_cast<uint32>(bundle->Mips.size() - 1u)));
    const MipLayout& reqLayout = bundle->Mips[reqMip];
    const float32 reqTexX = uc * static_cast<float32>(reqLayout.Width);
    const float32 reqTexY = vc * static_cast<float32>(reqLayout.Height);
    const uint32 reqPx = ClampU32(static_cast<uint32>(std::floor(reqTexX)) / kVirtualPageLogicalSize,
                                  0u, std::max(1u, reqLayout.PagesX) - 1u);
    const uint32 reqPy = ClampU32(static_cast<uint32>(std::floor(reqTexY)) / kVirtualPageLogicalSize,
                                  0u, std::max(1u, reqLayout.PagesY) - 1u);

    const VirtualMaterialResolvedPage resolved =
        ResolveInBundle(*bundle, reqMip, reqPx, reqPy);
    if (resolved.PhysicalLayer == kNoPage || resolved.ResidentMip >= bundle->Mips.size())
        return out;

    const MipLayout& resLayout = bundle->Mips[resolved.ResidentMip];
    const float32 resTexX = uc * static_cast<float32>(resLayout.Width);
    const float32 resTexY = vc * static_cast<float32>(resLayout.Height);
    const uint32 resPx = ClampU32(static_cast<uint32>(std::floor(resTexX)) / kVirtualPageLogicalSize,
                                  0u, std::max(1u, resLayout.PagesX) - 1u);
    const uint32 resPy = ClampU32(static_cast<uint32>(std::floor(resTexY)) / kVirtualPageLogicalSize,
                                  0u, std::max(1u, resLayout.PagesY) - 1u);

    const float32 pageStartTexX = static_cast<float32>(resPx * kVirtualPageLogicalSize);
    const float32 pageStartTexY = static_cast<float32>(resPy * kVirtualPageLogicalSize);
    const float32 validW = static_cast<float32>(std::min<uint32>(
        kVirtualPageLogicalSize, resLayout.Width - resPx * kVirtualPageLogicalSize));
    const float32 validH = static_cast<float32>(std::min<uint32>(
        kVirtualPageLogicalSize, resLayout.Height - resPy * kVirtualPageLogicalSize));

    const float32 localTexX = repeatWrap
                                  ? std::clamp(resTexX - pageStartTexX, 0.0f, validW)
                                  : std::clamp(resTexX - pageStartTexX, 0.5f,
                                               std::max(0.5f, validW - 0.5f));
    const float32 localTexY = repeatWrap
                                  ? std::clamp(resTexY - pageStartTexY, 0.0f, validH)
                                  : std::clamp(resTexY - pageStartTexY, 0.5f,
                                               std::max(0.5f, validH - 0.5f));

    const float32 invPhys = 1.0f / static_cast<float32>(kVirtualPagePhysicalSize);
    out.PhysicalLayer = resolved.PhysicalLayer;
    out.ResidentMip = resolved.ResidentMip;
    out.PhysicalU = (static_cast<float32>(kVirtualPageGutter) + localTexX) * invPhys;
    out.PhysicalV = (static_cast<float32>(kVirtualPageGutter) + localTexY) * invPhys;
    out.Valid = true;
    return out;
}

VirtualMaterialTrilinearSample VirtualMaterialPageTableRing::ResolveTrilinearPair(
    uint32 bundleId, float32 u, float32 v, float32 mipLod,
    std::optional<uint64> versionFrame) const
{
    VirtualMaterialTrilinearSample out;
    const auto* bundles = FindSnapshot(versionFrame);
    if (!bundles)
        return out;
    const BundleTable* bundle = bundles->Find(bundleId);
    if (!bundle || bundle->Mips.empty())
        return out;

    const float32 maxMip = static_cast<float32>(bundle->Mips.size() - 1u);
    const float32 clamped = std::clamp(mipLod, 0.0f, maxMip);
    const uint8 fineMip = static_cast<uint8>(std::floor(clamped));
    const uint8 coarseMip =
        static_cast<uint8>(std::min<uint32>(fineMip + 1u, static_cast<uint32>(bundle->Mips.size() - 1u)));

    out.Fine = ResolvePhysicalSample(bundleId, u, v, fineMip, versionFrame);
    out.Coarse = ResolvePhysicalSample(bundleId, u, v, coarseMip, versionFrame);
    out.BlendFactor = clamped - static_cast<float32>(fineMip);
    out.CollapseToSingleSample =
        out.Fine.Valid && out.Coarse.Valid &&
        out.Fine.PhysicalLayer == out.Coarse.PhysicalLayer &&
        out.Fine.ResidentMip == out.Coarse.ResidentMip;
    return out;
}

uint32 VirtualMaterialPageTableRing::AppendBundleTableWords(const BundleTable& bundle,
                                                            std::vector<uint32>& inOutWords)
{
    const uint32 mipCount = static_cast<uint32>(bundle.Mips.size());
    const uint32 headerWords = 4u + mipCount * 4u;
    const uint32 totalWords = headerWords + static_cast<uint32>(bundle.Entries.size());
    const size_t baseOffset = inOutWords.size();
    inOutWords.resize(baseOffset + totalWords);

    inOutWords[baseOffset + 0u] = mipCount;
    inOutWords[baseOffset + 1u] = static_cast<uint32>(bundle.TailStartMip);
    inOutWords[baseOffset + 2u] = kVirtualPageLogicalSize;
    inOutWords[baseOffset + 3u] = PackVirtualMaterialGutterAndFlags(kVirtualPageGutter, bundle.WrapMode);

    for (uint32 m = 0u; m < mipCount; ++m)
    {
        const MipLayout& layout = bundle.Mips[m];
        const size_t descBase = baseOffset + 4u + static_cast<size_t>(m) * 4u;
        inOutWords[descBase + 0u] = layout.Width;
        inOutWords[descBase + 1u] = layout.Height;
        inOutWords[descBase + 2u] = layout.PagesX;
        inOutWords[descBase + 3u] = headerWords + layout.Offset;
    }

    std::copy(bundle.Entries.begin(), bundle.Entries.end(),
              inOutWords.begin() + static_cast<std::ptrdiff_t>(baseOffset + headerWords));
    return totalWords;
}

bool VirtualMaterialPageTableRing::PackBundleTableWords(uint32 bundleId,
                                                        std::vector<uint32>& outWords,
                                                        std::optional<uint64> versionFrame) const
{
    const auto* bundles = FindSnapshot(versionFrame);
    if (!bundles)
        return false;
    const BundleTable* bundle = bundles->Find(bundleId);
    if (!bundle || bundle->Mips.empty())
        return false;

    outWords.clear();
    AppendBundleTableWords(*bundle, outWords);
    return true;
}

bool VirtualMaterialPageTableRing::PackFrameTableWordsInternal(
    bool includeDirectoryHeader, uint32 debugMode, float32 mipBias,
    std::span<const uint8> layerFadeWeights, std::vector<uint32>& outWords,
    std::vector<VirtualMaterialPackedBundleRange>& outBundles,
    std::optional<uint64> versionFrame) const
{
    outWords.clear();
    outBundles.clear();
    const auto* bundles = FindSnapshot(versionFrame);
    if (!bundles || bundles->Empty())
        return false;

    std::vector<uint32> bundleIds;
    bundleIds.reserve(bundles->Size());
    for (const auto& [id, table] : *bundles)
    {
        if (!table.Mips.empty())
            bundleIds.push_back(id);
    }
    if (bundleIds.empty())
        return false;

    std::sort(bundleIds.begin(), bundleIds.end());
    outBundles.reserve(bundleIds.size());
    const uint32 bundleCount = static_cast<uint32>(bundleIds.size());
    const bool emitV3 = includeDirectoryHeader && !layerFadeWeights.empty();
    const uint32 lutStartWord = emitV3 ? 7u : 5u;
    uint32 directLutSize = 0u;
    uint32 pairStartWord = 0u;
    if (includeDirectoryHeader)
    {
        uint32 maxDenseId = 0u;
        for (const uint32 id : bundleIds)
        {
            if (id < kVirtualMaterialDirectLutCap)
                maxDenseId = std::max(maxDenseId, id + 1u);
        }
        directLutSize = maxDenseId;
        pairStartWord = lutStartWord + directLutSize;
        const uint32 directoryWords = pairStartWord + bundleCount * 2u;
        outWords.resize(directoryWords, kNoPage);
        uint32 mipBiasBits = 0u;
        std::memcpy(&mipBiasBits, &mipBias, sizeof(mipBiasBits));
        outWords[0u] = emitV3 ? kVirtualMaterialDirectoryMagicV3 : kVirtualMaterialDirectoryMagicV2;
        outWords[1u] = bundleCount;
        outWords[2u] = debugMode;
        outWords[3u] = mipBiasBits;
        outWords[4u] = directLutSize;
        if (emitV3)
        {
            outWords[5u] = 0u;
            outWords[6u] = static_cast<uint32>(layerFadeWeights.size());
        }
    }

    for (uint32 index = 0u; index < bundleCount; ++index)
    {
        const uint32 bundleId = bundleIds[index];
        const BundleTable* table = bundles->Find(bundleId);
        if (!table || table->Mips.empty())
            continue;
        const uint32 firstWord = static_cast<uint32>(outWords.size());
        const uint32 wordCount = AppendBundleTableWords(*table, outWords);
        if (includeDirectoryHeader)
        {
            if (bundleId < directLutSize)
                outWords[lutStartWord + bundleId] = firstWord;
            outWords[pairStartWord + index * 2u + 0u] = bundleId;
            outWords[pairStartWord + index * 2u + 1u] = firstWord;
        }
        outBundles.push_back(VirtualMaterialPackedBundleRange{bundleId, firstWord, wordCount});
    }

    if (emitV3)
    {
        const uint32 fadeOffset = static_cast<uint32>(outWords.size());
        const uint32 fadeCount = static_cast<uint32>(layerFadeWeights.size());
        outWords[5u] = fadeOffset;
        outWords[6u] = fadeCount;
        const uint32 fadeWords = (fadeCount + 3u) / 4u;
        outWords.resize(static_cast<size_t>(fadeOffset) + fadeWords, 0xFFFFFFFFu);
        for (uint32 w = 0u; w < fadeWords; ++w)
        {
            uint32 packed = 0u;
            for (uint32 b = 0u; b < 4u; ++b)
            {
                const uint32 layerIdx = w * 4u + b;
                const uint8 weight = (layerIdx < fadeCount) ? layerFadeWeights[layerIdx] : 0xFFu;
                packed |= static_cast<uint32>(weight) << (b * 8u);
            }
            outWords[static_cast<size_t>(fadeOffset) + w] = packed;
        }
    }

    return !outBundles.empty();
}

bool VirtualMaterialPageTableRing::PackFrameTableWords(
    std::vector<uint32>& outWords,
    std::vector<VirtualMaterialPackedBundleRange>& outBundles,
    std::optional<uint64> versionFrame) const
{
    return PackFrameTableWordsInternal(false, 0u, 0.0f, {}, outWords, outBundles, versionFrame);
}

bool VirtualMaterialPageTableRing::PackFrameTableWordsWithDirectory(
    std::vector<uint32>& outWords,
    std::vector<VirtualMaterialPackedBundleRange>& outBundles,
    std::optional<uint64> versionFrame,
    uint32 debugMode,
    float32 mipBias,
    std::span<const uint8> layerFadeWeights) const
{
    return PackFrameTableWordsInternal(true, debugMode, mipBias, layerFadeWeights, outWords,
                                       outBundles, versionFrame);
}

uint64 VirtualMaterialPageTableRing::TableByteSize() const
{
    uint64 bytes = 0u;
    for (const auto& [id, bundle] : m_Staging)
    {
        (void)id;
        bytes += static_cast<uint64>(bundle.Entries.size()) * sizeof(uint32);
    }
    return bytes * static_cast<uint64>(std::max<size_t>(1u, m_Ring.size()));
}

VirtualMaterialResidencyManager::VirtualMaterialResidencyManager(
    const VirtualMaterialPoolBudget& budget)
    : m_Budget(budget), m_PageTables(budget.FramesInFlight)
{
    RecomputePoolPlan();
}

void VirtualMaterialResidencyManager::RecomputePoolPlan()
{
    m_Plan = PlanVirtualMaterialPool(
        m_Budget, m_TotalTailBytes + m_PageTables.TableByteSize() + m_TotalConventionalBytes);
    if (!m_Plan.UseConventionalFallback && m_Plan.PhysicalLayers > 0u)
        m_SlotPool.Initialize(m_Plan.PhysicalLayers, m_Budget.FramesInFlight);
    else
        m_SlotPool.Initialize(0u, m_Budget.FramesInFlight);
}

void VirtualMaterialResidencyManager::OnDeviceRebuild(uint32 maxDeviceLayers)
{
    if (maxDeviceLayers > 0u)
        m_Budget.DeviceMaxArrayLayers = maxDeviceLayers;

    m_SlotPool.Reset();
    m_PendingDemand.Clear();
    m_LiveMappings.Clear();
    // Drop pre-rebuild ring snapshots so stale dead physical layers can never be resolved.
    m_PageTables.Reset(m_Budget.FramesInFlight);
    for (auto& [bundleId, state] : m_Bundles)
    {
        (void)bundleId;
        state.TailResident = false;
        state.TailLayer = kNoPage;
        m_PageTables.ConfigureBundle(state.Header);
    }
    RecomputePoolPlan();
}

bool VirtualMaterialResidencyManager::AdmitBundle(const VirtualMaterialBundleHeader& header,
                                                  uint64 conventionalDuplicateBytes)
{
    uint64 tailBytes = 0u;
    for (uint8 m = header.TailStartMip; m < header.MipCount && m < header.Mips.size(); ++m)
        tailBytes += static_cast<uint64>(header.Mips[m].EntryCount) *
                     VirtualMaterialPagePayloadBytes(header.Encoding);

    uint64 oldTail = 0u;
    uint64 oldConv = 0u;
    if (const BundleState* prev = m_Bundles.Find(header.BundleId))
    {
        oldTail = prev->TailBytes;
        oldConv = prev->ConventionalBytes;
    }

    const uint64 nextTailTotal = (m_TotalTailBytes - oldTail) + tailBytes;
    const uint64 nextConvTotal = (m_TotalConventionalBytes - oldConv) + conventionalDuplicateBytes;
    const VirtualMaterialPoolPlan candidate = PlanVirtualMaterialPool(
        m_Budget, nextTailTotal + m_PageTables.TableByteSize() + nextConvTotal);
    if (candidate.UseConventionalFallback)
        return false;

    const bool poolResized = (candidate.PhysicalLayers != m_Plan.PhysicalLayers);
    BundleState& state = m_Bundles.GetOrInsert(header.BundleId);
    state.Header = header;
    state.Revision = std::max(1u, state.Revision);
    state.TailBytes = tailBytes;
    state.ConventionalBytes = conventionalDuplicateBytes;
    state.RetireAfterFrame = UINT64_MAX;
    state.TailResident = false;
    state.TailLayer = kNoPage;

    m_TotalTailBytes = nextTailTotal;
    m_TotalConventionalBytes = nextConvTotal;
    m_Plan = candidate;
    if (poolResized)
    {
        m_PendingDemand.Clear();
        m_LiveMappings.Clear();
        for (auto& [id, bState] : m_Bundles)
        {
            (void)id;
            bState.TailResident = false;
            bState.TailLayer = kNoPage;
            m_PageTables.ConfigureBundle(bState.Header);
        }
        m_SlotPool.Initialize(m_Plan.PhysicalLayers, m_Budget.FramesInFlight);
    }
    else
    {
        m_PageTables.ConfigureBundle(header);
    }
    return true;
}

void VirtualMaterialResidencyManager::RetireConventionalAllocation(uint32 bundleId,
                                                                   uint64 retireAfterFrame)
{
    if (BundleState* state = m_Bundles.Find(bundleId))
        state->RetireAfterFrame = retireAfterFrame;
}

void VirtualMaterialResidencyManager::ReloadBundle(uint32 bundleId,
                                                   const VirtualMaterialBundleHeader& newHeader)
{
    BundleState* state = m_Bundles.Find(bundleId);
    if (!state)
    {
        AdmitBundle(newHeader);
        return;
    }

    // Quarantine all live fine slots belonging to the old revision.
    for (uint32 slot = 0; slot < m_SlotPool.SlotCount(); ++slot)
    {
        const VirtualMaterialPageKey& owner = m_SlotPool.KeyOf(slot);
        if (owner.BundleId == bundleId && owner.Revision == state->Revision)
        {
            const ResidentSlotRef ref = m_SlotPool.Find(owner);
            if (ref.IsResident())
                m_SlotPool.Release(owner, ref.Generation);
        }
    }

    // Purge pending demand for prior revisions.
    std::vector<VirtualMaterialPageKey> staleKeys;
    for (const auto& [k, d] : m_PendingDemand)
    {
        (void)d;
        if (k.BundleId == bundleId)
            staleKeys.push_back(k);
    }
    for (const VirtualMaterialPageKey& k : staleKeys)
        m_PendingDemand.Erase(k);

    std::vector<VirtualMaterialPageKey> staleMapped;
    for (const auto& [k, slot] : m_LiveMappings)
    {
        (void)slot;
        if (k.BundleId == bundleId)
            staleMapped.push_back(k);
    }
    for (const VirtualMaterialPageKey& k : staleMapped)
        m_LiveMappings.Erase(k);

    ++state->Revision;
    state->Header = newHeader;
    state->TailResident = false;
    state->TailLayer = kNoPage;
    m_PageTables.ConfigureBundle(newHeader);
}

bool VirtualMaterialResidencyManager::MarkTailResident(uint32 bundleId, uint32 physicalLayerForTail)
{
    BundleState* state = m_Bundles.Find(bundleId);
    if (!state)
        return false;

    state->TailResident = true;
    state->TailLayer = physicalLayerForTail;
    for (uint8 mip = state->Header.TailStartMip; mip < state->Header.Mips.size(); ++mip)
    {
        const VirtualMaterialMipDesc& desc = state->Header.Mips[mip];
        for (uint32 py = 0; py < desc.PagesY; ++py)
        {
            for (uint32 px = 0; px < desc.PagesX; ++px)
                m_PageTables.SetMapping(bundleId, mip, px, py, physicalLayerForTail, mip);
        }
    }
    return true;
}

void VirtualMaterialResidencyManager::SubmitUvDemand(uint32 bundleId, float32 uMin, float32 vMin,
                                                     float32 uMax, float32 vMax, uint8 desiredMip,
                                                     float32 projectedCoverage,
                                                     float32 distanceSq)
{
    const BundleState* state = m_Bundles.Find(bundleId);
    if (!state || !state->TailResident || state->Header.Mips.empty())
        return;

    const float32 u0 = Math::Clamp01(std::min(uMin, uMax));
    const float32 u1 = Math::Clamp01(std::max(uMin, uMax));
    const float32 v0 = Math::Clamp01(std::min(vMin, vMax));
    const float32 v1 = Math::Clamp01(std::max(vMin, vMax));

    uint8 selectedMip = static_cast<uint8>(
        std::min<uint32>(desiredMip, state->Header.TailStartMip));

    auto pageBoundsForMip = [&](uint8 mip, uint32& outPx0, uint32& outPy0, uint32& outPx1,
                                uint32& outPy1) {
        const VirtualMaterialMipDesc& desc = state->Header.Mips[mip];
        const float32 maxX = static_cast<float32>(std::max(1u, desc.Width) - 1u);
        const float32 maxY = static_cast<float32>(std::max(1u, desc.Height) - 1u);
        const uint32 tx0 = static_cast<uint32>(std::floor(u0 * maxX));
        const uint32 ty0 = static_cast<uint32>(std::floor(v0 * maxY));
        const uint32 tx1 = static_cast<uint32>(std::floor(u1 * maxX));
        const uint32 ty1 = static_cast<uint32>(std::floor(v1 * maxY));
        outPx0 = ClampU32(tx0 / kVirtualPageLogicalSize, 0u, std::max(1u, desc.PagesX) - 1u);
        outPy0 = ClampU32(ty0 / kVirtualPageLogicalSize, 0u, std::max(1u, desc.PagesY) - 1u);
        outPx1 = ClampU32(tx1 / kVirtualPageLogicalSize, 0u, std::max(1u, desc.PagesX) - 1u);
        outPy1 = ClampU32(ty1 / kVirtualPageLogicalSize, 0u, std::max(1u, desc.PagesY) - 1u);
    };

    uint32 px0 = 0, py0 = 0, px1 = 0, py1 = 0;
    while (selectedMip < state->Header.TailStartMip)
    {
        pageBoundsForMip(selectedMip, px0, py0, px1, py1);
        const uint64 tileSpan = static_cast<uint64>(px1 - px0 + 1u) * (py1 - py0 + 1u);
        if (tileSpan <= m_Budget.MaxPagesPerDrawRequest)
            break;
        ++selectedMip;
    }
    if (selectedMip >= state->Header.TailStartMip)
        return;

    pageBoundsForMip(selectedMip, px0, py0, px1, py1);
    for (uint32 py = py0; py <= py1; ++py)
    {
        for (uint32 px = px0; px <= px1; ++px)
        {
            // Enqueue any missing coarser ancestors first, then the requested page.
            VirtualMaterialPageKey cur{bundleId, state->Revision, selectedMip, px, py};
            std::vector<std::pair<VirtualMaterialPageKey, bool>> chain;
            chain.emplace_back(cur, false);
            while (cur.MipLevel + 1u < state->Header.TailStartMip)
            {
                cur = cur.Parent();
                if (m_SlotPool.SlotOf(cur) == kNoResidentSlot)
                    chain.emplace_back(cur, true);
            }
            for (const auto& [k, isCoarse] : chain)
            {
                if (m_SlotPool.SlotOf(k) != kNoResidentSlot)
                {
                    m_SlotPool.Touch(k, distanceSq);
                    continue;
                }
                DemandEntry& entry = m_PendingDemand.GetOrInsert(k);
                entry.ProjectedCoverage = std::max(entry.ProjectedCoverage, projectedCoverage);
                entry.DistanceSq = entry.DistanceSq == 0.0f
                                       ? distanceSq
                                       : std::min(entry.DistanceSq, distanceSq);
                entry.IsCoarseAncestor = entry.IsCoarseAncestor || isCoarse;
            }
        }
    }
}

void VirtualMaterialResidencyManager::SubmitFeedbackRequests(
    std::span<const VirtualMaterialPageKey> feedback, float32 baseDistanceSq)
{
    for (const VirtualMaterialPageKey& req : feedback)
    {
        const BundleState* state = m_Bundles.Find(req.BundleId);
        if (!state || !state->TailResident || req.MipLevel >= state->Header.TailStartMip)
            continue;
        VirtualMaterialPageKey keyed = req;
        keyed.Revision = state->Revision;
        if (m_SlotPool.SlotOf(keyed) != kNoResidentSlot)
        {
            m_SlotPool.Touch(keyed, baseDistanceSq);
            continue;
        }
        DemandEntry& entry = m_PendingDemand.GetOrInsert(keyed);
        entry.ProjectedCoverage = std::max(entry.ProjectedCoverage, 1.0f);
        entry.DistanceSq =
            entry.DistanceSq == 0.0f ? baseDistanceSq : std::min(entry.DistanceSq, baseDistanceSq);
    }
}

std::vector<VirtualMaterialLoadRequest> VirtualMaterialResidencyManager::BeginFrame(
    uint64 frameIndex)
{
    m_CurrentFrame = frameIndex;
    m_UploadsPublishedThisFrame = 0u;
    m_TableUpdatesThisFrame = 0u;
    m_SlotPool.BeginFrame(frameIndex);

    // Reclaim any conventional allocations whose retirement frame has passed.
    for (auto& [id, state] : m_Bundles)
    {
        (void)id;
        if (state.ConventionalBytes > 0u && frameIndex > state.RetireAfterFrame)
        {
            m_TotalConventionalBytes -= state.ConventionalBytes;
            state.ConventionalBytes = 0u;
            state.RetireAfterFrame = UINT64_MAX;
        }
    }

    auto flushEvictedLiveMappings = [this]() {
        std::vector<VirtualMaterialPageKey> evictedKeys;
        for (const auto& [key, expectedSlot] : m_LiveMappings)
        {
            (void)expectedSlot;
            if (m_SlotPool.SlotOf(key) == kNoResidentSlot)
            {
                const BundleState* state = m_Bundles.Find(key.BundleId);
                if (state && state->Revision == key.Revision)
                    m_PageTables.ClearMapping(key.BundleId, key.MipLevel, key.PageX, key.PageY);
                evictedKeys.push_back(key);
            }
        }
        for (const VirtualMaterialPageKey& evicted : evictedKeys)
            m_LiveMappings.Erase(evicted);
    };

    // O(resident): clear mappings invalidated before BeginFrame (e.g. reloads/cancels).
    flushEvictedLiveMappings();

    struct RankedDemand
    {
        VirtualMaterialPageKey Key;
        DemandEntry Info;
    };
    std::vector<RankedDemand> candidates;
    candidates.reserve(m_PendingDemand.Size());
    for (const auto& [k, d] : m_PendingDemand)
        candidates.push_back(RankedDemand{k, d});

    auto coverageBucket = [](float32 v) -> int64 {
        if (!std::isfinite(v))
            return v > 0.0f ? std::numeric_limits<int64>::max() : std::numeric_limits<int64>::min();
        const double scaled = std::floor(static_cast<double>(v) * 1.0e5);
        if (scaled >= static_cast<double>(std::numeric_limits<int64>::max()))
            return std::numeric_limits<int64>::max();
        if (scaled <= static_cast<double>(std::numeric_limits<int64>::min()))
            return std::numeric_limits<int64>::min();
        return static_cast<int64>(scaled);
    };
    std::sort(candidates.begin(), candidates.end(), [&](const RankedDemand& a, const RankedDemand& b) {
        if (a.Info.IsCoarseAncestor != b.Info.IsCoarseAncestor)
            return a.Info.IsCoarseAncestor > b.Info.IsCoarseAncestor;
        if (a.Key.MipLevel != b.Key.MipLevel)
            return a.Key.MipLevel > b.Key.MipLevel; // coarser first
        const int64 covA = coverageBucket(a.Info.ProjectedCoverage);
        const int64 covB = coverageBucket(b.Info.ProjectedCoverage);
        if (covA != covB)
            return covA > covB;
        const bool nanA = std::isnan(a.Info.DistanceSq);
        const bool nanB = std::isnan(b.Info.DistanceSq);
        if (nanA != nanB)
            return !nanA;
        if (!nanA && a.Info.DistanceSq != b.Info.DistanceSq)
            return a.Info.DistanceSq < b.Info.DistanceSq;
        return a.Key < b.Key;
    });

    std::vector<VirtualMaterialLoadRequest> requests;
    const uint32 cap = std::min<uint32>(m_Budget.MaxReadsPerFrame,
                                        static_cast<uint32>(candidates.size()));
    uint32 rank = 0u;
    for (uint32 i = 0; i < cap; ++i)
    {
        const RankedDemand& cand = candidates[i];
        const BundleState* state = m_Bundles.Find(cand.Key.BundleId);
        if (!state || state->Revision != cand.Key.Revision)
            continue;

        const ResidentSlotRef acquired = m_SlotPool.Acquire(cand.Key, cand.Info.DistanceSq);
        if (!acquired.IsResident())
            continue;

        requests.push_back(VirtualMaterialLoadRequest{cand.Key, acquired.Generation, rank++,
                                                      cand.Info.DistanceSq, acquired.Slot});
    }

    // Clear any live mappings whose slots were just evicted into quarantine by Acquire().
    flushEvictedLiveMappings();

    m_PendingDemand.Clear();
    return requests;
}

bool VirtualMaterialResidencyManager::CompleteUpload(const VirtualMaterialPageKey& key,
                                                     uint32 expectedSlotGeneration)
{
    const BundleState* state = m_Bundles.Find(key.BundleId);
    if (!state || state->Revision != key.Revision || !state->TailResident)
        return false;

    const ResidentSlotRef current = m_SlotPool.Find(key);
    if (!current.IsResident() || current.Generation != expectedSlotGeneration)
        return false;

    if (m_UploadsPublishedThisFrame >= m_Budget.MaxUploadsPerFrame ||
        m_TableUpdatesThisFrame >= m_Budget.MaxTableUpdatesPerFrame)
    {
        return false;
    }

    m_PageTables.SetMapping(key.BundleId, key.MipLevel, key.PageX, key.PageY, current.Slot,
                            key.MipLevel);
    m_LiveMappings.InsertOrAssign(key, current.Slot);
    ++m_UploadsPublishedThisFrame;
    ++m_TableUpdatesThisFrame;
    return true;
}

bool VirtualMaterialResidencyManager::CancelPendingUpload(const VirtualMaterialPageKey& key,
                                                          uint32 expectedSlotGeneration)
{
    const BundleState* state = m_Bundles.Find(key.BundleId);
    if (state && state->Revision == key.Revision && key.MipLevel < state->Header.TailStartMip)
        m_PageTables.ClearMapping(key.BundleId, key.MipLevel, key.PageX, key.PageY);
    m_LiveMappings.Erase(key);
    return m_SlotPool.Release(key, expectedSlotGeneration);
}

void VirtualMaterialResidencyManager::EndFramePublish(uint64 frameIndex)
{
    m_PageTables.PublishFrame(frameIndex);
}

uint64 VirtualMaterialResidencyManager::TotalResidentAndTableBytes() const
{
    return m_Plan.PoolBytes + m_TotalTailBytes + m_PageTables.TableByteSize() +
           m_TotalConventionalBytes;
}

uint32 VirtualMaterialResidencyManager::BundleRevision(uint32 bundleId) const
{
    const BundleState* state = m_Bundles.Find(bundleId);
    return state ? state->Revision : 0u;
}

bool VirtualMaterialResidencyManager::IsBundleVirtualReady(uint32 bundleId) const
{
    const BundleState* state = m_Bundles.Find(bundleId);
    return state != nullptr && state->TailResident && !m_Plan.UseConventionalFallback;
}

void VirtualMaterialResidencyManager::CollectResidentFineLayers(std::vector<uint32>& outLayers) const
{
    outLayers.reserve(outLayers.size() + m_LiveMappings.Size());
    for (const auto& [key, slot] : m_LiveMappings)
    {
        (void)key;
        if (slot != kNoPage)
            outLayers.push_back(slot);
    }
}

} // namespace GameEngine::PageStreaming
