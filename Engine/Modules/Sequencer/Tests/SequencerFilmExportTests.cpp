#include "Sequencer/FilmExporter.h"
#include "Sequencer/ShutterBlurAccumulator.h"

#include "Mathematics/HalfFloat.h"
#include "Mathematics/Vector2.h"
#include "Types/Color.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Mathematics;
using namespace GameEngine::Sequencer;

namespace
{

uint16_t ReadLe16(const std::vector<uint8_t>& bytes, std::size_t offset)
{
    return static_cast<uint16_t>(bytes[offset]) |
           static_cast<uint16_t>(static_cast<uint16_t>(bytes[offset + 1u]) << 8u);
}

uint32_t ReadLe32(const std::vector<uint8_t>& bytes, std::size_t offset)
{
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1u]) << 8u) |
           (static_cast<uint32_t>(bytes[offset + 2u]) << 16u) |
           (static_cast<uint32_t>(bytes[offset + 3u]) << 24u);
}

uint64_t ReadLe64(const std::vector<uint8_t>& bytes, std::size_t offset)
{
    return static_cast<uint64_t>(ReadLe32(bytes, offset)) |
           (static_cast<uint64_t>(ReadLe32(bytes, offset + 4u)) << 32u);
}

float ReadLeFloat(const std::vector<uint8_t>& bytes, std::size_t offset)
{
    return std::bit_cast<float>(ReadLe32(bytes, offset));
}

std::string ReadCString(const std::vector<uint8_t>& bytes, std::size_t& cursor)
{
    const std::size_t start = cursor;
    while (cursor < bytes.size() && bytes[cursor] != 0u)
    {
        ++cursor;
    }
    EXPECT_LT(cursor, bytes.size());
    std::string text(reinterpret_cast<const char*>(bytes.data() + start), cursor - start);
    if (cursor < bytes.size())
    {
        ++cursor;
    }
    return text;
}

bool ContainsArgPair(const std::vector<std::string>& args, const std::string& flag, const std::string& value)
{
    for (std::size_t argIndex = 0u; argIndex + 1u < args.size(); ++argIndex)
    {
        if (args[argIndex] == flag && args[argIndex + 1u] == value)
        {
            return true;
        }
    }
    return false;
}

std::filesystem::path MakeTempDirPath(const std::string& label)
{
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() / ("lucia_sequencer_test_" + label + "_" + std::to_string(ticks));
}

class SequencerExportDirFixture : public ::testing::Test
{
protected:
    void TearDown() override
    {
        if (!m_TempDir.empty())
        {
            std::error_code errorCode;
            std::filesystem::remove_all(m_TempDir, errorCode);
        }
    }

    std::filesystem::path m_TempDir;
};

} // namespace

TEST(ShutterBlurAccumulatorTests, HannWeightsAreNormalizedSymmetricAndStrictlyPositive)
{
    for (const uint32_t tapCount : {1u, 2u, 3u, 5u, 8u, 9u, 16u, 32u})
    {
        const std::vector<float> weights = ComputeNormalizedHannWeights(tapCount);
        ASSERT_EQ(weights.size(), tapCount);

        double weightSum = 0.0;
        for (uint32_t tapIndex = 0u; tapIndex < tapCount; ++tapIndex)
        {
            EXPECT_GT(weights[tapIndex], 0.0f) << "tapCount=" << tapCount << " tapIndex=" << tapIndex;
            EXPECT_NEAR(weights[tapIndex], weights[tapCount - 1u - tapIndex], 1e-6f)
                << "tapCount=" << tapCount << " tapIndex=" << tapIndex;
            weightSum += static_cast<double>(weights[tapIndex]);
        }
        EXPECT_NEAR(weightSum, 1.0, 1e-5) << "tapCount=" << tapCount;

        if (tapCount >= 3u)
        {
            const uint32_t mid = tapCount / 2u;
            EXPECT_GT(weights[mid], weights[0u]);
        }
    }

    const std::vector<float> zeroOffsets = ComputeShutterTimeOffsets(0.0f, 5u);
    ASSERT_EQ(zeroOffsets.size(), 5u);
    for (const float offset : zeroOffsets)
    {
        EXPECT_FLOAT_EQ(offset, 0.0f);
    }

    const std::vector<float> halfShutter = ComputeShutterTimeOffsets(180.0f, 5u);
    ASSERT_EQ(halfShutter.size(), 5u);
    EXPECT_NEAR(halfShutter[2u], 0.0f, 1e-6f);
    EXPECT_NEAR(halfShutter[0u], -halfShutter[4u], 1e-6f);
    EXPECT_LT(halfShutter[0u], 0.0f);
    EXPECT_GT(halfShutter[4u], 0.0f);
    EXPECT_NEAR(halfShutter[4u], 0.2f, 1e-6f);
}

