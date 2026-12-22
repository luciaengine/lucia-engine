#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"

#include "JobSystem/WorkStealingThreadPool.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::PageStreaming;

namespace
{

VirtualMaterialCookInput MakePatternInput(uint32 bundleId, uint32 width, uint32 height,
                                          VirtualMaterialEncoding encoding)
{
    const size_t pixels = static_cast<size_t>(width) * height;
    static std::vector<uint8> sColor;
    static std::vector<uint8> sNormal;
    static std::vector<uint8> sOrm;

    sColor.resize(pixels * 4u);
    sNormal.resize(pixels * 4u);
    sOrm.resize(pixels * 4u);

    for (uint32 y = 0; y < height; ++y)
    {
        for (uint32 x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4u;
            sColor[idx + 0u] = static_cast<uint8>((x * 255u) / std::max(1u, width - 1u));
            sColor[idx + 1u] = static_cast<uint8>((y * 255u) / std::max(1u, height - 1u));
            sColor[idx + 2u] = static_cast<uint8>(((x ^ y) & 0xFFu));
            sColor[idx + 3u] = 255u;

            // High-frequency checker normals to exercise Toksvig variance preservation.
            const bool flip = ((x + y) & 1u) != 0u;
            sNormal[idx + 0u] = flip ? 180u : 76u;
            sNormal[idx + 1u] = 128u;
            sNormal[idx + 2u] = 240u;
            sNormal[idx + 3u] = 255u;

            sOrm[idx + 0u] = 255u;
            sOrm[idx + 1u] = 32u; // low base roughness so mip variance visibly increases it
            sOrm[idx + 2u] = 0u;
            sOrm[idx + 3u] = 255u;
        }
    }

    VirtualMaterialCookInput in;
    in.BundleId = bundleId;
    in.Width = width;
    in.Height = height;
    in.ColorRgba8 = sColor;
    in.NormalRgba8 = sNormal;
    in.OrmRgba8 = sOrm;
    in.Encoding = encoding;
    in.PreserveNormalVariance = true;
    return in;
}

} // namespace

TEST(VirtualMaterialCookerTest, GutterExtractionClampsEdgesAndCopiesNeighbors)
{
    constexpr uint32 kW = 200u;
    constexpr uint32 kH = 160u;
    std::vector<uint8> tex(static_cast<size_t>(kW) * kH * 4u);
    for (uint32 y = 0; y < kH; ++y)
    {
        for (uint32 x = 0; x < kW; ++x)
        {
            const size_t i = (static_cast<size_t>(y) * kW + x) * 4u;
            tex[i + 0u] = static_cast<uint8>(x & 0xFFu);
            tex[i + 1u] = static_cast<uint8>(y & 0xFFu);
            tex[i + 2u] = 77u;
            tex[i + 3u] = 255u;
        }
    }

    std::vector<uint8> page00(kVirtualPageRgba8PlaneBytes);
    ExtractPaddedPageRgba8(tex, kW, kH, 0u, 0u, page00);

    // Top-left gutter [-4..-1] clamps to texel (0, 0).
    EXPECT_EQ(0u, page00[0]);
    EXPECT_EQ(0u, page00[1]);

    // Interior texel (127, 127) sits at (127 + 4, 127 + 4) = (131, 131).
    const size_t interiorIdx = (131u * kVirtualPagePhysicalSize + 131u) * 4u;
    EXPECT_EQ(127u, page00[interiorIdx + 0u]);
    EXPECT_EQ(127u, page00[interiorIdx + 1u]);

    // Right gutter of page (0, 0) at x = 132..135 copies neighbor texels 128..131 from mip.
    const size_t rightGutterIdx = (10u * kVirtualPagePhysicalSize + 133u) * 4u;
    EXPECT_EQ(129u, page00[rightGutterIdx + 0u]);

    // Partial right-edge page (1, 0) clamps beyond width-1 (199).
    std::vector<uint8> page10(kVirtualPageRgba8PlaneBytes);
    ExtractPaddedPageRgba8(tex, kW, kH, 1u, 0u, page10);
    const size_t clampedEdgeIdx = (10u * kVirtualPagePhysicalSize + 135u) * 4u;
    EXPECT_EQ(199u, page10[clampedEdgeIdx + 0u]);
}

