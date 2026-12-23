// The .shaderpkg container is read from disk by the engine, the ShaderReflect
// tool and (through that tool) the web cook, so a truncated, aliased or
// otherwise impossible file must be refused before any chunk is handed out.
#include <gtest/gtest.h>

#include "Rendering/ShaderCache/ShaderPackageContainer.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/HotReloadIntegration.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace GameEngine::Rendering;

namespace
{

constexpr size_t kHeaderSize = 16;
constexpr size_t kRecordSize = 40;
constexpr size_t kRecordOffsetField = 24;
constexpr size_t kRecordSizeField = 32;

std::vector<uint8_t> Bytes(const std::string& text)
{
    return std::vector<uint8_t>(text.begin(), text.end());
}

void PutU64(std::vector<uint8_t>& data, size_t at, uint64_t value)
{
    std::memcpy(data.data() + at, &value, sizeof(value));
}

void PutU32(std::vector<uint8_t>& data, size_t at, uint32_t value)
{
    std::memcpy(data.data() + at, &value, sizeof(value));
}

uint64_t GetU64(const std::vector<uint8_t>& data, size_t at)
{
    uint64_t value = 0;
    std::memcpy(&value, data.data() + at, sizeof(value));
    return value;
}

class ShaderPackageContainerTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        const std::vector<ShaderPackageChunkSource> chunks = {
            {"meta-bin", m_Meta},
            {"cs-wgsl", m_Wgsl},
        };
        std::string error;
        ASSERT_TRUE(WriteShaderPackageContainer(chunks, m_Valid, &error)) << error;
    }

    bool Reads(const std::vector<uint8_t>& data)
    {
        std::vector<ShaderPackageChunkView> chunks;
        std::string error;
        const ShaderPackageReadResult result = ReadShaderPackageContainer(data, chunks, &error);
        const bool ok = result == ShaderPackageReadResult::Read;
        EXPECT_EQ(ok, error.empty()) << "a refusal must say why, and success must not";
        EXPECT_NE(result, ShaderPackageReadResult::UnsupportedVersion)
            << "only a changed version word may read as another version: " << error;
        return ok;
    }

    // The second chunk's table entry, where the span tests aim.
    static size_t SecondRecord() { return kHeaderSize + kRecordSize; }

    const std::vector<uint8_t> m_Meta = Bytes("meta payload");
    const std::vector<uint8_t> m_Wgsl = Bytes("@compute fn main() {}");
    std::vector<uint8_t> m_Valid;
};

TEST_F(ShaderPackageContainerTest, RoundTripsNamesTypesAndBytesInOrder)
{
    std::vector<ShaderPackageChunkView> chunks;
    std::string error;
    ASSERT_EQ(ReadShaderPackageContainer(m_Valid, chunks, &error), ShaderPackageReadResult::Read) << error;
    ASSERT_EQ(chunks.size(), 2u);
    EXPECT_EQ(chunks[0].Name, "meta-bin");
    EXPECT_EQ(chunks[0].Type, 0u);
    EXPECT_EQ(std::vector<uint8_t>(chunks[0].Bytes.begin(), chunks[0].Bytes.end()), m_Meta);
    EXPECT_EQ(chunks[1].Name, "cs-wgsl");
    EXPECT_EQ(chunks[1].Type, 3u);
    EXPECT_EQ(std::vector<uint8_t>(chunks[1].Bytes.begin(), chunks[1].Bytes.end()), m_Wgsl);
}

TEST_F(ShaderPackageContainerTest, TheSameChunksAlwaysWriteTheSameBytes)
{
    const std::vector<ShaderPackageChunkSource> chunks = {{"meta-bin", m_Meta}, {"cs-wgsl", m_Wgsl}};
    std::vector<uint8_t> again;
    ASSERT_TRUE(WriteShaderPackageContainer(chunks, again, nullptr));
    EXPECT_EQ(again, m_Valid) << "table padding or layout is not deterministic";
}

TEST_F(ShaderPackageContainerTest, EveryTruncatedPrefixIsRefused)
{
    for (size_t length = 0; length < m_Valid.size(); ++length)
        EXPECT_FALSE(Reads(std::vector<uint8_t>(m_Valid.begin(), m_Valid.begin() + length)))
            << "a " << length << "-byte prefix read as a whole package";
}

TEST_F(ShaderPackageContainerTest, ImpossiblePayloadSpansAreRefused)
{
    const struct
    {
        uint64_t Offset;
        uint64_t Size;
    } spans[] = {{~uint64_t{0} - 1, 3}, {m_Valid.size(), 1}, {0, ~uint64_t{0}}};
    for (const auto& span : spans)
    {
        std::vector<uint8_t> data = m_Valid;
        PutU64(data, SecondRecord() + kRecordOffsetField, span.Offset);
        PutU64(data, SecondRecord() + kRecordSizeField, span.Size);
        EXPECT_FALSE(Reads(data)) << "offset " << span.Offset << " size " << span.Size;
    }
}