TEST(ShutterBlurAccumulatorTests, ZeroMotionIdentityMatchesInputAndProducesNoDitherNoise)
{
    constexpr uint32_t kWidth = 16u;
    constexpr uint32_t kHeight = 16u;
    constexpr uint32_t kTaps = 7u;

    ShutterBlurConfig config{};
    config.Width = kWidth;
    config.Height = kHeight;
    config.ShutterAngleDegrees = 180.0f;
    config.TapCount = kTaps;

    ShutterBlurAccumulator accumulator;
    std::string error;
    ASSERT_TRUE(accumulator.Configure(config, &error)) << error;

    std::vector<ColorLinear> constantFrame(static_cast<std::size_t>(kWidth) * kHeight);
    for (uint32_t pixelY = 0u; pixelY < kHeight; ++pixelY)
    {
        for (uint32_t pixelX = 0u; pixelX < kWidth; ++pixelX)
        {
            constantFrame[static_cast<std::size_t>(pixelY) * kWidth + pixelX] = ColorLinear(
                static_cast<float>(pixelX) / 15.0f,
                static_cast<float>(pixelY) / 15.0f,
                0.25f,
                1.0f);
        }
    }

    for (uint32_t tapIndex = 0u; tapIndex < kTaps; ++tapIndex)
    {
        ASSERT_TRUE(accumulator.AccumulateTap(tapIndex, constantFrame, &error)) << error;
    }

    std::vector<ColorLinear> resolved;
    ASSERT_TRUE(accumulator.ResolveLinear(resolved, &error)) << error;
    ASSERT_EQ(resolved.size(), constantFrame.size());
    for (std::size_t pixelIndex = 0u; pixelIndex < constantFrame.size(); ++pixelIndex)
    {
        EXPECT_NEAR(resolved[pixelIndex].r, constantFrame[pixelIndex].r, 1e-6f);
        EXPECT_NEAR(resolved[pixelIndex].g, constantFrame[pixelIndex].g, 1e-6f);
        EXPECT_NEAR(resolved[pixelIndex].b, constantFrame[pixelIndex].b, 1e-6f);
        EXPECT_NEAR(resolved[pixelIndex].a, constantFrame[pixelIndex].a, 1e-6f);
    }

    ShutterDitherSettings maskedDither{};
    maskedDither.Enabled = true;
    maskedDither.AmplitudeLsb = 1.0f;
    maskedDither.MotionMasked = true;
    maskedDither.FrameSeed = 42u;

    ShutterDitherSettings noDither = maskedDither;
    noDither.Enabled = false;

    std::vector<uint8_t> srgbEmptyMotion;
    std::vector<uint8_t> srgbZeroMotion;
    std::vector<uint8_t> srgbUndithered;
    const std::vector<Vector2> zeroMotion(constantFrame.size(), Vector2(0.0f, 0.0f));

    ASSERT_TRUE(accumulator.ResolveToSrgb8(maskedDither, {}, srgbEmptyMotion, &error)) << error;
    ASSERT_TRUE(accumulator.ResolveToSrgb8(maskedDither, zeroMotion, srgbZeroMotion, &error)) << error;
    ASSERT_TRUE(accumulator.ResolveToSrgb8(noDither, zeroMotion, srgbUndithered, &error)) << error;
    EXPECT_EQ(srgbEmptyMotion, srgbUndithered);
    EXPECT_EQ(srgbZeroMotion, srgbUndithered);

    Pq10BitPackOptions pqMasked{};
    pqMasked.Dither = maskedDither;
    Pq10BitPackOptions pqNoDither = pqMasked;
    pqNoDither.Dither.Enabled = false;

    std::vector<uint32_t> pqZeroMotion;
    std::vector<uint32_t> pqUndithered;
    ASSERT_TRUE(accumulator.ResolveToPq10Bit(pqMasked, zeroMotion, pqZeroMotion, &error)) << error;
    ASSERT_TRUE(accumulator.ResolveToPq10Bit(pqNoDither, zeroMotion, pqUndithered, &error)) << error;
    EXPECT_EQ(pqZeroMotion, pqUndithered);
}

