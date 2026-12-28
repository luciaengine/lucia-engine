#include "AssetCore/DerivedDataCache.h"

#include "Types/FlatMap.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

using GameEngine::AssetCore::DerivedDataCache;
using GameEngine::AssetCore::DerivedDataCacheConfig;
using GameEngine::AssetCore::DerivedDataKey;
using GameEngine::AssetCore::DerivedDataStatus;
using GameEngine::AssetCore::FileShareDerivedDataStore;
using GameEngine::AssetCore::HttpDerivedDataRemoteStore;
using GameEngine::AssetCore::HttpDerivedDataRequest;
using GameEngine::AssetCore::HttpDerivedDataResponse;

class ScopedTempDir
{
  public:
    explicit ScopedTempDir(const std::string& prefix)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Path = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
        std::filesystem::create_directories(m_Path);
    }

    ~ScopedTempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(m_Path, ec);
    }

    const std::filesystem::path& Path() const noexcept { return m_Path; }

  private:
    std::filesystem::path m_Path;
};

std::vector<std::uint8_t> MakePayload(std::size_t size, std::uint8_t seed)
{
    std::vector<std::uint8_t> out(size);
    for (std::size_t i = 0u; i < size; ++i)
        out[i] = static_cast<std::uint8_t>((seed + i * 17u) & 0xFFu);
    return out;
}

TEST(DerivedDataCacheTests, BuildsDeterministicKeysAndRejectsUnsafeNamespaces)
{
    const std::array<std::string_view, 2> partsA = {"ab", "c"};
    const std::array<std::string_view, 2> partsB = {"a", "bc"};
    const DerivedDataKey keyA = DerivedDataKey::FromParts("Shader_SPV", partsA);
    const DerivedDataKey keyARepeat = DerivedDataKey::FromParts("shader_spv", partsA);
    const DerivedDataKey keyB = DerivedDataKey::FromParts("shader_spv", partsB);

    EXPECT_TRUE(keyA.IsValid());
    EXPECT_EQ(keyA, keyARepeat);
    EXPECT_NE(keyA, keyB);
    EXPECT_EQ(keyA.HexDigest().size(), 64u);
    EXPECT_EQ(keyA.FnvHex().size(), 16u);
    EXPECT_TRUE(keyA.CanonicalKey().starts_with("shader_spv:"));

    EXPECT_FALSE(DerivedDataKey::FromParts("", partsA).IsValid());
    EXPECT_FALSE(DerivedDataKey::FromParts("../escape", partsA).IsValid());
    EXPECT_FALSE(DerivedDataKey::FromParts("nested/ns", partsA).IsValid());
    EXPECT_FALSE(DerivedDataKey::FromParts("bad:ns", partsA).IsValid());
}

TEST(DerivedDataCacheTests, EvictsLeastRecentlyUsedEntriesToStayWithinBudget)
{
    ScopedTempDir tempDir("ge_ddc_lru");
    // Envelope header is 24 bytes; each 60-byte payload occupies 84 bytes on disk.
    // Cap at 200 bytes so at most 2 entries fit simultaneously.
    DerivedDataCacheConfig config;
    config.LocalRoot = tempDir.Path() / "local";
    config.MaxLocalBytes = 200u;
    DerivedDataCache cache(config);

    const auto key1 = DerivedDataKey::FromParts("mesh", std::array<std::string_view, 1>{"item1"});
    const auto key2 = DerivedDataKey::FromParts("mesh", std::array<std::string_view, 1>{"item2"});
    const auto key3 = DerivedDataKey::FromParts("mesh", std::array<std::string_view, 1>{"item3"});

    ASSERT_EQ(cache.Put(key1, MakePayload(60u, 1u)), DerivedDataStatus::Ok);
    ASSERT_EQ(cache.Put(key2, MakePayload(60u, 2u)), DerivedDataStatus::Ok);

    // Touch key1 so key2 becomes the least-recently-used entry.
    const auto hit1 = cache.Get(key1);
    ASSERT_TRUE(hit1);
    EXPECT_FALSE(hit1.FromRemote);

    ASSERT_EQ(cache.Put(key3, MakePayload(60u, 3u)), DerivedDataStatus::Ok);

    EXPECT_TRUE(cache.ContainsLocal(key1));
    EXPECT_FALSE(cache.ContainsLocal(key2));
    EXPECT_TRUE(cache.ContainsLocal(key3));

    const auto metrics = cache.GetMetrics();
    EXPECT_EQ(metrics.LocalHits, 1u);
    EXPECT_EQ(metrics.Evictions, 1u);
    EXPECT_LE(metrics.CurrentLocalBytes, 200u);
    EXPECT_EQ(metrics.CurrentLocalEntryCount, 2u);
}

