#include "AssetCore/SessionDiskCache.h"

#include "TestTempDir.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <vector>

namespace GameEngine::AssetCore
{
namespace
{

TEST(SessionDiskCacheTests, PersistsAcrossReopenAndInvalidatesOnFingerprintChanges)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("session_disk_cache_fp"));
    const std::filesystem::path dir = temp.Path();

    int buildCount = 0;
    auto builder = [&](std::vector<uint8>& out) {
        ++buildCount;
        out = {1u, 2u, 3u, 4u, 5u};
        return true;
    };

    {
        SessionDiskCache cache = SessionDiskCache::Open(dir, 100u, 1024u * 1024u);
        std::vector<uint8> data;
        bool hit = false;
        ASSERT_TRUE(cache.FetchOrBuild("bake_a", 11u, builder, data, &hit));
        EXPECT_FALSE(hit);
        EXPECT_EQ(buildCount, 1);

        ASSERT_TRUE(cache.FetchOrBuild("bake_a", 11u, builder, data, &hit));
        EXPECT_TRUE(hit);
        EXPECT_EQ(buildCount, 1);
    }

    // Reopen with same base fingerprint -> cache hit.
    {
        SessionDiskCache cache = SessionDiskCache::Open(dir, 100u, 1024u * 1024u);
        std::vector<uint8> data;
        bool hit = false;
        ASSERT_TRUE(cache.FetchOrBuild("bake_a", 11u, builder, data, &hit));
        EXPECT_TRUE(hit);
        EXPECT_EQ(buildCount, 1);

        // Input fingerprint change rebuilds this entry only.
        ASSERT_TRUE(cache.FetchOrBuild("bake_a", 22u, builder, data, &hit));
        EXPECT_FALSE(hit);
        EXPECT_EQ(buildCount, 2);
    }

    // Base fingerprint change purges prior epoch entries.
    {
        SessionDiskCache cache = SessionDiskCache::Open(dir, 200u, 1024u * 1024u);
        EXPECT_EQ(cache.EntryCount(), 0u);
    }
}

TEST(SessionDiskCacheTests, RebuildsCorruptEntryAndProtectsCurrentSessionFromEviction)
{
    const TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("session_disk_cache_lru"));
    const std::filesystem::path dir = temp.Path();

    {
        SessionDiskCache cache = SessionDiskCache::Open(dir, 1u, 4096u);
        std::vector<uint8> out;
        ASSERT_TRUE(cache.FetchOrBuild("cold", 1u, [](std::vector<uint8>& b) {
            b.assign(64u, 0x11u);
            return true;
        }, out));
    }

    // Corrupt "cold.cache" payload byte.
    const std::filesystem::path coldPath = dir / "cold.cache";
    if (FILE* fp = std::fopen(coldPath.string().c_str(), "r+b"))
    {
        std::fseek(fp, -1, SEEK_END);
        const uint8 bad = 0xFFu;
        std::fwrite(&bad, 1u, 1u, fp);
        std::fclose(fp);
    }

    // Reopen with tight byte budget: cold entry from prior session can be evicted while hot survives.
    {
        SessionDiskCache cache = SessionDiskCache::Open(dir, 1u, 120u);
        std::vector<uint8> out;
        bool hit = true;
        ASSERT_TRUE(cache.FetchOrBuild("hot", 2u, [](std::vector<uint8>& b) {
            b.assign(80u, 0x22u);
            return true;
        }, out, &hit));
        EXPECT_FALSE(hit);

        // Cold entry was either evicted or fails checksum and rebuilds cleanly.
        bool coldHit = true;
        ASSERT_TRUE(cache.FetchOrBuild("cold", 1u, [](std::vector<uint8>& b) {
            b.assign(64u, 0x33u);
            return true;
        }, out, &coldHit));
        EXPECT_FALSE(coldHit);
        EXPECT_EQ(out[0], 0x33u);
    }
}

TEST(SessionDiskCacheTests, SteadyVerifyGateDispatchesInlineWhenEnabled)
{
    int syncRuns = 0;
    int asyncRuns = 0;

    SteadyVerifyGate::SetOverrideForTesting(true);
    SteadyVerifyGate::Dispatch([&]() { ++syncRuns; }, [&](auto&&) { ++asyncRuns; });
    EXPECT_EQ(syncRuns, 1);
    EXPECT_EQ(asyncRuns, 0);

    SteadyVerifyGate::SetOverrideForTesting(false);
    SteadyVerifyGate::Dispatch([&]() { ++syncRuns; }, [&](auto&&) { ++asyncRuns; });
    EXPECT_EQ(syncRuns, 1);
    EXPECT_EQ(asyncRuns, 1);

    SteadyVerifyGate::SetOverrideForTesting(std::nullopt);
}

} // namespace
} // namespace GameEngine::AssetCore