TEST(ShutterBlurAccumulatorTests, TpdfDitherVarianceMatchesTheoryAndRespectsMotionMask)
{
    constexpr uint32_t kWidth = 256u;
    constexpr uint32_t kHeight = 256u;
    constexpr std::size_t kSampleCount = static_cast<std::size_t>(kWidth) * kHeight;

    double sum = 0.0;
    double sumSquares = 0.0;
    float minSample = 1.0f;
    float maxSample = -1.0f;
    for (uint32_t pixelY = 0u; pixelY < kHeight; ++pixelY)
    {
        for (uint32_t pixelX = 0u; pixelX < kWidth; ++pixelX)
        {
            const float sample = SampleTpdfNoise(pixelX, pixelY, 0u, 7u);
            sum += static_cast<double>(sample);
            sumSquares += static_cast<double>(sample) * static_cast<double>(sample);
            minSample = std::min(minSample, sample);
            maxSample = std::max(maxSample, sample);
        }
    }

    const double mean = sum / static_cast<double>(kSampleCount);
    const double variance = (sumSquares / static_cast<double>(kSampleCount)) - mean * mean;
    // Theoretical variance of U(0,1) - U(0,1) is 1/6 ~= 0.166667.
    EXPECT_NEAR(mean, 0.0, 0.015);
    EXPECT_NEAR(variance, 1.0 / 6.0, 0.015);
    EXPECT_GE(minSample, -1.0f);
    EXPECT_LE(maxSample, 1.0f);

    // Determinism across repeated calls and decorrelation across seeds.
    EXPECT_FLOAT_EQ(SampleTpdfNoise(17u, 23u, 1u, 99u), SampleTpdfNoise(17u, 23u, 1u, 99u));
    EXPECT_NE(SampleTpdfNoise(17u, 23u, 1u, 99u), SampleTpdfNoise(17u, 23u, 1u, 100u));

    // Motion-masked half-static, half-moving shallow linear ramp.
    ShutterBlurConfig config{};
    config.Width = 128u;
    config.Height = 64u;
    config.ShutterAngleDegrees = 180.0f;
    config.TapCount = 1u;

    ShutterBlurAccumulator accumulator;
    ASSERT_TRUE(accumulator.Configure(config));

    std::vector<ColorLinear> ramp(static_cast<std::size_t>(config.Width) * config.Height);
    std::vector<Vector2> motion(ramp.size(), Vector2(0.0f, 0.0f));
    for (uint32_t pixelY = 0u; pixelY < config.Height; ++pixelY)
    {
        for (uint32_t pixelX = 0u; pixelX < config.Width; ++pixelX)
        {
            const std::size_t pixelIndex = static_cast<std::size_t>(pixelY) * config.Width + pixelX;
            const float linearValue = 0.01f * (static_cast<float>(pixelX) / static_cast<float>(config.Width - 1u));
            ramp[pixelIndex] = ColorLinear(linearValue, linearValue, linearValue, 1.0f);
            if (pixelY >= config.Height / 2u)
            {
                motion[pixelIndex] = Vector2(2.0f, 0.0f);
            }
        }
    }
    ASSERT_TRUE(accumulator.AccumulateTap(0u, ramp));

    ShutterDitherSettings disabled{};
    disabled.Enabled = false;
    ShutterDitherSettings masked{};
    masked.Enabled = true;
    masked.AmplitudeLsb = 1.0f;
    masked.MotionMasked = true;
    masked.MotionThreshold = 0.05f;
    masked.MotionFullScale = 1.0f;
    masked.FrameSeed = 3u;

    std::vector<uint8_t> referenceBytes;
    std::vector<uint8_t> ditheredBytes;
    ASSERT_TRUE(accumulator.ResolveToSrgb8(disabled, motion, referenceBytes));
    ASSERT_TRUE(accumulator.ResolveToSrgb8(masked, motion, ditheredBytes));

    uint32_t movingChangedCount = 0u;
    for (uint32_t pixelY = 0u; pixelY < config.Height; ++pixelY)
    {
        for (uint32_t pixelX = 0u; pixelX < config.Width; ++pixelX)
        {
            const std::size_t byteOffset = (static_cast<std::size_t>(pixelY) * config.Width + pixelX) * 4u;
            const int diff = std::abs(static_cast<int>(ditheredBytes[byteOffset]) - static_cast<int>(referenceBytes[byteOffset]));
            if (pixelY < config.Height / 2u)
            {
                EXPECT_EQ(diff, 0);
            }
            else
            {
                EXPECT_LE(diff, 1);
                if (diff > 0)
                {
                    ++movingChangedCount;
                }
            }
            EXPECT_EQ(ditheredBytes[byteOffset + 3u], referenceBytes[byteOffset + 3u]);
        }
    }
    EXPECT_GT(movingChangedCount, 100u);
}