TEST(VirtualMaterialCookerTest, CookSerializeRoundTripMortonOrderAndHashRejection)
{
    const VirtualMaterialCookInput input =
        MakePatternInput(42u, 300u, 190u, VirtualMaterialEncoding::Rgba8);
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;

    EXPECT_EQ(kVirtualMaterialVersion, cooked.Header.Version);
    EXPECT_EQ(221952u, VirtualMaterialPagePayloadBytes(VirtualMaterialEncoding::Rgba8));
    // Odd extents: 300x190 -> 150x95 -> 75x47 (<=128 tail).
    ASSERT_EQ(3u, cooked.Header.Mips.size());
    EXPECT_EQ(300u, cooked.Header.Mips[0].Width);
    EXPECT_EQ(190u, cooked.Header.Mips[0].Height);
    EXPECT_EQ(3u, cooked.Header.Mips[0].PagesX);
    EXPECT_EQ(2u, cooked.Header.Mips[0].PagesY);
    EXPECT_EQ(150u, cooked.Header.Mips[1].Width);
    EXPECT_EQ(95u, cooked.Header.Mips[1].Height);
    EXPECT_EQ(2u, cooked.Header.TailStartMip);
    EXPECT_EQ(75u, cooked.Header.Mips[2].Width);
    EXPECT_EQ(47u, cooked.Header.Mips[2].Height);

    // Directory entries inside mip 0 are ordered by strictly ascending Morton code.
    const auto& m0 = cooked.Header.Mips[0];
    for (uint32 i = 1u; i < m0.EntryCount; ++i)
    {
        EXPECT_LT(cooked.Header.Directory[m0.FirstEntryIndex + i - 1u].MortonCode,
                  cooked.Header.Directory[m0.FirstEntryIndex + i].MortonCode);
    }

    // Toksvig normal variance increases coarsened ORM roughness relative to mip 0's 32.
    const VirtualMaterialPageEntry* tailEntry = cooked.Header.FindPage(2u, 0u, 0u);
    ASSERT_NE(nullptr, tailEntry);
    const size_t tailOrmSampleIdx =
        tailEntry->ByteOffset + kVirtualPageRgba8PlaneBytes * 2u +
        (10u * kVirtualPagePhysicalSize + 10u) * 4u + 1u;
    EXPECT_GT(cooked.PayloadBytes[tailOrmSampleIdx], 32u);

    std::vector<uint8> container = SerializeVirtualMaterialBundle(cooked);
    VirtualMaterialBundleHeader parsed;
    ASSERT_TRUE(ReadVirtualMaterialBundleHeader(container, parsed, err)) << err;
    EXPECT_EQ(cooked.Header.Directory.size(), parsed.Directory.size());

    std::vector<uint8> pageBytes;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(container, parsed, 0u, 2u, 1u, pageBytes, err))
        << err;
    EXPECT_EQ(221952u, pageBytes.size());

    // Flip one byte in payload -> FNV-1a verification rejects corruption.
    const VirtualMaterialPageEntry* corruptEntry = parsed.FindPage(0u, 2u, 1u);
    ASSERT_NE(nullptr, corruptEntry);
    container[corruptEntry->ByteOffset + 128u] ^= 0xFFu;
    EXPECT_FALSE(ReadVirtualMaterialPagePayload(container, parsed, 0u, 2u, 1u, pageBytes, err));

    // Also exercise BC7/BC5 payload size when bc7e is present in this build.
    if (IsVirtualMaterialBc7Available())
    {
        const VirtualMaterialCookInput bcIn =
            MakePatternInput(43u, 256u, 256u, VirtualMaterialEncoding::Bc7Bc5);
        CookedVirtualMaterialBundle bcCooked;
        ASSERT_TRUE(CookVirtualMaterialBundle(bcIn, bcCooked, err)) << err;
        EXPECT_EQ(55488u, bcCooked.Header.Directory[0].ByteSize);
    }
}

TEST(VirtualMaterialResidencyTest, PageTableFallbackPartialTileClampAndTrilinearCollapse)
{
    const VirtualMaterialCookInput input =
        MakePatternInput(10u, 300u, 190u, VirtualMaterialEncoding::Rgba8);
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;

    VirtualMaterialPageTableRing ring(3u);
    ring.ConfigureBundle(cooked.Header);
    // Tail mip 2 is resident in physical layer 7.
    ring.SetMapping(10u, 2u, 0u, 0u, 7u, 2u);
    ring.PublishFrame(1u);

    // Missing mip 0 tile climbs all the way to pinned tail layer 7 at mip 2.
    const VirtualMaterialResolvedPage fallback = ring.Resolve(10u, 0u, 2u, 1u, 1u);
    EXPECT_EQ(7u, fallback.PhysicalLayer);
    EXPECT_EQ(2u, fallback.ResidentMip);
    EXPECT_TRUE(fallback.IsFallback);

    // Trilinear pair between mip 0.4 and 1.4 both resolve to tail (7, mip 2) -> collapse!
    const VirtualMaterialTrilinearSample tri =
        ring.ResolveTrilinearPair(10u, 0.9f, 0.9f, 0.4f, 1u);
    EXPECT_TRUE(tri.CollapseToSingleSample);
    EXPECT_EQ(7u, tri.Fine.PhysicalLayer);
    EXPECT_TRUE(tri.Fine.Valid);

    // Partial right-edge tile at mip 0 clamps physical UV inside valid width (300 - 256 = 44 px).
    ring.SetMapping(10u, 0u, 2u, 1u, 19u, 0u);
    ring.PublishFrame(2u);
    const VirtualMaterialPhysicalSample edgeSample =
        ring.ResolvePhysicalSample(10u, 1.0f, 1.0f, 0u, 2u);
    EXPECT_EQ(19u, edgeSample.PhysicalLayer);
    EXPECT_EQ(0u, edgeSample.ResidentMip);
    EXPECT_LT(edgeSample.PhysicalU, (4.0f + 44.0f) / 136.0f);
    EXPECT_LT(edgeSample.PhysicalV, (4.0f + 62.0f) / 136.0f);

    // Older frame 1 snapshot still sees fallback tail rather than frame 2's layer 19.
    EXPECT_EQ(7u, ring.Resolve(10u, 0u, 2u, 1u, 1u).PhysicalLayer);
}

