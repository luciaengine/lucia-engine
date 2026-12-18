// Unit tests for progressive HTTP Range streaming: Range/Content-Range protocol formatting,
// gap/batch-capped coalescing, LRU eviction + 200 OK slicing, and file-backed range reads.
#include <gtest/gtest.h>

#include "FileSystem/HttpRangeReader.h"
#include "TestTempDir.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::FileSystem;

namespace
{

class MockHttpRangeTransport final : public IHttpRangeTransport
{
  public:
    std::vector<uint8> Backing;
    bool Force200FullBody = false;
    uint64 MaxResponseBytes = UINT64_MAX;
    std::vector<HttpRangeRequest> RecordedFetches;

    HttpRangeResponse FetchRange(const std::string& /*url*/, uint64 offset, uint64 bytes) override
    {
        RecordedFetches.push_back({offset, bytes});
        HttpRangeResponse resp{};
        resp.TotalSize = Backing.size();
        if (Force200FullBody)
        {
            resp.Status = HttpRangeResultStatus::Complete;
            resp.HttpStatus = 200;
            resp.Bytes = ByteBuffer::CopyOf(Backing);
            return resp;
        }
        if (offset >= Backing.size())
        {
            resp.Status = HttpRangeResultStatus::OutOfRange;
            resp.HttpStatus = 416;
            resp.Error = "Past EOF";
            return resp;
        }
        const uint64 count = std::min<uint64>({bytes, Backing.size() - offset, MaxResponseBytes});
        resp.Status = HttpRangeResultStatus::Complete;
        resp.HttpStatus = 206;
        resp.Bytes = ByteBuffer::CopyOf(
            std::span<const uint8>(Backing.data() + offset, static_cast<std::size_t>(count)));
        return resp;
    }
};

TEST(HttpRangeReaderTests, RangeHeaderFormatAndContentRangeParsing)
{
    EXPECT_EQ(FormatHttpRangeHeader(0, 1024), "bytes=0-1023");
    EXPECT_EQ(FormatHttpRangeHeader(4096, 1), "bytes=4096-4096");

    uint64 start = 0, end = 0, total = 0;
    ASSERT_TRUE(ParseContentRangeHeader("bytes 100-199/1000", start, end, total));
    EXPECT_EQ(start, 100u);
    EXPECT_EQ(end, 199u);
    EXPECT_EQ(total, 1000u);

    ASSERT_TRUE(ParseContentRangeHeader("BYTES 0-63/*", start, end, total));
    EXPECT_EQ(start, 0u);
    EXPECT_EQ(end, 63u);
    EXPECT_EQ(total, 0u);

    EXPECT_FALSE(ParseContentRangeHeader("bytes 200-100/1000", start, end, total));
    EXPECT_FALSE(ParseContentRangeHeader("bytes 0-1000/1000", start, end, total));
    EXPECT_FALSE(ParseContentRangeHeader("items 0-10/100", start, end, total));

    ASSERT_TRUE(ParseContentRangeUnsatisfiable("bytes */4096", total));
    EXPECT_EQ(total, 4096u);
    EXPECT_FALSE(ParseContentRangeUnsatisfiable("bytes 0-10/4096", total));
}

TEST(HttpRangeReaderTests, CoalesceMergesAdjacentAndSplitsDistantOrOversizedRanges)
{
    const std::vector<HttpRangeRequest> requests = {
        {1000, 200},  // idx 0 -> merged batch 1 [1000, 1900) (gap from 1200 to 1500 is 300 <= 512)
        {1500, 400},  // idx 1 -> merged batch 1
        {1100, 150},  // idx 2 -> overlapping, merged batch 1
        {5000, 300},  // idx 3 -> distant gap > 512 -> batch 2
        {5400, 700},  // idx 4 -> combined span 1100 > maxBatchBytes(900) -> batch 3
    };

    const std::vector<CoalescedHttpRange> batches =
        CoalesceHttpRanges(requests, /*maxGapBytes=*/512ull, /*maxBatchBytes=*/900ull);
    ASSERT_EQ(batches.size(), 3u);

    EXPECT_EQ(batches[0].Offset, 1000u);
    EXPECT_EQ(batches[0].Bytes, 900u);
    EXPECT_EQ(batches[0].RequestIndices.size(), 3u);

    EXPECT_EQ(batches[1].Offset, 5000u);
    EXPECT_EQ(batches[1].Bytes, 300u);

    EXPECT_EQ(batches[2].Offset, 5400u);
    EXPECT_EQ(batches[2].Bytes, 700u);
}

TEST(HttpRangeReaderTests, ProgressiveReaderCachesEvictsLruHandles200FallbackAnd416)
{
    auto transport = std::make_shared<MockHttpRangeTransport>();
    transport->Backing.resize(128u);
    for (size_t i = 0; i < transport->Backing.size(); ++i)
        transport->Backing[i] = static_cast<uint8>((i * 7u + 3u) & 0xFFu);

    // Budget = 48 bytes -> holds at most 3 x 16-byte chunks before LRU evicts.
    ProgressiveHttpRangeReader reader("https://example.invalid/scene.gclod", transport, /*cacheBudgetBytes=*/48ull);

    auto r0 = reader.ReadRange(0, 16);
    ASSERT_EQ(r0.Status, HttpRangeResultStatus::Complete);
    EXPECT_EQ(r0.Bytes.Size(), 16u);
    EXPECT_EQ(reader.TransportFetches(), 1u);

    // Sub-range inside cached chunk 0 -> 0 extra transport fetches.
    auto r0Sub = reader.ReadRange(4, 8);
    ASSERT_EQ(r0Sub.Status, HttpRangeResultStatus::Complete);
    EXPECT_EQ(r0Sub.Bytes.Size(), 8u);
    EXPECT_EQ(r0Sub.Bytes.Data()[0], transport->Backing[4]);
    EXPECT_EQ(reader.TransportFetches(), 1u);
    EXPECT_EQ(reader.CacheHits(), 1u);

    // Fill cache beyond budget (evicting chunk 0).
    ASSERT_EQ(reader.ReadRange(16, 16).Status, HttpRangeResultStatus::Complete);
    ASSERT_EQ(reader.ReadRange(32, 16).Status, HttpRangeResultStatus::Complete);
    ASSERT_EQ(reader.ReadRange(48, 16).Status, HttpRangeResultStatus::Complete);
    EXPECT_LE(reader.CachedBytes(), 48u);

    // Out-of-range read reports 416 OutOfRange.
    const auto oob = reader.ReadRange(128, 16);
    EXPECT_EQ(oob.Status, HttpRangeResultStatus::OutOfRange);
    EXPECT_EQ(oob.HttpStatus, 416u);

    // 200 OK full-body server fallback slices requested sub-range cleanly.
    ProgressiveHttpRangeReader reader200("https://example.invalid/fallback.bin", transport, 256ull);
    transport->Force200FullBody = true;
    const auto fullSlice = reader200.ReadRange(60, 10);
    ASSERT_EQ(fullSlice.Status, HttpRangeResultStatus::Complete);
    EXPECT_EQ(fullSlice.HttpStatus, 200u);
    ASSERT_EQ(fullSlice.Bytes.Size(), 10u);
    EXPECT_EQ(0, std::memcmp(fullSlice.Bytes.Data(), transport->Backing.data() + 60, 10u));
}

TEST(HttpRangeReaderTests, FileBackedTransportAndReadBatchStreamExactSlices)
{
    GameEngine::TestUtils::ScopedTempDir tempDir(
        GameEngine::TestUtils::MakeUniqueTempDirectory("http-range-file"));
    const std::filesystem::path assetPath = tempDir.Path() / "cluster_pages.bin";

    std::vector<uint8> payload(2048u);
    for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = static_cast<uint8>((i * 13u + 5u) & 0xFFu);

    {
        std::ofstream out(assetPath, std::ios::binary);
        ASSERT_TRUE(out.is_open());
        out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }

    auto transport = CreateFileBackedRangeTransport(assetPath);
    ProgressiveHttpRangeReader reader("file://" + assetPath.string(), transport, 4096ull);

    const std::vector<HttpRangeRequest> batch = {
        {64u, 32u},
        {128u, 64u},   // gap 32 <= 256 -> coalesced with [64, 96)
        {1024u, 128u}, // distant -> second fetch
    };
    const std::vector<HttpRangeResponse> responses = reader.ReadBatch(batch, /*maxGapBytes=*/256ull, 4096ull);
    ASSERT_EQ(responses.size(), 3u);
    EXPECT_EQ(reader.TransportFetches(), 2u); // 3 requests served in 2 coalesced fetches

    for (size_t i = 0; i < batch.size(); ++i)
    {
        ASSERT_EQ(responses[i].Status, HttpRangeResultStatus::Complete);
        ASSERT_EQ(responses[i].Bytes.Size(), batch[i].Bytes);
        EXPECT_EQ(0, std::memcmp(responses[i].Bytes.Data(),
                                 payload.data() + batch[i].Offset,
                                 static_cast<size_t>(batch[i].Bytes)));
    }
}

TEST(HttpRangeReaderTests, ParseResponseHeadersForContentRangeHandlesCrlfCaseInsensitive)
{
    std::string value;
    ASSERT_TRUE(ParseResponseHeadersForContentRange(
        "HTTP/1.1 206 Partial Content\r\ncontent-type: application/octet-stream\r\n"
        "cOnTeNt-RaNgE:  bytes 16-31/2048  \r\n\r\n",
        value));
    EXPECT_EQ(value, "bytes 16-31/2048");

    ASSERT_TRUE(ParseResponseHeadersForContentRange("Content-Range: bytes */512\nX-Other: 1\n", value));
    EXPECT_EQ(value, "bytes */512");

    EXPECT_FALSE(ParseResponseHeadersForContentRange("Content-Length: 16\r\n", value));
    EXPECT_TRUE(value.empty());
}

TEST(HttpRangeReaderTests, MinFetchBytesReadAheadCachesAdjacentSmallReads)
{
    auto transport = std::make_shared<MockHttpRangeTransport>();
    transport->Backing.resize(256u);
    for (size_t i = 0; i < transport->Backing.size(); ++i)
        transport->Backing[i] = static_cast<uint8>((i * 5u + 11u) & 0xFFu);

    ProgressiveHttpRangeReader reader(
        "https://example.invalid/pages.gclod", transport, /*cacheBudgetBytes=*/512ull, /*minFetchBytes=*/64ull);

    for (uint64 k = 0; k < 4u; ++k)
    {
        const auto resp = reader.ReadRange(k * 16u, 16u);
        ASSERT_EQ(resp.Status, HttpRangeResultStatus::Complete);
        ASSERT_EQ(resp.Bytes.Size(), 16u);
        EXPECT_EQ(0, std::memcmp(resp.Bytes.Data(), transport->Backing.data() + k * 16u, 16u));
    }

    EXPECT_EQ(reader.TransportFetches(), 1u);
    EXPECT_EQ(reader.CacheHits(), 3u);
    EXPECT_EQ(transport->RecordedFetches.size(), 1u);
    EXPECT_EQ(transport->RecordedFetches[0].Offset, 0u);
    EXPECT_EQ(transport->RecordedFetches[0].Bytes, 64u);
}

TEST(HttpRangeReaderTests, ReadToEndStreamsFullRangeAndEnforcesMaxBytes)
{
    auto transport = std::make_shared<MockHttpRangeTransport>();
    transport->Backing.resize(200u);
    for (size_t i = 0; i < transport->Backing.size(); ++i)
        transport->Backing[i] = static_cast<uint8>((i * 3u + 1u) & 0xFFu);

    ProgressiveHttpRangeReader reader("https://example.invalid/blob.bin", transport, 1024ull);

    const auto tail = reader.ReadToEnd(/*offset=*/50u, /*maxBytes=*/200u, /*chunkBytes=*/64ull);
    ASSERT_EQ(tail.Status, HttpRangeResultStatus::Complete);
    ASSERT_EQ(tail.Bytes.Size(), 150u);
    EXPECT_EQ(0, std::memcmp(tail.Bytes.Data(), transport->Backing.data() + 50u, 150u));
    EXPECT_EQ(reader.KnownTotalSize(), 200u);

    const auto eofEmpty = reader.ReadToEnd(200u);
    EXPECT_EQ(eofEmpty.Status, HttpRangeResultStatus::Complete);
    EXPECT_EQ(eofEmpty.Bytes.Size(), 0u);

    const auto tooLarge = reader.ReadToEnd(0u, /*maxBytes=*/100u, /*chunkBytes=*/64ull);
    EXPECT_EQ(tooLarge.Status, HttpRangeResultStatus::Failed);
    EXPECT_NE(tooLarge.Error.find("byte limit"), std::string::npos);

    const auto oob = reader.ReadToEnd(201u);
    EXPECT_EQ(oob.Status, HttpRangeResultStatus::OutOfRange);
}

TEST(HttpRangeReaderTests, DirectoryBackedRangeTransportServesSubpathsAndRejectsTraversal)
{
    GameEngine::TestUtils::ScopedTempDir tempDir(
        GameEngine::TestUtils::MakeUniqueTempDirectory("http-range-dir"));
    const std::filesystem::path nestedDir = tempDir.Path() / "meshes";
    std::filesystem::create_directories(nestedDir);

    const std::string content = "0123456789ABCDEF_SPACE_OK";
    {
        std::ofstream out(nestedDir / "my mesh.bin", std::ios::binary);
        ASSERT_TRUE(out.is_open());
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }

    auto transport = CreateDirectoryBackedRangeTransport(tempDir.Path(), "https://cdn.example.invalid/assets/");

    const auto ok = transport->FetchRange("https://cdn.example.invalid/assets/meshes/my%20mesh.bin", 10u, 6u);
    ASSERT_EQ(ok.Status, HttpRangeResultStatus::Complete);
    EXPECT_EQ(ok.HttpStatus, 206u);
    EXPECT_EQ(ok.TotalSize, content.size());
    ASSERT_EQ(ok.Bytes.Size(), 6u);
    EXPECT_EQ(0, std::memcmp(ok.Bytes.Data(), "ABCDEF", 6u));

    const auto missing = transport->FetchRange("https://cdn.example.invalid/assets/meshes/missing.bin", 0u, 8u);
    EXPECT_EQ(missing.Status, HttpRangeResultStatus::Failed);
    EXPECT_EQ(missing.HttpStatus, 404u);

    const auto traversal = transport->FetchRange("https://cdn.example.invalid/assets/../secret.bin", 0u, 8u);
    EXPECT_EQ(traversal.Status, HttpRangeResultStatus::Failed);
    EXPECT_EQ(traversal.HttpStatus, 403u);

    const auto wrongBase = transport->FetchRange("https://other.invalid/assets/meshes/my%20mesh.bin", 0u, 8u);
    EXPECT_EQ(wrongBase.Status, HttpRangeResultStatus::Failed);
    EXPECT_EQ(wrongBase.HttpStatus, 404u);
}

} // namespace