TEST(ShutterBlurAccumulatorTests, Pq10BitEncodingMatchesSmpteSt2084AndPacksRgb10A2)
{
    EXPECT_NEAR(EncodePqFromNits(0.0), 0.0f, 1e-6f);
    EXPECT_NEAR(EncodePqFromNits(100.0), 0.5080784f, 1e-4f);
    EXPECT_NEAR(EncodePqFromNits(203.0), 0.5806889f, 1e-4f);
    EXPECT_NEAR(EncodePqFromNits(1000.0), 0.7518271f, 1e-4f);
    EXPECT_NEAR(EncodePqFromNits(10000.0), 1.0f, 1e-6f);

    ShutterBlurConfig config{};
    config.Width = 2u;
    config.Height = 1u;
    config.TapCount = 1u;

    ShutterBlurAccumulator accumulator;
    ASSERT_TRUE(accumulator.Configure(config));
    const std::vector<ColorLinear> pixels = {
        ColorLinear(1.0f, 1.0f, 1.0f, 1.0f),
        ColorLinear(0.0f, 0.0f, 0.0f, 0.0f),
    };
    ASSERT_TRUE(accumulator.AccumulateTap(0u, pixels));

    Pq10BitPackOptions options{};
    options.PaperWhiteNits = 203.0f;
    options.ConvertRec709ToRec2020 = true;
    options.Dither.Enabled = false;

    std::vector<uint32_t> packed;
    ASSERT_TRUE(accumulator.ResolveToPq10Bit(options, {}, packed));
    ASSERT_EQ(packed.size(), 2u);

    const uint32_t whiteWord = packed[0u];
    const uint32_t expectedCode = static_cast<uint32_t>(std::lround(EncodePqFromNits(203.0) * 1023.0f));
    EXPECT_EQ(whiteWord & 0x3FFu, expectedCode);
    EXPECT_EQ((whiteWord >> 10u) & 0x3FFu, expectedCode);
    EXPECT_EQ((whiteWord >> 20u) & 0x3FFu, expectedCode);
    EXPECT_EQ((whiteWord >> 30u) & 0x3u, 3u);

    EXPECT_EQ(packed[1u], 0u);
}