TEST(VirtualMaterialResidencyTest, SaturationQuarantineReloadAndDeviceRebuildSafety)
{
    const VirtualMaterialEncoding enc = IsVirtualMaterialBc7Available()
                                            ? VirtualMaterialEncoding::Bc7Bc5
                                            : VirtualMaterialEncoding::Rgba8;
    const VirtualMaterialCookInput input = MakePatternInput(1u, 256u, 256u, enc);
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = enc;
    budget.MaterialTextureBudgetBytes = 64ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 2u; // intentionally tiny 2-slot fine pool to test saturation
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;
    budget.MaxReadsPerFrame = 8u;
    budget.MaxUploadsPerFrame = 8u;
    budget.MaxTableUpdatesPerFrame = 8u;

    VirtualMaterialResidencyManager mgr(budget);
    ASSERT_TRUE(mgr.AdmitBundle(cooked.Header));
    EXPECT_EQ(2u, mgr.PoolPlan().PhysicalLayers);
    ASSERT_TRUE(mgr.MarkTailResident(1u, 99u));
    EXPECT_TRUE(mgr.IsBundleVirtualReady(1u));

    // Frame 1: fill both pool slots with far tiles (distanceSq = 100).
    const std::vector<VirtualMaterialPageKey> farFeedback{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 0u},
        VirtualMaterialPageKey{1u, 1u, 0u, 1u, 0u},
    };
    mgr.SubmitFeedbackRequests(farFeedback, 100.0f);
    const auto reqs1 = mgr.BeginFrame(1u);
    ASSERT_EQ(2u, reqs1.size());
    for (const auto& r : reqs1)
        ASSERT_TRUE(mgr.CompleteUpload(r.Key, r.SlotGeneration));
    mgr.EndFramePublish(1u);

    const uint32 slotTile0 =
        mgr.PageTables().Resolve(1u, 0u, 0u, 0u, 1u).PhysicalLayer;
    EXPECT_NE(99u, slotTile0);

    // Frame 2: sudden camera reversal requests closer tiles (distanceSq = 4). Eviction occurs,
    // slot is quarantined (cannot be reused synchronously on frame 2), frame renders coarse tail!
    const std::vector<VirtualMaterialPageKey> nearFeedback{
        VirtualMaterialPageKey{1u, 1u, 0u, 0u, 1u},
    };
    mgr.SubmitFeedbackRequests(nearFeedback, 4.0f);
    const auto reqs2 = mgr.BeginFrame(2u);
    EXPECT_TRUE(reqs2.empty()); // evicted victim must wait 2 frames-in-flight in quarantine!
    mgr.EndFramePublish(2u);
    EXPECT_EQ(99u, mgr.PageTables().Resolve(1u, 0u, 0u, 1u, 2u).PhysicalLayer);

    // Frame 4: after quarantine expires, closer tile acquires freed slot cleanly.
    mgr.SubmitFeedbackRequests(nearFeedback, 4.0f);
    const auto reqs4 = mgr.BeginFrame(4u);
    ASSERT_EQ(1u, reqs4.size());
    ASSERT_TRUE(mgr.CompleteUpload(reqs4[0].Key, reqs4[0].SlotGeneration));
    mgr.EndFramePublish(4u);
    EXPECT_NE(99u, mgr.PageTables().Resolve(1u, 0u, 0u, 1u, 4u).PhysicalLayer);

    // Frame 5..7: saturate pool again (evicts far tile on frame 5, acquires on frame 7),
    // reload source before upload lands -> late old-revision upload is rejected.
    const std::vector<VirtualMaterialPageKey> extraFeedback{
        VirtualMaterialPageKey{1u, 1u, 0u, 1u, 1u},
    };
    mgr.SubmitFeedbackRequests(extraFeedback, 2.0f);
    EXPECT_TRUE(mgr.BeginFrame(5u).empty()); // triggers eviction into quarantine
    mgr.EndFramePublish(5u);

    mgr.SubmitFeedbackRequests(extraFeedback, 2.0f);
    const auto reqs7 = mgr.BeginFrame(7u);
    ASSERT_EQ(1u, reqs7.size());
    mgr.ReloadBundle(1u, cooked.Header);
    EXPECT_EQ(2u, mgr.BundleRevision(1u));
    EXPECT_FALSE(mgr.CompleteUpload(reqs7[0].Key, reqs7[0].SlotGeneration));

    // Device rebuild resets tail readiness & fine mappings until tail is re-pinned.
    mgr.MarkTailResident(1u, 99u);
    mgr.OnDeviceRebuild();
    EXPECT_FALSE(mgr.IsBundleVirtualReady(1u));
    EXPECT_EQ(kNoPage, mgr.PageTables().Resolve(1u, 0u, 0u, 1u).PhysicalLayer);
}

TEST(VirtualMaterialResidencyTest, BudgetFallbackDualAllocationRetirementAndDemandOrdering)
{
    const VirtualMaterialEncoding enc = IsVirtualMaterialBc7Available()
                                            ? VirtualMaterialEncoding::Bc7Bc5
                                            : VirtualMaterialEncoding::Rgba8;
    const VirtualMaterialCookInput input = MakePatternInput(7u, 512u, 512u, enc);
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;

    // Tiny budget rejects bundle -> caller uses conventional mip streaming.
    VirtualMaterialPoolBudget tightBudget;
    tightBudget.Encoding = enc;
    tightBudget.MaterialTextureBudgetBytes = 512ull * 1024ull;
    VirtualMaterialResidencyManager tightMgr(tightBudget);
    EXPECT_FALSE(tightMgr.AdmitBundle(cooked.Header));
    EXPECT_TRUE(tightMgr.PoolPlan().UseConventionalFallback);

    // Healthy budget admits bundle with conventional duplicate allocation charged until retired.
    VirtualMaterialPoolBudget okBudget;
    okBudget.Encoding = enc;
    okBudget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    okBudget.ProfileLayerCap = 64u;
    okBudget.MinUsableLayers = 8u;
    VirtualMaterialResidencyManager mgr(okBudget);
    constexpr uint64 kConventionalBytes = 4ull * 1024ull * 1024ull;
    ASSERT_TRUE(mgr.AdmitBundle(cooked.Header, kConventionalBytes));
    EXPECT_EQ(kConventionalBytes, mgr.ReservedConventionalBytes());
    ASSERT_TRUE(mgr.MarkTailResident(7u, 55u));

    mgr.RetireConventionalAllocation(7u, 2u);
    mgr.BeginFrame(1u);
    EXPECT_EQ(kConventionalBytes, mgr.ReservedConventionalBytes());
    mgr.BeginFrame(3u);
    EXPECT_EQ(0u, mgr.ReservedConventionalBytes());

    // Submit overlapping UV demand twice (deduplicated) for mip 0 -> coarser mip 1 ancestor first.
    mgr.SubmitUvDemand(7u, 0.05f, 0.05f, 0.15f, 0.15f, 0u, 0.8f, 9.0f);
    mgr.SubmitUvDemand(7u, 0.05f, 0.05f, 0.15f, 0.15f, 0u, 0.9f, 9.0f);
    EXPECT_EQ(2u, mgr.QueuedDemandCount()); // mip 0 page (0,0) + coarser mip 1 ancestor (0,0)

    const auto reqs = mgr.BeginFrame(4u);
    ASSERT_EQ(2u, reqs.size());
    EXPECT_EQ(1u, reqs[0].Key.MipLevel); // coarser ancestor ranked first
    EXPECT_EQ(0u, reqs[1].Key.MipLevel);
}