TEST(DerivedDataCacheTests, FallsBackToFileShareRemoteAndPopulatesLocalTier)
{
    ScopedTempDir tempDir("ge_ddc_fileshare");
    auto remote = std::make_shared<FileShareDerivedDataStore>(tempDir.Path() / "remote");

    const auto key = DerivedDataKey::FromParts("texture", std::array<std::string_view, 1>{"albedo_mip0"});
    const std::vector<std::uint8_t> payload = MakePayload(128u, 9u);

    // Producer cache uploads through to shared remote tier.
    {
        DerivedDataCacheConfig producerConfig;
        producerConfig.LocalRoot = tempDir.Path() / "producer_local";
        producerConfig.WriteThroughToRemote = true;
        DerivedDataCache producer(producerConfig, remote);
        ASSERT_EQ(producer.Put(key, payload), DerivedDataStatus::Ok);
        EXPECT_EQ(producer.GetMetrics().RemoteUploads, 1u);
        EXPECT_EQ(producer.GetMetrics().BytesUploadedRemote, payload.size());
    }

    // Consumer cache starts cold locally, misses local, hits remote, populates local, then hits local.
    DerivedDataCacheConfig consumerConfig;
    consumerConfig.LocalRoot = tempDir.Path() / "consumer_local";
    consumerConfig.ReadFromRemote = true;
    consumerConfig.PopulateLocalOnRemoteHit = true;
    DerivedDataCache consumer(consumerConfig, remote);

    const auto remoteHit = consumer.Get(key);
    ASSERT_TRUE(remoteHit);
    EXPECT_TRUE(remoteHit.FromRemote);
    EXPECT_EQ(remoteHit.Data, payload);
    EXPECT_TRUE(consumer.ContainsLocal(key));

    const auto localHit = consumer.Get(key);
    ASSERT_TRUE(localHit);
    EXPECT_FALSE(localHit.FromRemote);
    EXPECT_EQ(localHit.Data, payload);

    const auto metrics = consumer.GetMetrics();
    EXPECT_EQ(metrics.LocalMisses, 1u);
    EXPECT_EQ(metrics.RemoteHits, 1u);
    EXPECT_EQ(metrics.LocalHits, 1u);
    EXPECT_EQ(metrics.BytesReadRemote, payload.size());
    EXPECT_EQ(metrics.BytesReadLocal, payload.size());
}

TEST(DerivedDataCacheTests, HttpRemoteAdapterUsesCanonicalProtocolAndHandlesMissesAndErrors)
{
    ScopedTempDir tempDir("ge_ddc_http");
    std::mutex storeMutex;
    GameEngine::FlatMap<std::string, std::vector<std::uint8_t>> mockServer;
    std::vector<HttpDerivedDataRequest> seenRequests;
    std::atomic<bool> failRequests{false};

    auto transport = [&](const HttpDerivedDataRequest& req) -> HttpDerivedDataResponse {
        HttpDerivedDataResponse resp;
        if (failRequests.load())
        {
            resp.StatusCode = 503;
            resp.Error = "unavailable";
            return resp;
        }
        std::lock_guard<std::mutex> lock(storeMutex);
        seenRequests.push_back(req);
        if (req.Method == "PUT")
        {
            mockServer.InsertOrAssign(req.Url, req.Body);
            resp.StatusCode = 201;
            return resp;
        }
        if (req.Method == "HEAD")
        {
            resp.StatusCode = mockServer.Contains(req.Url) ? 200 : 404;
            return resp;
        }
        if (req.Method == "GET")
        {
            if (const auto* body = mockServer.Find(req.Url))
            {
                resp.StatusCode = 200;
                resp.Body = *body;
            }
            else
            {
                resp.StatusCode = 404;
            }
            return resp;
        }
        resp.StatusCode = 405;
        return resp;
    };

    auto httpRemote = std::make_shared<HttpDerivedDataRemoteStore>("https://cache.example.test/", transport, "tok123");
    const auto key = DerivedDataKey::FromParts("audio", std::array<std::string_view, 1>{"sfx_hit"});
    const auto missingKey = DerivedDataKey::FromParts("audio", std::array<std::string_view, 1>{"sfx_missing"});
    const std::vector<std::uint8_t> payload = MakePayload(64u, 77u);

    EXPECT_EQ(httpRemote->Exists(key), DerivedDataStatus::NotFound);
    EXPECT_EQ(httpRemote->Store(key, payload), DerivedDataStatus::Ok);
    EXPECT_EQ(httpRemote->Exists(key), DerivedDataStatus::Ok);

    DerivedDataCacheConfig config;
    config.LocalRoot = tempDir.Path() / "local";
    DerivedDataCache cache(config, httpRemote);

    const auto fetched = cache.Get(key);
    ASSERT_TRUE(fetched);
    EXPECT_TRUE(fetched.FromRemote);
    EXPECT_EQ(fetched.Data, payload);

    const auto missed = cache.Get(missingKey);
    EXPECT_EQ(missed.Status, DerivedDataStatus::NotFound);

    failRequests.store(true);
    const auto errored = cache.Get(DerivedDataKey::FromParts("audio", std::array<std::string_view, 1>{"sfx_err"}));
    EXPECT_EQ(errored.Status, DerivedDataStatus::RemoteError);

    const auto metrics = cache.GetMetrics();
    EXPECT_EQ(metrics.RemoteHits, 1u);
    EXPECT_EQ(metrics.RemoteMisses, 1u);
    EXPECT_EQ(metrics.RemoteErrors, 1u);

    ASSERT_FALSE(seenRequests.empty());
    bool foundAuthHeader = false;
    bool foundDigestHeader = false;
    for (const auto& [name, value] : seenRequests.front().Headers)
    {
        if (name == "Authorization" && value == "Bearer tok123")
            foundAuthHeader = true;
        if (name == "X-DDC-Digest-SHA256" && value == key.HexDigest())
            foundDigestHeader = true;
    }
    EXPECT_TRUE(foundAuthHeader);
    EXPECT_TRUE(foundDigestHeader);
    EXPECT_TRUE(httpRemote->BuildEntryUrl(key).starts_with("https://cache.example.test/v1/ddc/audio/"));
}