TEST(FilmExporterTests, EncodesValidUncompressedExrHeadersAndRoundTripsPixels)
{
    constexpr uint32_t kWidth = 4u;
    constexpr uint32_t kHeight = 3u;
    std::vector<ColorLinear> pixels(static_cast<std::size_t>(kWidth) * kHeight);
    for (uint32_t rowIndex = 0u; rowIndex < kHeight; ++rowIndex)
    {
        for (uint32_t colIndex = 0u; colIndex < kWidth; ++colIndex)
        {
            pixels[static_cast<std::size_t>(rowIndex) * kWidth + colIndex] = ColorLinear(
                static_cast<float>(colIndex) * 0.5f,
                static_cast<float>(rowIndex) * 0.25f,
                1.5f,
                0.75f);
        }
    }

    for (const FilmPixelType pixelType : {FilmPixelType::Half16, FilmPixelType::Float32})
    {
        std::string error;
        const std::vector<uint8_t> bytes = EncodeUncompressedExrScanline(
            kWidth, kHeight, pixels, pixelType, true, 23.976, &error);
        ASSERT_FALSE(bytes.empty()) << error;

        // Magic + version 2 scanline.
        ASSERT_GE(bytes.size(), 8u);
        EXPECT_EQ(bytes[0u], 0x76u);
        EXPECT_EQ(bytes[1u], 0x2Fu);
        EXPECT_EQ(bytes[2u], 0x31u);
        EXPECT_EQ(bytes[3u], 0x01u);
        EXPECT_EQ(ReadLe32(bytes, 4u), 2u);

        std::size_t cursor = 8u;
        bool sawChannels = false;
        bool sawCompression = false;
        bool sawDataWindow = false;
        bool sawFps = false;
        while (cursor < bytes.size() && bytes[cursor] != 0u)
        {
            const std::string attrName = ReadCString(bytes, cursor);
            const std::string attrType = ReadCString(bytes, cursor);
            const uint32_t attrSize = ReadLe32(bytes, cursor);
            cursor += 4u;
            ASSERT_LE(cursor + attrSize, bytes.size());

            if (attrName == "channels")
            {
                sawChannels = true;
                EXPECT_EQ(attrType, "chlist");
                EXPECT_EQ(attrSize, 4u * 18u + 1u);
                EXPECT_EQ(bytes[cursor], 'A');
                EXPECT_EQ(bytes[cursor + 18u], 'B');
                EXPECT_EQ(bytes[cursor + 36u], 'G');
                EXPECT_EQ(bytes[cursor + 54u], 'R');
                const uint32_t expectedPType = pixelType == FilmPixelType::Half16 ? 1u : 2u;
                EXPECT_EQ(ReadLe32(bytes, cursor + 2u), expectedPType);
            }
            else if (attrName == "compression")
            {
                sawCompression = true;
                EXPECT_EQ(attrSize, 1u);
                EXPECT_EQ(bytes[cursor], 0u);
            }
            else if (attrName == "dataWindow")
            {
                sawDataWindow = true;
                EXPECT_EQ(attrType, "box2i");
                EXPECT_EQ(ReadLe32(bytes, cursor + 8u), kWidth - 1u);
                EXPECT_EQ(ReadLe32(bytes, cursor + 12u), kHeight - 1u);
            }
            else if (attrName == "framesPerSecond")
            {
                sawFps = true;
                EXPECT_EQ(attrType, "rational");
                EXPECT_EQ(ReadLe32(bytes, cursor), 24000u);
                EXPECT_EQ(ReadLe32(bytes, cursor + 4u), 1001u);
            }
            cursor += attrSize;
        }
        EXPECT_TRUE(sawChannels);
        EXPECT_TRUE(sawCompression);
        EXPECT_TRUE(sawDataWindow);
        EXPECT_TRUE(sawFps);
        ASSERT_LT(cursor, bytes.size());
        ++cursor; // Header terminator.

        const uint32_t sampleBytes = pixelType == FilmPixelType::Half16 ? 2u : 4u;
        const uint32_t expectedDataBytes = kWidth * 4u * sampleBytes;
        for (uint32_t rowIndex = 0u; rowIndex < kHeight; ++rowIndex)
        {
            const uint64_t chunkOffset = ReadLe64(bytes, cursor + static_cast<std::size_t>(rowIndex) * 8u);
            ASSERT_LE(chunkOffset + 8u + expectedDataBytes, bytes.size());
            EXPECT_EQ(ReadLe32(bytes, static_cast<std::size_t>(chunkOffset)), rowIndex);
            EXPECT_EQ(ReadLe32(bytes, static_cast<std::size_t>(chunkOffset) + 4u), expectedDataBytes);

            const std::size_t pixelBase = static_cast<std::size_t>(chunkOffset) + 8u;
            const std::size_t planeStride = static_cast<std::size_t>(kWidth) * sampleBytes;
            for (uint32_t colIndex = 0u; colIndex < kWidth; ++colIndex)
            {
                const ColorLinear& expected = pixels[static_cast<std::size_t>(rowIndex) * kWidth + colIndex];
                const auto decodeAt = [&bytes, pixelBase, planeStride, sampleBytes, colIndex, pixelType](
                    std::size_t channelPlane) -> float {
                    const std::size_t sampleOffset =
                        pixelBase + channelPlane * planeStride + static_cast<std::size_t>(colIndex) * sampleBytes;
                    return pixelType == FilmPixelType::Half16
                        ? HalfToFloat(ReadLe16(bytes, sampleOffset))
                        : ReadLeFloat(bytes, sampleOffset);
                };
                EXPECT_NEAR(decodeAt(0u), expected.a, pixelType == FilmPixelType::Half16 ? 1e-3f : 1e-6f);
                EXPECT_NEAR(decodeAt(1u), expected.b, pixelType == FilmPixelType::Half16 ? 1e-3f : 1e-6f);
                EXPECT_NEAR(decodeAt(2u), expected.g, pixelType == FilmPixelType::Half16 ? 1e-3f : 1e-6f);
                EXPECT_NEAR(decodeAt(3u), expected.r, pixelType == FilmPixelType::Half16 ? 1e-3f : 1e-6f);
            }
        }
    }
}