TEST(VirtualMaterialResidencyTest, OnDeviceRebuildClearsStalePublishedSnapshots)
{
    const VirtualMaterialEncoding enc = VirtualMaterialEncoding::Rgba8;
    const VirtualMaterialCookInput input = MakePatternInput(11u, 256u, 256u, enc);
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = enc;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 4u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager mgr(budget);
    ASSERT_TRUE(mgr.AdmitBundle(cooked.Header));
    ASSERT_TRUE(mgr.MarkTailResident(11u, 90u));
    const std::vector<VirtualMaterialPageKey> feedback{VirtualMaterialPageKey{11u, 1u, 0u, 0u, 0u}};
    mgr.SubmitFeedbackRequests(feedback, 1.0f);
    const auto reqs = mgr.BeginFrame(1u);
    ASSERT_EQ(1u, reqs.size());
    ASSERT_TRUE(mgr.CompleteUpload(reqs[0].Key, reqs[0].SlotGeneration));
    mgr.EndFramePublish(1u);
    EXPECT_NE(kNoPage, mgr.PageTables().Resolve(11u, 0u, 0u, 0u, 1u).PhysicalLayer);

    // After device rebuild, EVERY historical snapshot in the ring must stop reporting
    // pre-rebuild dead physical layer indices.
    mgr.OnDeviceRebuild();
    EXPECT_EQ(kNoPage, mgr.PageTables().Resolve(11u, 0u, 0u, 0u, 1u).PhysicalLayer);
}

TEST(VirtualMaterialResidencyTest, PackFrameTableWordsAndCancelPendingUploadBehaveDeterministically)
{
    const VirtualMaterialEncoding enc = VirtualMaterialEncoding::Rgba8;
    const VirtualMaterialCookInput inputA = MakePatternInput(30u, 300u, 190u, enc);
    const VirtualMaterialCookInput inputB = MakePatternInput(12u, 256u, 256u, enc);
    CookedVirtualMaterialBundle cookedA;
    CookedVirtualMaterialBundle cookedB;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(inputA, cookedA, err)) << err;
    ASSERT_TRUE(CookVirtualMaterialBundle(inputB, cookedB, err)) << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = enc;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 8u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager mgr(budget);
    ASSERT_TRUE(mgr.AdmitBundle(cookedA.Header));
    ASSERT_TRUE(mgr.AdmitBundle(cookedB.Header));
    ASSERT_TRUE(mgr.MarkTailResident(30u, 50u));
    ASSERT_TRUE(mgr.MarkTailResident(12u, 51u));

    const std::vector<VirtualMaterialPageKey> feedback{
        VirtualMaterialPageKey{30u, 1u, 0u, 0u, 0u},
        VirtualMaterialPageKey{12u, 1u, 0u, 0u, 0u},
    };
    mgr.SubmitFeedbackRequests(feedback, 1.0f);
    const auto reqs = mgr.BeginFrame(1u);
    ASSERT_EQ(2u, reqs.size());
    EXPECT_NE(kNoPage, reqs[0].PhysicalSlot);
    EXPECT_NE(kNoPage, reqs[1].PhysicalSlot);

    // Simulate one upload completing and the second aborting before GPU execution.
    ASSERT_TRUE(mgr.CompleteUpload(reqs[0].Key, reqs[0].SlotGeneration));
    EXPECT_TRUE(mgr.CancelPendingUpload(reqs[1].Key, reqs[1].SlotGeneration));
    EXPECT_FALSE(mgr.FindResidentSlot(reqs[1].Key).IsResident());
    mgr.EndFramePublish(1u);

    std::vector<uint32> frameWords;
    std::vector<VirtualMaterialPackedBundleRange> ranges;
    ASSERT_TRUE(mgr.PageTables().PackFrameTableWords(frameWords, ranges, 1u));
    ASSERT_EQ(2u, ranges.size());
    EXPECT_EQ(12u, ranges[0].BundleId);
    EXPECT_EQ(30u, ranges[1].BundleId);
    EXPECT_EQ(0u, ranges[0].FirstWord);
    EXPECT_EQ(ranges[0].WordCount, ranges[1].FirstWord);
    EXPECT_EQ(frameWords.size(), ranges[1].FirstWord + ranges[1].WordCount);

    std::vector<uint32> soloB;
    std::vector<uint32> soloA;
    ASSERT_TRUE(mgr.PageTables().PackBundleTableWords(12u, soloB, 1u));
    ASSERT_TRUE(mgr.PageTables().PackBundleTableWords(30u, soloA, 1u));
    EXPECT_TRUE(std::equal(soloB.begin(), soloB.end(), frameWords.begin()));
    EXPECT_TRUE(std::equal(soloA.begin(), soloA.end(),
                           frameWords.begin() + static_cast<std::ptrdiff_t>(ranges[1].FirstWord)));
}

