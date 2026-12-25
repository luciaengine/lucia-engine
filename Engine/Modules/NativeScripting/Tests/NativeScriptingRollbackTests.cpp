#include "NativeScripting/PdbPathPatcher.h"
#include "NativeScripting/PluginFaultGuard.h"
#include "NativeScripting/ReloadStateSnapshot.h"

#include <gtest/gtest.h>

#include <array>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace GameEngine::NativeScripting
{
namespace
{

// --- Helpers for constructing minimal valid PE32/PE32+ test images ---

void WriteU16LE(std::vector<uint8>& buf, std::size_t offset, uint16 value)
{
    buf[offset] = static_cast<uint8>(value & 0xFFu);
    buf[offset + 1] = static_cast<uint8>((value >> 8) & 0xFFu);
}

void WriteU32LE(std::vector<uint8>& buf, std::size_t offset, uint32 value)
{
    buf[offset] = static_cast<uint8>(value & 0xFFu);
    buf[offset + 1] = static_cast<uint8>((value >> 8) & 0xFFu);
    buf[offset + 2] = static_cast<uint8>((value >> 16) & 0xFFu);
    buf[offset + 3] = static_cast<uint8>((value >> 24) & 0xFFu);
}

std::vector<uint8> BuildSyntheticPeWithRsds(bool pe32Plus,
                                            const std::vector<std::string>& pdbPaths,
                                            uint32 age,
                                            const std::array<uint8, 16>& guid)
{
    constexpr uint32 kPeOffset = 0x80;
    constexpr uint32 kCoffSize = 20;
    const uint32 optSize = pe32Plus ? 240u : 224u;
    const uint32 sectionTableOffset = kPeOffset + 4 + kCoffSize + optSize;
    constexpr uint32 kRawSectionOffset = 0x400;
    constexpr uint32 kSectionRva = 0x1000;

    const uint32 debugDirOffset = kRawSectionOffset;
    const uint32 debugDirSize = static_cast<uint32>(pdbPaths.size()) * 28u;
    uint32 cursor = debugDirOffset + debugDirSize;

    std::vector<uint32> rsdsOffsets;
    std::vector<uint32> rsdsSizes;
    for (const std::string& path : pdbPaths)
    {
        rsdsOffsets.push_back(cursor);
        const uint32 size = 24u + static_cast<uint32>(path.size()) + 1u;
        rsdsSizes.push_back(size);
        cursor += size;
    }

    const uint32 sentinelOffset = cursor;
    constexpr uint32 kSentinelSize = 16;
    const uint32 sectionDataSize = (sentinelOffset + kSentinelSize) - kRawSectionOffset;

    std::vector<uint8> buf(sentinelOffset + kSentinelSize, 0x00);

    // DOS header.
    WriteU16LE(buf, 0, 0x5A4Du);
    WriteU32LE(buf, 0x3C, kPeOffset);

    // PE signature + COFF header.
    WriteU32LE(buf, kPeOffset, 0x00004550u);
    const std::size_t coff = kPeOffset + 4;
    WriteU16LE(buf, coff + 0, pe32Plus ? 0x8664u : 0x014Cu);
    WriteU16LE(buf, coff + 2, 1u); // NumberOfSections
    WriteU16LE(buf, coff + 16, static_cast<uint16>(optSize));

    // Optional header.
    const std::size_t opt = coff + kCoffSize;
    WriteU16LE(buf, opt + 0, pe32Plus ? 0x020Bu : 0x010Bu);
    const std::size_t numRvaOff = pe32Plus ? 108u : 92u;
    const std::size_t dataDirOff = pe32Plus ? 112u : 96u;
    WriteU32LE(buf, opt + numRvaOff, 16u);
    // Entry 6 = Debug Directory.
    WriteU32LE(buf, opt + dataDirOff + 6u * 8u, kSectionRva);
    WriteU32LE(buf, opt + dataDirOff + 6u * 8u + 4u, debugDirSize);

    // Section header (".rdata").
    std::memcpy(buf.data() + sectionTableOffset, ".rdata\0\0", 8);
    WriteU32LE(buf, sectionTableOffset + 8, sectionDataSize);
    WriteU32LE(buf, sectionTableOffset + 12, kSectionRva);
    WriteU32LE(buf, sectionTableOffset + 16, sectionDataSize);
    WriteU32LE(buf, sectionTableOffset + 20, kRawSectionOffset);

    // Debug directory entries + RSDS payloads.
    for (std::size_t i = 0; i < pdbPaths.size(); ++i)
    {
        const std::size_t entry = debugDirOffset + i * 28u;
        WriteU32LE(buf, entry + 12, 2u); // IMAGE_DEBUG_TYPE_CODEVIEW
        WriteU32LE(buf, entry + 16, rsdsSizes[i]);
        WriteU32LE(buf, entry + 20, kSectionRva + (rsdsOffsets[i] - kRawSectionOffset));
        WriteU32LE(buf, entry + 24, rsdsOffsets[i]);

        const std::size_t rec = rsdsOffsets[i];
        WriteU32LE(buf, rec + 0, kCodeViewRsdsSignature);
        std::memcpy(buf.data() + rec + 4, guid.data(), guid.size());
        WriteU32LE(buf, rec + 20, age);
        std::memcpy(buf.data() + rec + 24, pdbPaths[i].data(), pdbPaths[i].size());
        buf[rec + 24 + pdbPaths[i].size()] = 0;
    }

    // Trailing sentinel bytes that must never shift or mutate.
    for (uint32 i = 0; i < kSentinelSize; ++i)
    {
        buf[sentinelOffset + i] = static_cast<uint8>(0xA0u + i);
    }

    return buf;
}

// --- PluginFaultGuard tests ---

TEST(PluginFaultGuardTests, NormalCallableAndCppException)
{
    int value = 0;
    const FaultGuardResult okResult = InvokeWithFaultGuard([&] { value = 42; });
    EXPECT_TRUE(okResult.Ok);
    EXPECT_EQ(okResult.Kind, FaultKind::None);
    EXPECT_EQ(value, 42);

    bool destructorRan = false;
    struct ScopedFlag
    {
        bool& Flag;
        ~ScopedFlag() { Flag = true; }
    };

    const FaultGuardResult exResult = InvokeWithFaultGuard(
        [&]
        {
            ScopedFlag guard{destructorRan};
            throw std::runtime_error("guest error");
        });
    EXPECT_FALSE(exResult.Ok);
    EXPECT_EQ(exResult.Kind, FaultKind::CppException);
    EXPECT_TRUE(destructorRan);
}

#ifndef _WIN32
void SentinelPosixHandler(int) {}

TEST(PluginFaultGuardTests, TrapsPosixSignalsAndRestoresPreviousHandlers)
{
    struct sigaction sentinel{};
    sentinel.sa_handler = &SentinelPosixHandler;
    sigemptyset(&sentinel.sa_mask);
    sentinel.sa_flags = 0;

    struct sigaction originalSegv{};
    ASSERT_EQ(sigaction(SIGSEGV, &sentinel, &originalSegv), 0);

    const FaultGuardResult segvResult = InvokeWithFaultGuard([] { std::raise(SIGSEGV); });
    EXPECT_FALSE(segvResult.Ok);
    EXPECT_EQ(segvResult.Kind, FaultKind::AccessViolation);

    const FaultGuardResult busResult = InvokeWithFaultGuard([] { std::raise(SIGBUS); });
    EXPECT_FALSE(busResult.Ok);
    EXPECT_EQ(busResult.Kind, FaultKind::BusError);

    const FaultGuardResult fpeResult = InvokeWithFaultGuard([] { std::raise(SIGFPE); });
    EXPECT_FALSE(fpeResult.Ok);
    EXPECT_EQ(fpeResult.Kind, FaultKind::FloatingPointError);

    const FaultGuardResult illResult = InvokeWithFaultGuard([] { std::raise(SIGILL); });
    EXPECT_FALSE(illResult.Ok);
    EXPECT_EQ(illResult.Kind, FaultKind::IllegalInstruction);

    // Verify exact previous handler was restored cleanly.
    struct sigaction afterSegv{};
    ASSERT_EQ(sigaction(SIGSEGV, &originalSegv, &afterSegv), 0);
    EXPECT_EQ(afterSegv.sa_handler, &SentinelPosixHandler);
}

TEST(PluginFaultGuardTests, NestedGuardedInvocationsIsolateInnerFault)
{
    bool reachedAfterInner = false;
    FaultGuardResult innerResult;

    const FaultGuardResult outerResult = InvokeWithFaultGuard(
        [&]
        {
            innerResult = InvokeWithFaultGuard([] { std::raise(SIGFPE); });
            reachedAfterInner = true;
        });

    EXPECT_TRUE(outerResult.Ok);
    EXPECT_FALSE(innerResult.Ok);
    EXPECT_EQ(innerResult.Kind, FaultKind::FloatingPointError);
    EXPECT_TRUE(reachedAfterInner);
}
#endif

TEST(PluginFaultGuardTests, RollbackManagerRestoresPreviousVersionOnFault)
{
    PluginRollbackManager manager;
    uint32 reloadedVersion = 0;
    std::string reloadedPath;
    std::vector<uint8> restoredState;

    manager.SetReloadCallback(
        [&](uint32 version, const String& binaryPath)
        {
            reloadedVersion = version;
            reloadedPath = binaryPath;
            return true;
        });
    manager.SetRestoreStateCallback(
        [&](uint32 version, std::span<const uint8> state)
        {
            EXPECT_EQ(version, 1u);
            restoredState.assign(state.begin(), state.end());
            return true;
        });

    const std::vector<uint8> v1State = {1, 2, 3, 4};
    const std::vector<uint8> v2State = {9, 8, 7, 6};

    manager.RegisterKnownGoodVersion(1, "plugin_v1.dll", v1State);
    manager.PromoteVersion(2, "plugin_v2.dll", v2State);
    EXPECT_EQ(manager.ActiveVersion(), 2u);
    EXPECT_TRUE(manager.HasPreviousVersion());

    const FaultGuardResult faultRes = manager.InvokeGuarded([] { throw std::runtime_error("boom"); });
    EXPECT_FALSE(faultRes.Ok);
    EXPECT_EQ(faultRes.Kind, FaultKind::CppException);
    EXPECT_EQ(faultRes.FallbackVersion, 1u);

    EXPECT_EQ(reloadedVersion, 1u);
    EXPECT_EQ(reloadedPath, "plugin_v1.dll");
    EXPECT_EQ(restoredState, v1State);
    EXPECT_EQ(manager.ActiveVersion(), 1u);
    EXPECT_FALSE(manager.HasPreviousVersion());
    EXPECT_EQ(manager.FaultCount(), 1u);
    EXPECT_EQ(manager.RollbackCount(), 1u);

    // Faulting again with no previous slot must not loop or invent a fallback version.
    const FaultGuardResult secondFault = manager.InvokeGuarded([] { throw std::runtime_error("again"); });
    EXPECT_FALSE(secondFault.Ok);
    EXPECT_EQ(secondFault.FallbackVersion, 0u);
    EXPECT_EQ(manager.RollbackCount(), 1u);
}

TEST(PluginFaultGuardTests, RollbackManagerPreservesStateWhenReloadCallbackFails)
{
    PluginRollbackManager manager;
    manager.SetReloadCallback([](uint32, const String&) { return false; });

    manager.RegisterKnownGoodVersion(1, "v1.dll");
    manager.PromoteVersion(2, "v2.dll");

    const FaultGuardResult res = manager.InvokeGuarded([] { throw std::runtime_error("fail"); });
    EXPECT_FALSE(res.Ok);
    EXPECT_EQ(res.FallbackVersion, 0u);
    EXPECT_EQ(manager.ActiveVersion(), 2u);
    EXPECT_TRUE(manager.HasPreviousVersion());
}

// --- ReloadStateSnapshot tests ---

TEST(ReloadStateSnapshotTests, CapturesRestoresAndMaintainsRollbackSlot)
{
    std::array<uint8, 8> dataSection = {10, 20, 30, 40, 50, 60, 70, 80};
    std::array<uint8, 4> bssSection = {0, 1, 2, 3};

    const std::array<StateCaptureSection, 2> captureV1 = {{
        {{".data", 0x1000, dataSection.size(), 8, false}, dataSection.data()},
        {{".bss", 0x2000, bssSection.size(), 4, true}, bssSection.data()},
    }};

    ReloadStateSnapshot snapshot;
    ASSERT_EQ(snapshot.Capture(1, 7, captureV1), SnapshotResult::Ok);
    EXPECT_TRUE(snapshot.HasPrimary());
    EXPECT_FALSE(snapshot.HasRollback());

    // Mutate live state and capture v2 — v1 automatically shifts to rollback slot.
    dataSection = {1, 2, 3, 4, 5, 6, 7, 8};
    bssSection = {9, 8, 7, 6};
    ASSERT_EQ(snapshot.Capture(2, 7, captureV1), SnapshotResult::Ok);
    EXPECT_TRUE(snapshot.HasRollback());
    EXPECT_EQ(snapshot.Primary().Version, 2u);
    EXPECT_EQ(snapshot.Rollback().Version, 1u);

    // Corrupt live sections and restore primary (v2).
    dataSection.fill(0xFF);
    bssSection.fill(0xEE);
    const std::array<StateRestoreSection, 2> restoreTargets = {{
        {{".data", 0x1000, dataSection.size(), 8, false}, dataSection.data()},
        {{".bss", 0x2000, bssSection.size(), 4, true}, bssSection.data()},
    }};
    ASSERT_EQ(snapshot.RestorePrimary(7, restoreTargets), SnapshotResult::Ok);
    EXPECT_EQ(dataSection[0], 1u);
    EXPECT_EQ(bssSection[0], 9u);

    // Restore secondary rollback slot (v1).
    ASSERT_EQ(snapshot.RestoreRollback(7, restoreTargets), SnapshotResult::Ok);
    EXPECT_EQ(dataSection[0], 10u);
    EXPECT_EQ(bssSection[3], 3u);

    // Swap slots and verify versions flipped.
    snapshot.SwapSlots();
    EXPECT_EQ(snapshot.Primary().Version, 1u);
    EXPECT_EQ(snapshot.Rollback().Version, 2u);

    // Zero-init only clears .bss when requested.
    ReloadStateSnapshot::ZeroInitializeSections(restoreTargets, true);
    EXPECT_EQ(dataSection[0], 10u);
    EXPECT_EQ(bssSection, (std::array<uint8, 4>{0, 0, 0, 0}));
}

TEST(ReloadStateSnapshotTests, RejectsIncompatibleLayouts)
{
    std::array<uint8, 8> data = {1, 2, 3, 4, 5, 6, 7, 8};
    const std::array<StateCaptureSection, 1> capture = {{
        {{".data", 0x1000, data.size(), 8, false}, data.data()},
    }};

    ReloadStateSnapshot snapshot;
    ASSERT_EQ(snapshot.Capture(1, 3, capture), SnapshotResult::Ok);

    std::array<uint8, 8> same = {};
    std::array<uint8, 16> larger = {};

    const std::array<StateRestoreSection, 1> badSchema = {{
        {{".data", 0x1000, same.size(), 8, false}, same.data()},
    }};
    EXPECT_EQ(snapshot.RestorePrimary(4, badSchema), SnapshotResult::SchemaVersionMismatch);

    const std::array<StateRestoreSection, 1> badName = {{
        {{".other", 0x1000, same.size(), 8, false}, same.data()},
    }};
    EXPECT_EQ(snapshot.RestorePrimary(3, badName), SnapshotResult::SectionNameMismatch);

    const std::array<StateRestoreSection, 1> badSize = {{
        {{".data", 0x1000, larger.size(), 8, false}, larger.data()},
    }};
    EXPECT_EQ(snapshot.RestorePrimary(3, badSize), SnapshotResult::SizeMismatch);

    const std::array<StateRestoreSection, 1> badAlign = {{
        {{".data", 0x1000, same.size(), 16, false}, same.data()},
    }};
    EXPECT_EQ(snapshot.RestorePrimary(3, badAlign), SnapshotResult::AlignmentMismatch);

    const std::array<StateRestoreSection, 1> badOffsetHash = {{
        {{".data", 0x9000, same.size(), 8, false}, same.data()},
    }};
    EXPECT_EQ(snapshot.RestorePrimary(3, badOffsetHash), SnapshotResult::SchemaHashMismatch);

    const std::array<StateRestoreSection, 2> badCount = {{
        {{".data", 0x1000, same.size(), 8, false}, same.data()},
        {{".bss", 0x2000, same.size(), 8, true}, same.data()},
    }};
    EXPECT_EQ(snapshot.RestorePrimary(3, badCount), SnapshotResult::SectionCountMismatch);
}

// --- PdbPathPatcher tests ---

TEST(PdbPathPatcherTests, InspectsAndPatchesPe32AndPe32PlusInPlace)
{
    const std::array<uint8, 16> guid = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
                                        0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xF0, 0x01};
    const std::string originalPath = "C:\\Build\\UserModule_v0001.pdb";
    const std::string shorterPath = "C:\\Build\\Mod_v2.pdb";
    const std::string exactFitPath = "C:\\Build\\UserModule_v0009.pdb";

    for (bool pe32Plus : {false, true})
    {
        std::vector<uint8> image = BuildSyntheticPeWithRsds(pe32Plus, {originalPath}, 7u, guid);
        const std::size_t originalSize = image.size();
        const std::vector<uint8> sentinelBefore(image.end() - 16, image.end());

        const CodeViewPdbInfo info = InspectCodeViewPdbInfo(image);
        ASSERT_TRUE(info.Found);
        EXPECT_EQ(info.Status, PdbPatchStatus::Ok);
        EXPECT_EQ(info.Age, 7u);
        EXPECT_EQ(info.Guid, guid);
        EXPECT_EQ(info.CurrentPath, originalPath);
        EXPECT_EQ(info.SlotCapacity, originalPath.size());

        // Shorter replacement zero-fills trailing bytes without shifting offsets.
        const PdbPatchResult patch1 = PatchPdbPathInBuffer(image, shorterPath);
        ASSERT_TRUE(patch1.Ok()) << patch1.Message;
        EXPECT_EQ(patch1.PatchedRecordCount, 1u);
        EXPECT_EQ(patch1.PreviousPath, originalPath);
        EXPECT_EQ(patch1.NewPath, shorterPath);
        EXPECT_EQ(image.size(), originalSize);

        for (std::size_t i = shorterPath.size(); i <= originalPath.size(); ++i)
        {
            EXPECT_EQ(image[info.PathOffset + i], 0u);
        }

        const CodeViewPdbInfo after1 = InspectCodeViewPdbInfo(image);
        ASSERT_TRUE(after1.Found);
        EXPECT_EQ(after1.CurrentPath, shorterPath);
        EXPECT_EQ(after1.Guid, guid);
        EXPECT_EQ(after1.Age, 7u);

        // Exact-fit replacement succeeds cleanly.
        const PdbPatchResult patch2 = PatchPdbPathInBuffer(image, exactFitPath);
        ASSERT_TRUE(patch2.Ok());
        EXPECT_EQ(InspectCodeViewPdbInfo(image).CurrentPath, exactFitPath);

        // Trailing sentinel bytes never moved or mutated.
        const std::vector<uint8> sentinelAfter(image.end() - 16, image.end());
        EXPECT_EQ(sentinelBefore, sentinelAfter);
    }
}

TEST(PdbPathPatcherTests, RejectsOversizedReplacementAtomicallyAcrossMultipleRecords)
{
    const std::array<uint8, 16> guid{};
    std::vector<uint8> image = BuildSyntheticPeWithRsds(true, {"long_module_name_v1.pdb", "short.pdb"}, 1u, guid);
    const std::vector<uint8> before = image;

    const PdbPatchResult fail = PatchPdbPathInBuffer(image, "medium_v2.pdb");
    EXPECT_FALSE(fail.Ok());
    EXPECT_EQ(fail.Status, PdbPatchStatus::ReplacementPathTooLong);
    // Neither record may be mutated when validation fails on the second record.
    EXPECT_EQ(image, before);
}

TEST(PdbPathPatcherTests, HandlesMalformedImagesAndFileRoundTrip)
{
    std::vector<uint8> tiny(16, 0);
    EXPECT_EQ(InspectCodeViewPdbInfo(tiny).Status, PdbPatchStatus::BufferTooSmall);

    std::vector<uint8> badDos(128, 0);
    EXPECT_EQ(InspectCodeViewPdbInfo(badDos).Status, PdbPatchStatus::InvalidDosSignature);

    const std::array<uint8, 16> guid{};
    std::vector<uint8> image = BuildSyntheticPeWithRsds(true, {"GameScript_0001.pdb"}, 3u, guid);
    EXPECT_EQ(PatchPdbPathInBuffer(image, "").Status, PdbPatchStatus::ReplacementPathEmpty);

    const std::filesystem::path tempPath =
        std::filesystem::temp_directory_path() / "lucia_pdb_patcher_test.dll";
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    }

    const PdbPatchResult filePatch = PatchPdbPathInFile(tempPath, "GameScript_0002.pdb");
    EXPECT_TRUE(filePatch.Ok());
    EXPECT_EQ(filePatch.PreviousPath, "GameScript_0001.pdb");

    std::vector<uint8> readBack;
    {
        std::ifstream in(tempPath, std::ios::binary | std::ios::ate);
        ASSERT_TRUE(in.is_open());
        const std::streamsize size = in.tellg();
        readBack.resize(static_cast<std::size_t>(size));
        in.seekg(0, std::ios::beg);
        in.read(reinterpret_cast<char*>(readBack.data()), size);
    }
    std::error_code ec;
    std::filesystem::remove(tempPath, ec);

    EXPECT_EQ(InspectCodeViewPdbInfo(readBack).CurrentPath, "GameScript_0002.pdb");
}

} // namespace
} // namespace GameEngine::NativeScripting