TEST(FilmExporterTests, BuildsFfmpegCommandArgsForAllCodecsAndStreamsPackets)
{
    std::string error;
    std::vector<std::string> args;

    FilmExportConfig prores422{};
    prores422.OutputPath = "/tmp/out_422.mov";
    prores422.Width = 1920u;
    prores422.Height = 1080u;
    prores422.FrameRate = 24.0;
    prores422.VideoCodec = FilmVideoCodec::ProRes422HQ;
    ASSERT_TRUE(BuildFfmpegCommandArgs(prores422, args, &error)) << error;
    EXPECT_TRUE(ContainsArgPair(args, "-c:v", "prores_ks"));
    EXPECT_TRUE(ContainsArgPair(args, "-profile:v", "3"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "rgba64le"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "yuv422p10le"));
    EXPECT_TRUE(ContainsArgPair(args, "-color_primaries", "bt709"));

    FilmExportConfig prores4444 = prores422;
    prores4444.OutputPath = "/tmp/out_4444.mov";
    prores4444.VideoCodec = FilmVideoCodec::ProRes4444;
    prores4444.IncludeAlpha = true;
    ASSERT_TRUE(BuildFfmpegCommandArgs(prores4444, args, &error)) << error;
    EXPECT_TRUE(ContainsArgPair(args, "-profile:v", "4"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "yuva444p10le"));

    prores4444.IncludeAlpha = false;
    ASSERT_TRUE(BuildFfmpegCommandArgs(prores4444, args, &error)) << error;
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "yuv444p10le"));

    FilmExportConfig h264{};
    h264.OutputPath = "/tmp/out.mp4";
    h264.Width = 1280u;
    h264.Height = 720u;
    h264.FrameRate = 30.0;
    h264.VideoCodec = FilmVideoCodec::H264;
    h264.Crf = 16u;
    ASSERT_TRUE(BuildFfmpegCommandArgs(h264, args, &error)) << error;
    EXPECT_TRUE(ContainsArgPair(args, "-c:v", "libx264"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "rgba"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "yuv420p"));
    EXPECT_TRUE(ContainsArgPair(args, "-crf", "16"));
    EXPECT_TRUE(ContainsArgPair(args, "-movflags", "+faststart"));

    FilmExportConfig h265Hdr = h264;
    h265Hdr.VideoCodec = FilmVideoCodec::H265;
    h265Hdr.HdrPq10Bit = true;
    h265Hdr.BitrateKbps = 25000u;
    ASSERT_TRUE(BuildFfmpegCommandArgs(h265Hdr, args, &error)) << error;
    EXPECT_TRUE(ContainsArgPair(args, "-c:v", "libx265"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "rgba64le"));
    EXPECT_TRUE(ContainsArgPair(args, "-pix_fmt", "yuv420p10le"));
    EXPECT_TRUE(ContainsArgPair(args, "-tag:v", "hvc1"));
    EXPECT_TRUE(ContainsArgPair(args, "-b:v", "25000k"));
    EXPECT_TRUE(ContainsArgPair(args, "-color_primaries", "bt2020"));
    EXPECT_TRUE(ContainsArgPair(args, "-color_trc", "smpte2084"));
    EXPECT_TRUE(ContainsArgPair(args, "-colorspace", "bt2020nc"));

    // Verify FfmpegPipeExporter packs and streams frame bytes cleanly via sink.
    std::size_t receivedBytes = 0u;
    FfmpegPipeExporter exporter([&receivedBytes](std::span<const uint8_t> bytes, std::string*) {
        receivedBytes += bytes.size();
        return true;
    });
    FilmExportConfig streamConfig = prores422;
    streamConfig.Width = 4u;
    streamConfig.Height = 2u;
    ASSERT_TRUE(exporter.Begin(streamConfig, &error)) << error;
    const std::vector<ColorLinear> frame(8u, ColorLinear(0.5f, 0.25f, 0.1f, 1.0f));
    ASSERT_TRUE(exporter.WriteFrame(0u, frame, &error)) << error;
    EXPECT_EQ(receivedBytes, 8u * 8u);
    ASSERT_TRUE(exporter.Finish(&error)) << error;
}