TEST(VirtualMaterialResidencyTest, PackFrameTableWordsWithDirectoryResolvesSortedBundleOffsets)
{
    const VirtualMaterialEncoding encoding = VirtualMaterialEncoding::Rgba8;
    CookedVirtualMaterialBundle cookedHigh;
    CookedVirtualMaterialBundle cookedLow;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(MakePatternInput(42u, 256u, 256u, encoding), cookedHigh, err))
        << err;
    ASSERT_TRUE(CookVirtualMaterialBundle(MakePatternInput(7u, 256u, 256u, encoding), cookedLow, err))
        << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = encoding;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 8u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager manager(budget);
    ASSERT_TRUE(manager.AdmitBundle(cookedHigh.Header));
    ASSERT_TRUE(manager.AdmitBundle(cookedLow.Header));
    ASSERT_TRUE(manager.MarkTailResident(42u, 11u));
    ASSERT_TRUE(manager.MarkTailResident(7u, 12u));
    manager.EndFramePublish(1u);

    std::vector<uint32> words;
    std::vector<VirtualMaterialPackedBundleRange> ranges;
    const float32 expectedMipBias = -1.25f;
    ASSERT_TRUE(manager.PageTables().PackFrameTableWordsWithDirectory(words, ranges, 1u, 2u,
                                                                      expectedMipBias));
    ASSERT_EQ(2u, ranges.size());
    EXPECT_EQ(7u, ranges[0].BundleId);
    EXPECT_EQ(42u, ranges[1].BundleId);

    // V2 layout: [0]=MagicV2, [1]=BundleCount, [2]=DebugMode, [3]=MipBiasBits,
    // [4]=DirectLutSize (43 for maxId 42), [5..47]=DirectLut, [48..51]=(7, baseLow), (42, baseHigh).
    constexpr uint32 kExpectedDirectLutSize = 43u;
    constexpr uint32 kPairStart = 5u + kExpectedDirectLutSize;
    constexpr uint32 kExpectedFirstBundleWord = kPairStart + 2u * 2u;
    uint32 expectedMipBiasBits = 0u;
    std::memcpy(&expectedMipBiasBits, &expectedMipBias, sizeof(expectedMipBiasBits));
    ASSERT_GE(words.size(), kExpectedFirstBundleWord);
    EXPECT_EQ(kVirtualMaterialDirectoryMagicV2, words[0]);
    EXPECT_EQ(2u, words[1]);
    EXPECT_EQ(2u, words[2]);
    EXPECT_EQ(expectedMipBiasBits, words[3]);
    EXPECT_EQ(kExpectedDirectLutSize, words[4]);
    EXPECT_EQ(ranges[0].FirstWord, words[5u + 7u]);
    EXPECT_EQ(ranges[1].FirstWord, words[5u + 42u]);
    EXPECT_EQ(kNoPage, words[5u + 0u]);
    EXPECT_EQ(7u, words[kPairStart + 0u]);
    EXPECT_EQ(ranges[0].FirstWord, words[kPairStart + 1u]);
    EXPECT_EQ(42u, words[kPairStart + 2u]);
    EXPECT_EQ(ranges[1].FirstWord, words[kPairStart + 3u]);
    EXPECT_EQ(kExpectedFirstBundleWord, ranges[0].FirstWord);

    std::vector<uint32> soloLow;
    std::vector<uint32> soloHigh;
    ASSERT_TRUE(manager.PageTables().PackBundleTableWords(7u, soloLow, 1u));
    ASSERT_TRUE(manager.PageTables().PackBundleTableWords(42u, soloHigh, 1u));
    EXPECT_TRUE(std::equal(soloLow.begin(), soloLow.end(),
                           words.begin() + static_cast<std::ptrdiff_t>(ranges[0].FirstWord)));
    EXPECT_TRUE(std::equal(soloHigh.begin(), soloHigh.end(),
                           words.begin() + static_cast<std::ptrdiff_t>(ranges[1].FirstWord)));
}