TEST(DerivedDataCacheTests, PurgesCorruptedLocalEntryAndRecoversFromRemote)
{
    ScopedTempDir tempDir("ge_ddc_corrupt");
    auto remote = std::make_shared<FileShareDerivedDataStore>(tempDir.Path() / "remote");
    DerivedDataCacheConfig config;
    config.LocalRoot = tempDir.Path() / "local";
    DerivedDataCache cache(config, remote);

    const auto key = DerivedDataKey::FromParts("nav", std::array<std::string_view, 1>{"tile_0_0"});
    const std::vector<std::uint8_t> payload = MakePayload(96u, 5u);
    ASSERT_EQ(cache.Put(key, payload), DerivedDataStatus::Ok);

    // Flip a byte in the local `.ddc` file so the integrity check catches it.
    bool corrupted = false;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(config.LocalRoot))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".ddc")
        {
            std::fstream file(entry.path(), std::ios::binary | std::ios::in | std::ios::out);
            file.seekg(-1, std::ios::end);
            char byte = 0;
            file.get(byte);
            file.seekp(-1, std::ios::end);
            file.put(static_cast<char>(byte ^ 0x3Cu));
            corrupted = true;
        }
    }
    ASSERT_TRUE(corrupted);

    const auto recovered = cache.Get(key);
    ASSERT_TRUE(recovered);
    EXPECT_TRUE(recovered.FromRemote);
    EXPECT_EQ(recovered.Data, payload);
    EXPECT_EQ(cache.GetMetrics().CorruptEntriesPurged, 1u);
}

TEST(DerivedDataCacheTests, SupportsAsyncDispatcherAndConcurrentAccess)
{
    ScopedTempDir tempDir("ge_ddc_async");
    DerivedDataCacheConfig config;
    config.LocalRoot = tempDir.Path() / "local";
    config.MaxLocalBytes = 1024u * 1024u;
    DerivedDataCache cache(config);

    std::atomic<int> dispatchedCount{0};
    auto inlineDispatcher = [&dispatchedCount](std::function<void()> fn) {
        dispatchedCount.fetch_add(1, std::memory_order_relaxed);
        fn();
    };

    const auto key = DerivedDataKey::FromParts("anim", std::array<std::string_view, 1>{"clip_run"});
    const std::vector<std::uint8_t> payload = MakePayload(100u, 11u);
    const auto putOp = cache.PutAsync(key, payload, inlineDispatcher);
    EXPECT_EQ(putOp->GetResult(), DerivedDataStatus::Ok);
    const auto getOp = cache.GetAsync(key, inlineDispatcher);
    ASSERT_TRUE(getOp->GetResult());
    EXPECT_EQ(getOp->GetResult().Data, payload);
    EXPECT_EQ(dispatchedCount.load(), 2);

    // Exercise concurrent Put/Get across worker threads.
    constexpr int kWorkers = 4;
    constexpr int kItemsPerWorker = 12;
    std::vector<std::thread> workers;
    workers.reserve(kWorkers);
    for (int w = 0; w < kWorkers; ++w)
    {
        workers.emplace_back([&cache, w]() {
            for (int i = 0; i < kItemsPerWorker; ++i)
            {
                const std::string id = "w" + std::to_string(w) + "_i" + std::to_string(i);
                const auto itemKey = DerivedDataKey::FromParts("concurrent", std::array<std::string_view, 1>{id});
                const auto data = MakePayload(48u, static_cast<std::uint8_t>(w * 16 + i));
                EXPECT_EQ(cache.Put(itemKey, data), DerivedDataStatus::Ok);
                const auto got = cache.Get(itemKey);
                EXPECT_TRUE(got);
                EXPECT_EQ(got.Data, data);
            }
        });
    }
    for (std::thread& worker : workers)
        worker.join();

    const auto metrics = cache.GetMetrics();
    EXPECT_EQ(metrics.LocalWrites, 1u + static_cast<std::uint64_t>(kWorkers * kItemsPerWorker));
    EXPECT_EQ(metrics.LocalHits, 1u + static_cast<std::uint64_t>(kWorkers * kItemsPerWorker));
}

} // namespace