TEST_F(SequencerExportDirFixture, WritesExrAndRawSequencesToDisk)
{
    m_TempDir = MakeTempDirPath("seq");
    FilmExportConfig config{};
    config.OutputPath = m_TempDir;
    config.SequencePrefix = "shotA";
    config.Width = 4u;
    config.Height = 2u;
    config.FrameRate = 24.0;
    config.PixelType = FilmPixelType::Float32;

    const std::vector<ColorLinear> frame(8u, ColorLinear(1.0f, 0.5f, 0.25f, 1.0f));
    std::string error;

    ExrSequenceExporter exrExporter;
    ASSERT_TRUE(exrExporter.Begin(config, &error)) << error;
    ASSERT_TRUE(exrExporter.WriteFrame(3u, frame, &error)) << error;
    ASSERT_TRUE(exrExporter.Finish(&error)) << error;
    const std::filesystem::path exrPath = m_TempDir / "shotA_000003.exr";
    ASSERT_TRUE(std::filesystem::exists(exrPath));
    EXPECT_GT(std::filesystem::file_size(exrPath), 100u);

    RawSequenceExporter rawExporter;
    ASSERT_TRUE(rawExporter.Begin(config, &error)) << error;
    ASSERT_TRUE(rawExporter.WriteFrame(3u, frame, &error)) << error;
    ASSERT_TRUE(rawExporter.Finish(&error)) << error;
    const std::filesystem::path rawPath = m_TempDir / "shotA_000003.f32";
    ASSERT_TRUE(std::filesystem::exists(rawPath));
    EXPECT_EQ(std::filesystem::file_size(rawPath), 8u * 4u * sizeof(float));
}