TEST(VirtualMaterialCookerTest, FileBackedBundleHeaderAndPagePayloadStreamAndRejectCorruption)
{
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(
        CookVirtualMaterialBundle(MakePatternInput(19u, 300u, 190u, VirtualMaterialEncoding::Rgba8),
                                  cooked, err))
        << err;
    const std::vector<uint8> serialized = SerializeVirtualMaterialBundle(cooked);

    const std::filesystem::path tempDir =
        std::filesystem::temp_directory_path() / "ge_vmt_file_stream_test";
    std::filesystem::create_directories(tempDir);
    const std::filesystem::path bundlePath = tempDir / "bundle19.vmt";
    {
        std::ofstream out(bundlePath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out.write(reinterpret_cast<const char*>(serialized.data()),
                  static_cast<std::streamsize>(serialized.size()));
    }

    VirtualMaterialBundleHeader diskHeader{};
    ASSERT_TRUE(ReadVirtualMaterialBundleHeaderFromFile(bundlePath, diskHeader, err)) << err;
    EXPECT_EQ(19u, diskHeader.BundleId);
    EXPECT_EQ(cooked.Header.Directory.size(), diskHeader.Directory.size());

    std::vector<uint8> diskPayload;
    ASSERT_TRUE(ReadVirtualMaterialPagePayloadFromFile(bundlePath, diskHeader, 0u, 0u, 0u,
                                                       diskPayload, err))
        << err;

    VirtualMaterialBundleHeader memHeader{};
    ASSERT_TRUE(ReadVirtualMaterialBundleHeader(serialized, memHeader, err)) << err;
    std::vector<uint8> memPayload;
    ASSERT_TRUE(ReadVirtualMaterialPagePayload(serialized, memHeader, 0u, 0u, 0u, memPayload, err))
        << err;
    EXPECT_EQ(memPayload, diskPayload);

    // Corrupt one payload byte on disk and verify FNV-1a hash mismatch rejects it cleanly.
    const VirtualMaterialPageEntry* pageEntry = diskHeader.FindPage(0u, 0u, 0u);
    ASSERT_NE(nullptr, pageEntry);
    {
        std::fstream corrupt(bundlePath, std::ios::binary | std::ios::in | std::ios::out);
        ASSERT_TRUE(corrupt.is_open());
        corrupt.seekp(static_cast<std::streamoff>(pageEntry->ByteOffset));
        char badByte = static_cast<char>(diskPayload[0] ^ 0x5Au);
        corrupt.write(&badByte, 1);
    }
    EXPECT_FALSE(
        ReadVirtualMaterialPagePayloadFromFile(bundlePath, diskHeader, 0u, 0u, 0u, diskPayload, err));

    std::error_code removeErr;
    std::filesystem::remove_all(tempDir, removeErr);
}

TEST(VirtualMaterialCookerTest, RepeatWrapModeCooksModuloWrappedGuttersAndRoundTripsHeader)
{
    constexpr uint32 kW = 128u;
    constexpr uint32 kH = 128u;
    std::vector<uint8> tex(static_cast<size_t>(kW) * kH * 4u);
    for (uint32 y = 0; y < kH; ++y)
    {
        for (uint32 x = 0; x < kW; ++x)
        {
            const size_t i = (static_cast<size_t>(y) * kW + x) * 4u;
            tex[i + 0u] = static_cast<uint8>(x);
            tex[i + 1u] = static_cast<uint8>(y);
            tex[i + 2u] = 99u;
            tex[i + 3u] = 255u;
        }
    }

    std::vector<uint8> repeatPage(kVirtualPageRgba8PlaneBytes);
    ExtractPaddedPageRgba8(tex, kW, kH, 0u, 0u, repeatPage, VirtualMaterialWrapMode::Repeat);

    EXPECT_EQ(124u, repeatPage[0]);
    EXPECT_EQ(124u, repeatPage[1]);
    const size_t brIdx = (132u * kVirtualPagePhysicalSize + 132u) * 4u;
    EXPECT_EQ(0u, repeatPage[brIdx + 0u]);
    EXPECT_EQ(0u, repeatPage[brIdx + 1u]);

    VirtualMaterialCookInput input = MakePatternInput(88u, 256u, 256u, VirtualMaterialEncoding::Rgba8);
    input.WrapMode = VirtualMaterialWrapMode::Repeat;
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(input, cooked, err)) << err;
    EXPECT_EQ(VirtualMaterialWrapMode::Repeat, cooked.Header.WrapMode);

    const std::vector<uint8> bytes = SerializeVirtualMaterialBundle(cooked);
    VirtualMaterialBundleHeader decodedHeader{};
    ASSERT_TRUE(ReadVirtualMaterialBundleHeader(bytes, decodedHeader, err)) << err;
    EXPECT_EQ(VirtualMaterialWrapMode::Repeat, decodedHeader.WrapMode);

    VirtualMaterialPageTableRing ring(2u);
    ring.ConfigureBundle(decodedHeader);
    ring.SetMapping(88u, 0u, 0u, 0u, 5u, 0u);
    ring.PublishFrame(1u);
    std::vector<uint32> words;
    ASSERT_TRUE(ring.PackBundleTableWords(88u, words, 1u));
    ASSERT_GE(words.size(), 4u);
    EXPECT_EQ(4u, UnpackVirtualMaterialGutter(words[3]));
    EXPECT_EQ(VirtualMaterialWrapMode::Repeat, UnpackVirtualMaterialWrapMode(words[3]));

    const auto wrappedSample = ring.ResolvePhysicalSample(88u, -0.005f, 0.25f, 0u, 1u);
    EXPECT_GE(wrappedSample.PhysicalU, 0.0f);
    EXPECT_LE(wrappedSample.PhysicalU, 1.0f);
}

TEST(VirtualMaterialCookerTest, ParallelCookMatchesSerialBitForBit)
{
    VirtualMaterialCookInput serialIn =
        MakePatternInput(33u, 512u, 512u, VirtualMaterialEncoding::Rgba8);
    serialIn.Parallel = false;
    CookedVirtualMaterialBundle serialCooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(serialIn, serialCooked, err)) << err;

    JobSystem::WorkStealingThreadPool pool(4u);
    VirtualMaterialCookInput parallelIn =
        MakePatternInput(33u, 512u, 512u, VirtualMaterialEncoding::Rgba8);
    parallelIn.JobPool = &pool;
    parallelIn.Parallel = true;
    CookedVirtualMaterialBundle parallelCooked;
    ASSERT_TRUE(CookVirtualMaterialBundle(parallelIn, parallelCooked, err)) << err;

    EXPECT_EQ(serialCooked.Header.Directory.size(), parallelCooked.Header.Directory.size());
    EXPECT_EQ(serialCooked.PayloadBytes, parallelCooked.PayloadBytes);
    for (size_t i = 0; i < serialCooked.Header.Directory.size(); ++i)
    {
        EXPECT_EQ(serialCooked.Header.Directory[i].ByteOffset,
                  parallelCooked.Header.Directory[i].ByteOffset);
        EXPECT_EQ(serialCooked.Header.Directory[i].ContentHash,
                  parallelCooked.Header.Directory[i].ContentHash);
    }
}