TEST(HttpRangeReaderTests, ColdFullBodyFallbackReadsEntireTailAndChecksLimit)
{
    auto transport = std::make_shared<MockHttpRangeTransport>();
    transport->Force200FullBody = true;
    transport->Backing.resize(200u);
    for (size_t i = 0; i < transport->Backing.size(); ++i)
        transport->Backing[i] = static_cast<uint8>(i);

    ProgressiveHttpRangeReader reader("mock", transport, 0);
    const auto tail = reader.ReadToEnd(10, 190, 64);
    ASSERT_EQ(tail.Status, HttpRangeResultStatus::Complete);
    ASSERT_EQ(tail.Bytes.Size(), 190u);
    EXPECT_EQ(0, std::memcmp(tail.Bytes.Data(), transport->Backing.data() + 10, 190));
    EXPECT_EQ(transport->RecordedFetches.size(), 1u);
    ProgressiveHttpRangeReader whole("mock", transport, 0);
    EXPECT_EQ(whole.ReadToEnd(0, 200, 64).Bytes.Size(), 200u);
    ProgressiveHttpRangeReader limited("mock", transport, 0);
    EXPECT_EQ(limited.ReadToEnd(10, 189, 64).Status, HttpRangeResultStatus::Failed);
}

TEST(HttpRangeReaderTests, ShortPartialResponsesContinueToTheDeclaredEnd)
{
    for (bool known : {false, true})
    {
        auto transport = std::make_shared<MockHttpRangeTransport>();
        transport->Backing = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        transport->MaxResponseBytes = 4;
        ProgressiveHttpRangeReader reader("mock", transport);
        if (known)
            ASSERT_EQ(reader.ReadRange(0, 1).TotalSize, 12u);
        const auto result = reader.ReadToEnd(0, 12, 8);
        ASSERT_EQ(result.Status, HttpRangeResultStatus::Complete);
        ASSERT_EQ(result.Bytes.Size(), 12u);
        EXPECT_EQ(std::memcmp(result.Bytes.Data(), transport->Backing.data(), 12), 0);
    }
}

TEST(HttpRangeReaderTests, BatchUsesOneFullBodyForAllDisjointRanges)
{
    for (uint64 budget : {0ull, 32ull})
    {
        auto transport = std::make_shared<MockHttpRangeTransport>();
        transport->Backing = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        transport->Force200FullBody = true;
        ProgressiveHttpRangeReader reader("mock", transport, budget);
        const HttpRangeRequest requests[] = {{9, 1}, {0, 1}, {5, 1}};
        const auto results = reader.ReadBatch(requests, 0, 2);
        ASSERT_EQ(results.size(), 3u);
        for (size_t i = 0; i < results.size(); ++i)
        {
            ASSERT_EQ(results[i].Bytes.Size(), 1u);
            EXPECT_EQ(results[i].Bytes.Data()[0], requests[i].Offset);
        }
        EXPECT_EQ(reader.TransportFetches(), 1u);
        EXPECT_EQ(reader.CachedBytes(), budget ? 12u : 0u);
    }
}