TEST(FilmExporterTests, ReportsValidationAndErrorPathsCleanly)
{
    std::string error;

    // ShutterBlurAccumulator error paths.
    EXPECT_TRUE(ComputeNormalizedHannWeights(0u).empty());
    EXPECT_TRUE(ComputeNormalizedHannWeights(kMaxShutterTapCount + 1u).empty());
    EXPECT_TRUE(ComputeShutterTimeOffsets(-1.0f, 4u).empty());
    EXPECT_TRUE(ComputeShutterTimeOffsets(361.0f, 4u).empty());
    EXPECT_TRUE(ComputeShutterTimeOffsets(std::numeric_limits<float>::quiet_NaN(), 4u).empty());

    ShutterBlurAccumulator accumulator;
    EXPECT_FALSE(accumulator.AccumulateTap(0u, {}, &error));
    EXPECT_FALSE(error.empty());

    ShutterBlurConfig badConfig{};
    badConfig.Width = 0u;
    badConfig.Height = 4u;
    EXPECT_FALSE(accumulator.Configure(badConfig, &error));

    ShutterBlurConfig validConfig{};
    validConfig.Width = 2u;
    validConfig.Height = 2u;
    validConfig.TapCount = 2u;
    ASSERT_TRUE(accumulator.Configure(validConfig, &error));
    std::vector<ColorLinear> resolved;
    EXPECT_FALSE(accumulator.ResolveLinear(resolved, &error));
    const std::vector<ColorLinear> wrongSize(3u);
    EXPECT_FALSE(accumulator.AccumulateTap(0u, wrongSize, &error));
    const std::vector<ColorLinear> rightSize(4u, ColorLinear(0.2f, 0.2f, 0.2f, 1.0f));
    EXPECT_FALSE(accumulator.AccumulateTap(2u, rightSize, &error));
    ASSERT_TRUE(accumulator.AccumulateTap(0u, rightSize, &error));
    EXPECT_FALSE(accumulator.AccumulateTap(0u, rightSize, &error));

    // FilmExporter error paths.
    std::vector<std::string> args;
    FilmExportConfig badExport{};
    EXPECT_FALSE(BuildFfmpegCommandArgs(badExport, args, &error));

    FilmExportConfig proresMp4{};
    proresMp4.OutputPath = "/tmp/bad.mp4";
    proresMp4.Width = 64u;
    proresMp4.Height = 64u;
    proresMp4.VideoCodec = FilmVideoCodec::ProRes422HQ;
    EXPECT_FALSE(BuildFfmpegCommandArgs(proresMp4, args, &error));

    FilmExportConfig hdrH264{};
    hdrH264.OutputPath = "/tmp/bad.mp4";
    hdrH264.Width = 64u;
    hdrH264.Height = 64u;
    hdrH264.VideoCodec = FilmVideoCodec::H264;
    hdrH264.HdrPq10Bit = true;
    EXPECT_FALSE(BuildFfmpegCommandArgs(hdrH264, args, &error));

    FilmExportConfig oddH264 = hdrH264;
    oddH264.HdrPq10Bit = false;
    oddH264.Width = 63u;
    EXPECT_FALSE(BuildFfmpegCommandArgs(oddH264, args, &error));

    EXPECT_TRUE(EncodeUncompressedExrScanline(0u, 2u, {}, FilmPixelType::Half16, true, 24.0, &error).empty());
    EXPECT_TRUE(EncodeUncompressedExrScanline(2u, 2u, wrongSize, FilmPixelType::Half16, true, 24.0, &error).empty());

    FfmpegPipeExporter noSink;
    FilmExportConfig badExecutable{};
    badExecutable.OutputPath = "/tmp/ok.mp4";
    badExecutable.Width = 64u;
    badExecutable.Height = 64u;
    badExecutable.VideoCodec = FilmVideoCodec::H264;
    badExecutable.FfmpegExecutable = "lucia_nonexistent_ffmpeg_binary_for_test";
    EXPECT_FALSE(noSink.Begin(badExecutable, &error));
    EXPECT_FALSE(error.empty());

#ifdef __APPLE__
    auto macBackend = CreateFilmExporter(FilmOutputFormat::AVAssetWriterMacOS, &error);
    ASSERT_NE(macBackend, nullptr);
    AvAssetWriterTargetConfig target{};
    FilmExportConfig macMov = badExecutable;
    macMov.OutputPath = "/tmp/mac_test.mov";
    macMov.VideoCodec = FilmVideoCodec::ProRes4444;
    ASSERT_TRUE(AvAssetWriterExportAdapter::BuildTargetConfig(macMov, target, &error)) << error;
    EXPECT_EQ(target.CodecFourCc, "ap4h");
    EXPECT_EQ(target.OutputFileType, "com.apple.quicktime-movie");

    FilmExportConfig invalidMacProRes = macMov;
    invalidMacProRes.OutputPath = "/tmp/mac_test.mp4";
    error.clear();
    EXPECT_FALSE(macBackend->Begin(invalidMacProRes, &error));
    EXPECT_FALSE(error.empty());
#else
    auto macBackend = CreateFilmExporter(FilmOutputFormat::AVAssetWriterMacOS, &error);
    EXPECT_EQ(macBackend, nullptr);
    EXPECT_FALSE(error.empty());
#endif
}

#ifdef __APPLE__
TEST_F(SequencerExportDirFixture, WritesTinyH264QuickTimeWithAvAssetWriter)
{
    m_TempDir = MakeTempDirPath("avassetwriter");
    const std::filesystem::path movPath = m_TempDir / "tiny_h264.mov";

    FilmExportConfig config{};
    config.OutputPath = movPath;
    config.Width = 16u;
    config.Height = 16u;
    config.FrameRate = 24.0;
    config.Format = FilmOutputFormat::AVAssetWriterMacOS;
    config.VideoCodec = FilmVideoCodec::H264;
    config.OverwriteOutput = true;

    std::string error;
    auto exporter = CreateFilmExporter(FilmOutputFormat::AVAssetWriterMacOS, &error);
    ASSERT_NE(exporter, nullptr) << error;
    ASSERT_TRUE(exporter->Begin(config, &error)) << error;

    const std::vector<ColorLinear> frameA(16u * 16u, ColorLinear(0.8f, 0.2f, 0.1f, 1.0f));
    const std::vector<ColorLinear> frameB(16u * 16u, ColorLinear(0.1f, 0.6f, 0.9f, 1.0f));
    ASSERT_TRUE(exporter->WriteFrame(0u, frameA, &error)) << error;
    ASSERT_TRUE(exporter->WriteFrame(1u, frameB, &error)) << error;
    ASSERT_TRUE(exporter->Finish(&error)) << error;

    ASSERT_TRUE(std::filesystem::exists(movPath));
    EXPECT_GT(std::filesystem::file_size(movPath), 0u);
}
#endif