TEST(VirtualMaterialResidencyTest, DirectoryV2DirectLutAndSparseBinarySearchFallback)
{
    CookedVirtualMaterialBundle lowCooked;
    CookedVirtualMaterialBundle sparseCooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(MakePatternInput(5u, 256u, 256u, VirtualMaterialEncoding::Rgba8),
                                          lowCooked, err))
        << err;
    ASSERT_TRUE(CookVirtualMaterialBundle(
        MakePatternInput(5000u, 256u, 256u, VirtualMaterialEncoding::Rgba8), sparseCooked, err))
        << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 8u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager mgr(budget);
    ASSERT_TRUE(mgr.AdmitBundle(lowCooked.Header));
    ASSERT_TRUE(mgr.AdmitBundle(sparseCooked.Header));
    ASSERT_TRUE(mgr.MarkTailResident(5u, 10u));
    ASSERT_TRUE(mgr.MarkTailResident(5000u, 11u));
    mgr.EndFramePublish(1u);

    std::vector<uint32> words;
    std::vector<VirtualMaterialPackedBundleRange> ranges;
    ASSERT_TRUE(mgr.PageTables().PackFrameTableWordsWithDirectory(words, ranges, 1u, 1u, 0.5f));
    EXPECT_EQ(kVirtualMaterialDirectoryMagicV2, words[0]);
    EXPECT_EQ(2u, words[1]);
    EXPECT_EQ(1u, words[2]);
    // Bundle 5 fits in DirectLut (maxId < 1024 -> directLutSize == 6), while 5000 uses pair fallback.
    EXPECT_EQ(6u, words[4]);
    EXPECT_EQ(ranges[0].FirstWord, words[5u + 5u]);
    EXPECT_EQ(5000u, words[5u + 6u + 2u]);
    EXPECT_EQ(ranges[1].FirstWord, words[5u + 6u + 3u]);
}

TEST(VirtualMaterialResidencyTest, TableVersionBumpsOnlyOnMutationAndEvictionTracksLiveMappings)
{
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(CookVirtualMaterialBundle(MakePatternInput(12u, 256u, 256u, VirtualMaterialEncoding::Rgba8),
                                          cooked, err))
        << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 2u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 1u;

    VirtualMaterialResidencyManager mgr(budget);
    const uint64 vInit = mgr.PageTableVersion();
    ASSERT_TRUE(mgr.AdmitBundle(cooked.Header));
    ASSERT_TRUE(mgr.MarkTailResident(12u, 20u));
    mgr.EndFramePublish(1u);
    const uint64 vAfterAdmit = mgr.PageTableVersion();
    EXPECT_GT(vAfterAdmit, vInit);

    EXPECT_TRUE(mgr.BeginFrame(2u).empty());
    mgr.EndFramePublish(2u);
    EXPECT_EQ(vAfterAdmit, mgr.PageTableVersion());

    const std::vector<VirtualMaterialPageKey> pairFeedback{
        VirtualMaterialPageKey{12u, 1u, 0u, 0u, 0u},
        VirtualMaterialPageKey{12u, 1u, 0u, 1u, 0u},
    };
    mgr.SubmitFeedbackRequests(pairFeedback, 50.0f);
    const auto reqs = mgr.BeginFrame(3u);
    ASSERT_EQ(2u, reqs.size());
    for (const auto& r : reqs)
        ASSERT_TRUE(mgr.CompleteUpload(r.Key, r.SlotGeneration));
    mgr.EndFramePublish(3u);
    const uint64 vAfterUpload = mgr.PageTableVersion();
    EXPECT_GT(vAfterUpload, vAfterAdmit);
    EXPECT_EQ(2u, mgr.ResidentFinePageCount());

    const std::vector<VirtualMaterialPageKey> evictFeedback{
        VirtualMaterialPageKey{12u, 1u, 0u, 0u, 1u},
    };
    mgr.SubmitFeedbackRequests(evictFeedback, 1.0f);
    EXPECT_TRUE(mgr.BeginFrame(4u).empty());
    mgr.EndFramePublish(4u);
    EXPECT_GT(mgr.PageTableVersion(), vAfterUpload);
    EXPECT_EQ(1u, mgr.ResidentFinePageCount());
}