TEST_F(ShaderPackageContainerTest, ChunksCannotAliasTheTableOrAnotherPayload)
{
    const uint64_t metaOffset = GetU64(m_Valid, kHeaderSize + kRecordOffsetField);
    const uint64_t metaSize = GetU64(m_Valid, kHeaderSize + kRecordSizeField);
    const struct
    {
        uint64_t Offset;
        uint64_t Size;
    } spans[] = {{0, 16}, {metaOffset, metaSize}};
    for (const auto& span : spans)
    {
        std::vector<uint8_t> data = m_Valid;
        PutU64(data, SecondRecord() + kRecordOffsetField, span.Offset);
        PutU64(data, SecondRecord() + kRecordSizeField, span.Size);
        EXPECT_FALSE(Reads(data)) << "offset " << span.Offset << " size " << span.Size;
    }
}

TEST_F(ShaderPackageContainerTest, AnImpossibleChunkCountIsRefused)
{
    std::vector<uint8_t> data = m_Valid;
    PutU32(data, 12, 0xFFFFFFFFu);
    EXPECT_FALSE(Reads(data));
}

TEST_F(ShaderPackageContainerTest, VersionOneReportsOnlyTheFormatMismatch)
{
    std::vector<uint8_t> data = m_Valid;
    PutU32(data, 8, 1u);
    std::vector<ShaderPackageChunkView> chunks;
    std::string error;
    EXPECT_EQ(ReadShaderPackageContainer(data, chunks, &error), ShaderPackageReadResult::UnsupportedVersion);
    EXPECT_EQ(error, "Unsupported shaderpkg version 1; this build reads version " +
                         std::to_string(kShaderPackageVersion) + ".");
    EXPECT_TRUE(chunks.empty());
}

TEST_F(ShaderPackageContainerTest, TheWriterRefusesNamesNoReaderWouldKnow)
{
    const std::vector<uint8_t> payload = Bytes("x");
    const std::vector<std::vector<ShaderPackageChunkSource>> refused = {
        {{"", payload}},
        {{"not-a-chunk", payload}},
        {{"a-very-long-stage-spv", payload}},
        {{"vs-spv", payload}, {"vs-spv", payload}},
    };
    for (const auto& chunks : refused)
    {
        std::vector<uint8_t> out;
        std::string error;
        EXPECT_FALSE(WriteShaderPackageContainer(chunks, out, &error)) << chunks.front().Name;
        EXPECT_FALSE(error.empty());
    }
}

class ShaderPackageIOCacheTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        m_Dir = std::filesystem::temp_directory_path() /
                ("ge_shaderpkg_cache_test_" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(m_Dir);
        InvalidateShaderPackageCache();
        ResetShaderPackageCacheStats();
    }

    void TearDown() override
    {
        InvalidateShaderPackageCache();
        std::error_code ec;
        std::filesystem::remove_all(m_Dir, ec);
    }

    std::filesystem::path WriteComputePkg(const std::string& filename,
                                          const std::vector<uint8_t>& spirv,
                                          const std::vector<uint8_t>& wgsl = {})
    {
        const auto path = m_Dir / filename;
        ShaderMeta meta{};
        meta.Version = 1;
        std::unordered_map<std::string, std::vector<uint8_t>> spv{{"cs", spirv}};
        std::unordered_map<std::string, std::vector<uint8_t>> wgslMap;
        if (!wgsl.empty())
            wgslMap["cs"] = wgsl;
        std::string error;
        EXPECT_TRUE(SaveShaderPkg(path, meta, spv, std::nullopt, &error, wgslMap)) << error;
        return path;
    }

    std::filesystem::path m_Dir;
};

TEST_F(ShaderPackageIOCacheTest, RepeatedLoadsAndComputeStageBytesHitInMemoryCache)
{
    const std::vector<uint8_t> spirv = {0x03, 0x02, 0x23, 0x07, 0x11, 0x22, 0x33, 0x44};
    const std::vector<uint8_t> wgsl = Bytes("@compute fn main() {}");
    const auto pkgPath = WriteComputePkg("cached_compute.shaderpkg", spirv, wgsl);

    ResetShaderPackageCacheStats();

    ShaderPackage pkg1{};
    std::string err;
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::SpirV, pkg1, &err)) << err;
    EXPECT_EQ(pkg1.stageBytes.at("cs"), spirv);

    const auto afterFirst = GetShaderPackageCacheStats();
    EXPECT_EQ(afterFirst.DiskReads, 1u);
    EXPECT_EQ(afterFirst.PackageMisses, 1u);
    EXPECT_EQ(afterFirst.PackageHits, 0u);

    // Second LoadShaderPkg and LoadComputeStageBytes for the same path + kind must hit in memory.
    ShaderPackage pkg2{};
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::SpirV, pkg2, &err)) << err;
    EXPECT_EQ(pkg2.stageBytes.at("cs"), spirv);

    const std::vector<uint8_t> csBytes =
        LoadComputeStageBytes(pkgPath.string().c_str(), ShaderSourceKind::SpirV, nullptr, &err);
    EXPECT_EQ(csBytes, spirv) << err;

    const auto afterHits = GetShaderPackageCacheStats();
    EXPECT_EQ(afterHits.DiskReads, 1u);
    EXPECT_EQ(afterHits.PackageHits, 2u);
    EXPECT_GE(afterHits.PathHits, 2u);

    // Different ShaderSourceKind keys separately and serves WGSL bytes.
    ShaderPackage wgslPkg{};
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::Wgsl, wgslPkg, &err)) << err;
    EXPECT_EQ(wgslPkg.stageBytes.at("cs"), wgsl);
    const auto afterWgsl = GetShaderPackageCacheStats();
    EXPECT_EQ(afterWgsl.DiskReads, 2u);
    EXPECT_EQ(afterWgsl.CachedPackages, 2u);
}

TEST_F(ShaderPackageIOCacheTest, InvalidatesOnFileChangeSaveAndHotReload)
{
    const std::vector<uint8_t> v1 = {1, 2, 3, 4};
    const std::vector<uint8_t> v2 = {5, 6, 7, 8, 9, 10, 11, 12};
    const auto pkgPath = WriteComputePkg("mutated.shaderpkg", v1);

    ResetShaderPackageCacheStats();
    ShaderPackage pkg{};
    std::string err;
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::SpirV, pkg, &err)) << err;
    EXPECT_EQ(pkg.stageBytes.at("cs"), v1);
    EXPECT_EQ(GetShaderPackageCacheStats().DiskReads, 1u);

    // Overwriting via SaveShaderPkg invalidates the cached entry immediately.
    WriteComputePkg("mutated.shaderpkg", v2);
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::SpirV, pkg, &err)) << err;
    EXPECT_EQ(pkg.stageBytes.at("cs"), v2);
    EXPECT_EQ(GetShaderPackageCacheStats().DiskReads, 2u);

    // Direct mtime bump on disk invalidates the cached entry on next load.
    const auto bumpedTime = std::filesystem::last_write_time(pkgPath) + std::chrono::seconds(5);
    std::filesystem::last_write_time(pkgPath, bumpedTime);
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::SpirV, pkg, &err)) << err;
    const auto afterMtime = GetShaderPackageCacheStats();
    EXPECT_EQ(afterMtime.DiskReads, 3u);
    EXPECT_GE(afterMtime.Evictions, 1u);

    // Hot-reload source notification drops the cache.
    NotifyShaderSourcesChanged();
    ASSERT_TRUE(LoadShaderPkg(pkgPath.string(), ShaderSourceKind::SpirV, pkg, &err)) << err;
    EXPECT_EQ(GetShaderPackageCacheStats().DiskReads, 4u);
}

TEST_F(ShaderPackageIOCacheTest, ConcurrentReadsAreThreadSafeAndShareCache)
{
    const std::vector<uint8_t> spirv = {0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04};
    const auto pkgPath = WriteComputePkg("concurrent.shaderpkg", spirv);
    ResetShaderPackageCacheStats();

    constexpr int kThreads = 8;
    constexpr int kIterations = 32;
    std::atomic<int> failures{0};
    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t)
    {
        workers.emplace_back([&, t]() {
            for (int i = 0; i < kIterations; ++i)
            {
                std::string err;
                if (((t + i) & 1) == 0)
                {
                    const auto shared = LoadShaderPkgShared(pkgPath.string(), ShaderSourceKind::SpirV, &err);
                    if (!shared || shared->stageBytes.at("cs") != spirv)
                        failures.fetch_add(1, std::memory_order_relaxed);
                }
                else
                {
                    const auto cs = LoadComputeStageBytes(pkgPath.string().c_str(), ShaderSourceKind::SpirV, nullptr, &err);
                    if (cs != spirv)
                        failures.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& w : workers)
        w.join();

    EXPECT_EQ(failures.load(), 0);
    const auto stats = GetShaderPackageCacheStats();
    EXPECT_GE(stats.PackageHits, static_cast<uint64_t>(kThreads * kIterations - kThreads));
    EXPECT_LE(stats.DiskReads, static_cast<uint64_t>(kThreads));
}

} // namespace