TEST(VirtualMaterialResidencyTest, PackFrameTableWordsWithDirectoryV3EncodesLayerFadeWeights)
{
    CookedVirtualMaterialBundle cooked;
    std::string err;
    ASSERT_TRUE(
        CookVirtualMaterialBundle(MakePatternInput(15u, 256u, 256u, VirtualMaterialEncoding::Rgba8),
                                  cooked, err))
        << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 32ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 8u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager mgr(budget);
    ASSERT_TRUE(mgr.AdmitBundle(cooked.Header));
    ASSERT_TRUE(mgr.MarkTailResident(15u, 9u));
    mgr.EndFramePublish(1u);

    const std::vector<uint8> fadeWeights{0u, 128u, 255u, 64u, 192u};
    std::vector<uint32> v3Words;
    std::vector<VirtualMaterialPackedBundleRange> v3Ranges;
    ASSERT_TRUE(mgr.PageTables().PackFrameTableWordsWithDirectory(v3Words, v3Ranges, 1u, 0u, 0.0f,
                                                                   fadeWeights));
    ASSERT_EQ(1u, v3Ranges.size());
    ASSERT_GE(v3Words.size(), 9u);
    EXPECT_EQ(kVirtualMaterialDirectoryMagicV3, v3Words[0]);
    EXPECT_EQ(1u, v3Words[1]);
    const uint32 fadeOffset = v3Words[5];
    const uint32 fadeCount = v3Words[6];
    EXPECT_EQ(5u, fadeCount);
    EXPECT_EQ(v3Ranges[0].FirstWord + v3Ranges[0].WordCount, fadeOffset);
    ASSERT_EQ(fadeOffset + 2u, v3Words.size());

    auto unpackByte = [&](uint32 layer) -> uint8
    {
        return static_cast<uint8>((v3Words[fadeOffset + (layer >> 2u)] >> ((layer & 3u) * 8u)) &
                                  0xFFu);
    };
    EXPECT_EQ(0u, unpackByte(0u));
    EXPECT_EQ(128u, unpackByte(1u));
    EXPECT_EQ(255u, unpackByte(2u));
    EXPECT_EQ(64u, unpackByte(3u));
    EXPECT_EQ(192u, unpackByte(4u));

    std::vector<uint32> v2Words;
    std::vector<VirtualMaterialPackedBundleRange> v2Ranges;
    ASSERT_TRUE(mgr.PageTables().PackFrameTableWordsWithDirectory(v2Words, v2Ranges, 1u, 0u, 0.0f));
    EXPECT_EQ(kVirtualMaterialDirectoryMagicV2, v2Words[0]);
}

TEST(VirtualMaterialResidencyTest, BeginFrameSortIsStrictWeakOrderAndAdmitResizeClearsState)
{
    std::string err;
    CookedVirtualMaterialBundle b1, b2;
    ASSERT_TRUE(CookVirtualMaterialBundle(MakePatternInput(1u, 512u, 512u, VirtualMaterialEncoding::Rgba8),
                                          b1, err))
        << err;
    ASSERT_TRUE(CookVirtualMaterialBundle(MakePatternInput(2u, 512u, 512u, VirtualMaterialEncoding::Rgba8),
                                          b2, err))
        << err;

    VirtualMaterialPoolBudget budget;
    budget.Encoding = VirtualMaterialEncoding::Rgba8;
    budget.MaterialTextureBudgetBytes = 64ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 32u;
    budget.MinUsableLayers = 2u;
    budget.MaxReadsPerFrame = 8u;
    budget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager mgr(budget);
    ASSERT_TRUE(mgr.AdmitBundle(b1.Header));
    ASSERT_TRUE(mgr.MarkTailResident(1u, 1u));

    // Submit coverages forming a non-transitive epsilon cycle if |a-b| > 1e-5 is used.
    mgr.SubmitUvDemand(1u, 0.1f, 0.1f, 0.2f, 0.2f, 0u, 1.2e-5f, 100.0f);
    mgr.SubmitUvDemand(1u, 0.5f, 0.1f, 0.6f, 0.2f, 0u, 0.6e-5f, 50.0f);
    mgr.SubmitUvDemand(1u, 0.8f, 0.1f, 0.9f, 0.2f, 0u, 0.0f, 1.0f);
    const auto reqs = mgr.BeginFrame(1u);
    ASSERT_FALSE(reqs.empty());
    for (const auto& r : reqs)
        ASSERT_TRUE(mgr.CompleteUpload(r.Key, r.SlotGeneration));
    mgr.EndFramePublish(1u);
    EXPECT_GT(mgr.ResidentFinePageCount(), 0u);

    // Admit b2 with conventionalDuplicateBytes chosen to shrink PhysicalLayers and force pool resize.
    VirtualMaterialPoolBudget tightBudget;
    tightBudget.Encoding = VirtualMaterialEncoding::Rgba8;
    const uint64 pageBytes = VirtualMaterialPagePayloadBytes(VirtualMaterialEncoding::Rgba8);
    tightBudget.UploadStagingBytes = 0u;
    tightBudget.AlignmentOverheadBytes = 0u;
    tightBudget.MaterialTextureBudgetBytes = pageBytes * 16ull;
    tightBudget.ProfileLayerCap = 32u;
    tightBudget.MinUsableLayers = 2u;
    tightBudget.MaxReadsPerFrame = 4u;
    tightBudget.FramesInFlight = 2u;

    VirtualMaterialResidencyManager resizeMgr(tightBudget);
    ASSERT_TRUE(resizeMgr.AdmitBundle(b1.Header));
    ASSERT_TRUE(resizeMgr.MarkTailResident(1u, 1u));
    resizeMgr.SubmitUvDemand(1u, 0.1f, 0.1f, 0.2f, 0.2f, 0u, 1.0f, 1.0f);
    const auto r1 = resizeMgr.BeginFrame(1u);
    ASSERT_FALSE(r1.empty());
    for (const auto& r : r1)
        ASSERT_TRUE(resizeMgr.CompleteUpload(r.Key, r.SlotGeneration));
    resizeMgr.EndFramePublish(1u);
    ASSERT_GT(resizeMgr.ResidentFinePageCount(), 0u);

    const uint32 layersBefore = resizeMgr.PoolPlan().PhysicalLayers;
    ASSERT_GT(layersBefore, 4u);
    ASSERT_TRUE(resizeMgr.AdmitBundle(b2.Header, pageBytes * 6ull));
    ASSERT_NE(resizeMgr.PoolPlan().PhysicalLayers, layersBefore);
    EXPECT_EQ(resizeMgr.ResidentFinePageCount(), 0u);
    EXPECT_EQ(resizeMgr.QueuedDemandCount(), 0u);
    EXPECT_FALSE(resizeMgr.IsBundleVirtualReady(1u));
}
