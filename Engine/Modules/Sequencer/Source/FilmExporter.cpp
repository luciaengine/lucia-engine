#include "Sequencer/FilmExporter.h"

#include "Mathematics/HalfFloat.h"
#include "Mathematics/Interpolation.h"
#include "Types/LittleEndianWriter.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

namespace GameEngine::Sequencer
{
namespace
{

constexpr uint32_t kOpenExrMagicVersion2 = 2u;
constexpr uint8_t kOpenExrNoCompression = 0u;
constexpr uint8_t kOpenExrIncreasingY = 0u;
constexpr uint32_t kOpenExrPixelTypeHalf = 1u;
constexpr uint32_t kOpenExrPixelTypeFloat = 2u;
constexpr uint32_t kOpenExrMaxAttributeSize = 1024u;

void SetError(std::string* outError, const std::string& message)
{
    if (outError != nullptr)
    {
        *outError = message;
    }
}

void WriteCString(std::vector<uint8_t>& output, const char* text)
{
    const std::size_t length = std::strlen(text);
    output.insert(output.end(), reinterpret_cast<const uint8_t*>(text), reinterpret_cast<const uint8_t*>(text) + length + 1u);
}

struct RationalFrameRate
{
    int32_t Numerator = 24;
    uint32_t Denominator = 1u;
};

RationalFrameRate ComputeRationalFrameRate(double frameRate)
{
    // Recognize standard broadcast NTSC rates exactly.
    if (std::abs(frameRate - (24000.0 / 1001.0)) < 0.002)
    {
        return RationalFrameRate{24000, 1001u};
    }
    if (std::abs(frameRate - (30000.0 / 1001.0)) < 0.002)
    {
        return RationalFrameRate{30000, 1001u};
    }
    if (std::abs(frameRate - (60000.0 / 1001.0)) < 0.002)
    {
        return RationalFrameRate{60000, 1001u};
    }

    constexpr double kScale = 1000.0;
    const double nearestWhole = std::round(frameRate);
    if (std::abs(frameRate - nearestWhole) < 1e-6 && nearestWhole >= 1.0 &&
        nearestWhole <= static_cast<double>(std::numeric_limits<int32_t>::max()))
    {
        return RationalFrameRate{static_cast<int32_t>(nearestWhole), 1u};
    }

    const int64_t scaled = std::clamp<int64_t>(
        static_cast<int64_t>(std::llround(frameRate * kScale)),
        1,
        static_cast<int64_t>(std::numeric_limits<int32_t>::max()));
    const int64_t divisor = std::gcd(scaled, static_cast<int64_t>(1000));
    return RationalFrameRate{
        static_cast<int32_t>(scaled / divisor),
        static_cast<uint32_t>(1000 / divisor)};
}

std::string FormatFrameRateArg(double frameRate)
{
    const RationalFrameRate rational = ComputeRationalFrameRate(frameRate);
    if (rational.Denominator == 1u)
    {
        return std::to_string(rational.Numerator);
    }
    std::string text = std::to_string(rational.Numerator);
    text.push_back('/');
    text += std::to_string(rational.Denominator);
    return text;
}

bool ValidateCommonConfig(const FilmExportConfig& config, std::string* outError)
{
    if (config.OutputPath.empty())
    {
        SetError(outError, "FilmExportConfig OutputPath must not be empty");
        return false;
    }
    if (config.Width == 0u || config.Height == 0u)
    {
        SetError(outError, "FilmExportConfig Width and Height must both be non-zero");
        return false;
    }
    const uint64_t pixelCount = static_cast<uint64_t>(config.Width) * static_cast<uint64_t>(config.Height);
    if (pixelCount > static_cast<uint64_t>(std::numeric_limits<std::size_t>::max() / (4u * sizeof(float))))
    {
        SetError(outError, "FilmExportConfig dimensions overflow buffer allocation");
        return false;
    }
    if (!std::isfinite(config.FrameRate) || config.FrameRate <= 0.0)
    {
        SetError(outError, "FilmExportConfig FrameRate must be finite and positive");
        return false;
    }
    return true;
}

bool EnsureDirectory(const std::filesystem::path& directoryPath, std::string* outError)
{
    std::error_code errorCode;
    std::filesystem::create_directories(directoryPath, errorCode);
    if (errorCode)
    {
        SetError(outError, "Failed to create export directory: " + errorCode.message());
        return false;
    }
    return true;
}

std::filesystem::path BuildSequenceFramePath(const FilmExportConfig& config,
                                             uint32_t frameIndex,
                                             const char* extension)
{
    std::string indexText = std::to_string(frameIndex);
    if (indexText.size() < 6u)
    {
        indexText.insert(0u, 6u - indexText.size(), '0');
    }
    const std::string prefix = config.SequencePrefix.empty() ? "frame" : config.SequencePrefix;
    return config.OutputPath / (prefix + "_" + indexText + extension);
}

bool WriteBinaryFile(const std::filesystem::path& filePath,
                     std::span<const uint8_t> bytes,
                     std::string* outError)
{
    std::ofstream stream(filePath, std::ios::binary | std::ios::trunc);
    if (!stream)
    {
        SetError(outError, "Failed to open export file for writing: " + filePath.string());
        return false;
    }
    if (!bytes.empty())
    {
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    stream.close();
    if (stream.fail())
    {
        SetError(outError, "Failed to write export file: " + filePath.string());
        return false;
    }
    return true;
}

bool IsQuickTimeExtension(const std::filesystem::path& path)
{
    const std::string extension = ToLowerAscii(path.extension().string());
    return extension == ".mov";
}

float ReadChannel(const ColorLinear& pixel, int channelIndex)
{
    switch (channelIndex)
    {
    case 0: return pixel.r;
    case 1: return pixel.g;
    case 2: return pixel.b;
    case 3:
    default:
        return pixel.a;
    }
}

uint16_t LinearToUint16Unorm(float value)
{
    const float clamped = Math::Clamp01(std::isfinite(value) ? value : 0.0f);
    return static_cast<uint16_t>(std::lround(clamped * 65535.0f));
}

uint8_t LinearToSrgbByte(const float value)
{
    const float clamped = Math::Clamp01(std::isfinite(value) ? value : 0.0f);
    const ColorSRGB srgb = ColorLinear(clamped, 0.0f, 0.0f, 1.0f).ToSRGB();
    return static_cast<uint8_t>(std::lround(Math::Clamp01(srgb.r) * 255.0f));
}

} // namespace

std::vector<uint8_t> EncodeUncompressedExrScanline(uint32_t width,
                                                   uint32_t height,
                                                   std::span<const ColorLinear> rgbaPixels,
                                                   FilmPixelType pixelType,
                                                   bool includeAlpha,
                                                   double frameRate,
                                                   std::string* outError)
{
    std::vector<uint8_t> output;
    if (width == 0u || height == 0u)
    {
        SetError(outError, "EXR dimensions must both be non-zero");
        return output;
    }
    if (!std::isfinite(frameRate) || frameRate <= 0.0)
    {
        SetError(outError, "EXR frameRate must be finite and positive");
        return output;
    }
    const std::size_t expectedPixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (rgbaPixels.size() != expectedPixels)
    {
        SetError(outError, "EXR pixel span size does not match width * height");
        return output;
    }
    if (width > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
        height > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
    {
        SetError(outError, "EXR dimensions exceed signed 32-bit OpenEXR window bounds");
        return output;
    }

    const uint32_t channelCount = includeAlpha ? 4u : 3u;
    const uint32_t bytesPerSample = pixelType == FilmPixelType::Half16 ? 2u : 4u;
    const uint64_t scanlineDataBytes64 =
        static_cast<uint64_t>(width) * static_cast<uint64_t>(channelCount) * static_cast<uint64_t>(bytesPerSample);
    if (scanlineDataBytes64 > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max() - 8u))
    {
        SetError(outError, "EXR scanline payload size overflows 32-bit OpenEXR chunk size");
        return output;
    }
    const uint32_t scanlineDataBytes = static_cast<uint32_t>(scanlineDataBytes64);
    const uint64_t chunkBytes = 8u + scanlineDataBytes64;

    output.reserve(kOpenExrMaxAttributeSize + static_cast<std::size_t>(height) * (sizeof(uint64_t) + chunkBytes));
    LittleEndianWriter writer(output);

    // OpenEXR magic number (0x76, 0x2F, 0x31, 0x01) and version 2 scanline header flag word.
    output.push_back(0x76u);
    output.push_back(0x2Fu);
    output.push_back(0x31u);
    output.push_back(0x01u);
    writer.Write<uint32_t>(kOpenExrMagicVersion2);

    // channels attribute: OpenEXR requires alphabetical ASCII ordering (A, B, G, R or B, G, R).
    WriteCString(output, "channels");
    WriteCString(output, "chlist");
    std::vector<uint8_t> channelList;
    channelList.reserve(static_cast<std::size_t>(channelCount) * 18u + 1u);
    LittleEndianWriter channelWriter(channelList);
    const uint32_t exrPixelType = pixelType == FilmPixelType::Half16 ? kOpenExrPixelTypeHalf : kOpenExrPixelTypeFloat;
    const char* const channelNamesRgba[4] = {"A", "B", "G", "R"};
    const char* const channelNamesRgb[3] = {"B", "G", "R"};
    const char* const* const activeNames = includeAlpha ? channelNamesRgba : channelNamesRgb;
    for (uint32_t channelIndex = 0u; channelIndex < channelCount; ++channelIndex)
    {
        WriteCString(channelList, activeNames[channelIndex]);
        channelWriter.Write<uint32_t>(exrPixelType);
        channelWriter.Write<uint32_t>(0u); // pLinear (0) + 3 reserved bytes
        channelWriter.Write<uint32_t>(1u); // xSampling
        channelWriter.Write<uint32_t>(1u); // ySampling
    }
    channelList.push_back(0u); // chlist terminator
    writer.Write<uint32_t>(static_cast<uint32_t>(channelList.size()));
    output.insert(output.end(), channelList.begin(), channelList.end());

    // compression = NO_COMPRESSION (0)
    WriteCString(output, "compression");
    WriteCString(output, "compression");
    writer.Write<uint32_t>(1u);
    output.push_back(kOpenExrNoCompression);

    // dataWindow and displayWindow (box2i: xMin, yMin, xMax, yMax inclusive)
    for (const char* attributeName : {"dataWindow", "displayWindow"})
    {
        WriteCString(output, attributeName);
        WriteCString(output, "box2i");
        writer.Write<uint32_t>(16u);
        writer.Write<uint32_t>(0u);
        writer.Write<uint32_t>(0u);
        writer.Write<uint32_t>(width - 1u);
        writer.Write<uint32_t>(height - 1u);
    }

    // framesPerSecond (rational: int32 numerator, uint32 denominator)
    const RationalFrameRate rationalFps = ComputeRationalFrameRate(frameRate);
    WriteCString(output, "framesPerSecond");
    WriteCString(output, "rational");
    writer.Write<uint32_t>(8u);
    writer.Write<uint32_t>(static_cast<uint32_t>(rationalFps.Numerator));
    writer.Write<uint32_t>(rationalFps.Denominator);

    // lineOrder = INCREASING_Y (0)
    WriteCString(output, "lineOrder");
    WriteCString(output, "lineOrder");
    writer.Write<uint32_t>(1u);
    output.push_back(kOpenExrIncreasingY);

    // pixelAspectRatio = 1.0f
    WriteCString(output, "pixelAspectRatio");
    WriteCString(output, "float");
    writer.Write<uint32_t>(4u);
    writer.WriteFloat32(1.0f);

    // screenWindowCenter = (0.0f, 0.0f)
    WriteCString(output, "screenWindowCenter");
    WriteCString(output, "v2f");
    writer.Write<uint32_t>(8u);
    writer.WriteFloat32(0.0f);
    writer.WriteFloat32(0.0f);

    // screenWindowWidth = 1.0f
    WriteCString(output, "screenWindowWidth");
    WriteCString(output, "float");
    writer.Write<uint32_t>(4u);
    writer.WriteFloat32(1.0f);

    // End-of-header null byte.
    output.push_back(0u);

    // Scanline offset table: exact byte offsets computed directly from fixed uncompressed chunk size.
    const uint64_t firstChunkOffset = static_cast<uint64_t>(output.size()) +
                                      static_cast<uint64_t>(height) * sizeof(uint64_t);
    for (uint32_t rowIndex = 0u; rowIndex < height; ++rowIndex)
    {
        writer.Write<uint64_t>(firstChunkOffset + static_cast<uint64_t>(rowIndex) * chunkBytes);
    }

    // Channel mapping into ColorLinear for alphabetical EXR order (A, B, G, R or B, G, R).
    const int channelMapRgba[4] = {3, 2, 1, 0};
    const int channelMapRgb[3] = {2, 1, 0};
    const int* const activeMap = includeAlpha ? channelMapRgba : channelMapRgb;

    for (uint32_t rowIndex = 0u; rowIndex < height; ++rowIndex)
    {
        writer.Write<uint32_t>(rowIndex);
        writer.Write<uint32_t>(scanlineDataBytes);
        const std::size_t rowOffset = static_cast<std::size_t>(rowIndex) * static_cast<std::size_t>(width);

        for (uint32_t channelIndex = 0u; channelIndex < channelCount; ++channelIndex)
        {
            const int sourceChannel = activeMap[channelIndex];
            for (uint32_t colIndex = 0u; colIndex < width; ++colIndex)
            {
                const float sample = ReadChannel(rgbaPixels[rowOffset + colIndex], sourceChannel);
                if (pixelType == FilmPixelType::Half16)
                {
                    writer.Write<uint16_t>(Mathematics::FloatToHalf(sample));
                }
                else
                {
                    writer.WriteFloat32(sample);
                }
            }
        }
    }

    return output;
}

FilmPipePixelFormat SelectFfmpegPipePixelFormat(const FilmExportConfig& config)
{
    if (config.VideoCodec == FilmVideoCodec::ProRes422HQ ||
        config.VideoCodec == FilmVideoCodec::ProRes4444 ||
        config.HdrPq10Bit)
    {
        return FilmPipePixelFormat::Rgba16Le;
    }
    return FilmPipePixelFormat::Rgba8;
}

bool BuildFfmpegCommandArgs(const FilmExportConfig& config,
                            std::vector<std::string>& outArgs,
                            std::string* outError)
{
    outArgs.clear();
    if (!ValidateCommonConfig(config, outError))
    {
        return false;
    }
    if (config.FfmpegExecutable.empty())
    {
        SetError(outError, "FfmpegExecutable must not be empty");
        return false;
    }

    const bool isProRes = config.VideoCodec == FilmVideoCodec::ProRes422HQ ||
                          config.VideoCodec == FilmVideoCodec::ProRes4444;
    if (isProRes && !IsQuickTimeExtension(config.OutputPath))
    {
        SetError(outError, "ProRes export requires a .mov QuickTime output path");
        return false;
    }
    if (config.HdrPq10Bit && config.VideoCodec == FilmVideoCodec::H264)
    {
        SetError(outError, "HDR10 PQ delivery requires a 10-bit capable codec (H.265 or ProRes), not H.264");
        return false;
    }
    if ((config.VideoCodec == FilmVideoCodec::H264 || config.VideoCodec == FilmVideoCodec::H265) &&
        ((config.Width & 1u) != 0u || (config.Height & 1u) != 0u))
    {
        SetError(outError, "H.264 and H.265 4:2:0 encoding require even Width and Height");
        return false;
    }
    if (config.VideoCodec == FilmVideoCodec::ProRes422HQ && (config.Width & 1u) != 0u)
    {
        SetError(outError, "ProRes 422 HQ encoding requires an even Width");
        return false;
    }

    const FilmPipePixelFormat pipeFormat = SelectFfmpegPipePixelFormat(config);
    const char* pipeFormatName = pipeFormat == FilmPipePixelFormat::Rgba16Le ? "rgba64le" : "rgba";

    outArgs.push_back(config.FfmpegExecutable.string());
    outArgs.emplace_back(config.OverwriteOutput ? "-y" : "-n");
    outArgs.emplace_back("-f");
    outArgs.emplace_back("rawvideo");
    outArgs.emplace_back("-pix_fmt");
    outArgs.emplace_back(pipeFormatName);
    outArgs.emplace_back("-s");
    outArgs.push_back(std::to_string(config.Width) + "x" + std::to_string(config.Height));
    outArgs.emplace_back("-r");
    outArgs.push_back(FormatFrameRateArg(config.FrameRate));
    outArgs.emplace_back("-i");
    outArgs.emplace_back("pipe:0");
    outArgs.emplace_back("-an");

    switch (config.VideoCodec)
    {
    case FilmVideoCodec::ProRes422HQ:
        outArgs.emplace_back("-c:v");
        outArgs.emplace_back("prores_ks");
        outArgs.emplace_back("-profile:v");
        outArgs.emplace_back("3");
        outArgs.emplace_back("-pix_fmt");
        outArgs.emplace_back("yuv422p10le");
        outArgs.emplace_back("-vendor");
        outArgs.emplace_back("apl0");
        break;
    case FilmVideoCodec::ProRes4444:
        outArgs.emplace_back("-c:v");
        outArgs.emplace_back("prores_ks");
        outArgs.emplace_back("-profile:v");
        outArgs.emplace_back("4");
        outArgs.emplace_back("-pix_fmt");
        outArgs.emplace_back(config.IncludeAlpha ? "yuva444p10le" : "yuv444p10le");
        outArgs.emplace_back("-vendor");
        outArgs.emplace_back("apl0");
        break;
    case FilmVideoCodec::H264:
        outArgs.emplace_back("-c:v");
        outArgs.emplace_back("libx264");
        outArgs.emplace_back("-pix_fmt");
        outArgs.emplace_back("yuv420p");
        outArgs.emplace_back("-preset");
        outArgs.emplace_back("medium");
        if (config.BitrateKbps > 0u)
        {
            outArgs.emplace_back("-b:v");
            outArgs.push_back(std::to_string(config.BitrateKbps) + "k");
        }
        else
        {
            outArgs.emplace_back("-crf");
            outArgs.push_back(std::to_string(std::min(config.Crf, 51u)));
        }
        outArgs.emplace_back("-movflags");
        outArgs.emplace_back("+faststart");
        break;
    case FilmVideoCodec::H265:
        outArgs.emplace_back("-c:v");
        outArgs.emplace_back("libx265");
        outArgs.emplace_back("-pix_fmt");
        outArgs.emplace_back(config.HdrPq10Bit ? "yuv420p10le" : "yuv420p");
        outArgs.emplace_back("-tag:v");
        outArgs.emplace_back("hvc1");
        if (config.BitrateKbps > 0u)
        {
            outArgs.emplace_back("-b:v");
            outArgs.push_back(std::to_string(config.BitrateKbps) + "k");
        }
        else
        {
            outArgs.emplace_back("-crf");
            outArgs.push_back(std::to_string(std::min(config.Crf, 51u)));
        }
        outArgs.emplace_back("-movflags");
        outArgs.emplace_back("+faststart");
        break;
    }

    if (config.HdrPq10Bit)
    {
        outArgs.emplace_back("-color_primaries");
        outArgs.emplace_back("bt2020");
        outArgs.emplace_back("-color_trc");
        outArgs.emplace_back("smpte2084");
        outArgs.emplace_back("-colorspace");
        outArgs.emplace_back("bt2020nc");
    }
    else
    {
        outArgs.emplace_back("-color_primaries");
        outArgs.emplace_back("bt709");
        outArgs.emplace_back("-color_trc");
        outArgs.emplace_back("bt709");
        outArgs.emplace_back("-colorspace");
        outArgs.emplace_back("bt709");
    }
    outArgs.emplace_back("-color_range");
    outArgs.emplace_back("tv");
    outArgs.push_back(config.OutputPath.string());
    return true;
}

bool PackFrameForFfmpegPipe(std::span<const ColorLinear> rgbaPixels,
                            FilmPipePixelFormat format,
                            std::vector<uint8_t>& outBytes,
                            std::string* outError)
{
    if (rgbaPixels.empty())
    {
        SetError(outError, "Cannot pack an empty pixel buffer for FFmpeg pipe");
        return false;
    }

    const std::size_t pixelCount = rgbaPixels.size();
    outBytes.clear();
    if (format == FilmPipePixelFormat::Rgba16Le)
    {
        outBytes.reserve(pixelCount * 8u);
        LittleEndianWriter writer(outBytes);
        for (std::size_t pixelIndex = 0u; pixelIndex < pixelCount; ++pixelIndex)
        {
            const ColorLinear& pixel = rgbaPixels[pixelIndex];
            writer.Write<uint16_t>(LinearToUint16Unorm(pixel.r));
            writer.Write<uint16_t>(LinearToUint16Unorm(pixel.g));
            writer.Write<uint16_t>(LinearToUint16Unorm(pixel.b));
            writer.Write<uint16_t>(LinearToUint16Unorm(pixel.a));
        }
        return true;
    }

    outBytes.resize(pixelCount * 4u);
    for (std::size_t pixelIndex = 0u; pixelIndex < pixelCount; ++pixelIndex)
    {
        const ColorLinear& pixel = rgbaPixels[pixelIndex];
        const std::size_t byteOffset = pixelIndex * 4u;
        outBytes[byteOffset + 0u] = LinearToSrgbByte(pixel.r);
        outBytes[byteOffset + 1u] = LinearToSrgbByte(pixel.g);
        outBytes[byteOffset + 2u] = LinearToSrgbByte(pixel.b);
        outBytes[byteOffset + 3u] = static_cast<uint8_t>(std::lround(Math::Clamp01(std::isfinite(pixel.a) ? pixel.a : 0.0f) * 255.0f));
    }
    return true;
}

bool ExrSequenceExporter::Begin(const FilmExportConfig& config, std::string* outError)
{
    if (!ValidateCommonConfig(config, outError))
    {
        return false;
    }
    if (!EnsureDirectory(config.OutputPath, outError))
    {
        return false;
    }
    m_Config = config;
    m_Active = true;
    return true;
}

bool ExrSequenceExporter::WriteFrame(uint32_t frameIndex,
                                     std::span<const ColorLinear> rgbaPixels,
                                     std::string* outError)
{
    if (!m_Active)
    {
        SetError(outError, "ExrSequenceExporter::Begin has not been called");
        return false;
    }
    const std::vector<uint8_t> encoded = EncodeUncompressedExrScanline(
        m_Config.Width,
        m_Config.Height,
        rgbaPixels,
        m_Config.PixelType,
        m_Config.IncludeAlpha,
        m_Config.FrameRate,
        outError);
    if (encoded.empty())
    {
        return false;
    }
    return WriteBinaryFile(BuildSequenceFramePath(m_Config, frameIndex, ".exr"), encoded, outError);
}

bool ExrSequenceExporter::Finish(std::string* /*outError*/)
{
    m_Active = false;
    return true;
}

bool RawSequenceExporter::Begin(const FilmExportConfig& config, std::string* outError)
{
    if (!ValidateCommonConfig(config, outError))
    {
        return false;
    }
    if (!EnsureDirectory(config.OutputPath, outError))
    {
        return false;
    }
    m_Config = config;
    m_Active = true;
    return true;
}

bool RawSequenceExporter::WriteFrame(uint32_t frameIndex,
                                     std::span<const ColorLinear> rgbaPixels,
                                     std::string* outError)
{
    if (!m_Active)
    {
        SetError(outError, "RawSequenceExporter::Begin has not been called");
        return false;
    }
    const std::size_t expectedPixels = static_cast<std::size_t>(m_Config.Width) * static_cast<std::size_t>(m_Config.Height);
    if (rgbaPixels.size() != expectedPixels)
    {
        SetError(outError, "Raw frame pixel span size does not match Width * Height");
        return false;
    }

    std::vector<uint8_t> bytes;
    LittleEndianWriter writer(bytes);
    const bool halfFloat = m_Config.PixelType == FilmPixelType::Half16;
    bytes.reserve(expectedPixels * 4u * (halfFloat ? 2u : 4u));
    for (std::size_t pixelIndex = 0u; pixelIndex < expectedPixels; ++pixelIndex)
    {
        const ColorLinear& pixel = rgbaPixels[pixelIndex];
        if (halfFloat)
        {
            writer.Write<uint16_t>(Mathematics::FloatToHalf(pixel.r));
            writer.Write<uint16_t>(Mathematics::FloatToHalf(pixel.g));
            writer.Write<uint16_t>(Mathematics::FloatToHalf(pixel.b));
            writer.Write<uint16_t>(Mathematics::FloatToHalf(pixel.a));
        }
        else
        {
            writer.WriteFloat32(pixel.r);
            writer.WriteFloat32(pixel.g);
            writer.WriteFloat32(pixel.b);
            writer.WriteFloat32(pixel.a);
        }
    }

    const char* extension = halfFloat ? ".f16" : ".f32";
    return WriteBinaryFile(BuildSequenceFramePath(m_Config, frameIndex, extension), bytes, outError);
}

bool RawSequenceExporter::Finish(std::string* /*outError*/)
{
    m_Active = false;
    return true;
}

struct FfmpegPipeExporter::PipeProcess
{
#if defined(_WIN32)
    HANDLE ChildProcess = nullptr;
    HANDLE StdinWrite = nullptr;

    static std::wstring Utf8ToWide(const std::string& utf8)
    {
        if (utf8.empty())
        {
            return {};
        }
        const int required = ::MultiByteToWideChar(
            CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (required <= 0)
        {
            return {};
        }
        std::wstring wide(static_cast<std::size_t>(required), L'\0');
        ::MultiByteToWideChar(
            CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), required);
        return wide;
    }

    static std::wstring QuoteWindowsArg(const std::wstring& arg)
    {
        if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        {
            return arg;
        }
        constexpr wchar_t kBackslash = std::filesystem::path::preferred_separator;
        std::wstring quoted;
        quoted.push_back(L'"');
        std::size_t backslashes = 0u;
        for (const wchar_t ch : arg)
        {
            if (ch == kBackslash)
            {
                ++backslashes;
                continue;
            }
            if (ch == L'"')
            {
                quoted.append(backslashes * 2u + 1u, kBackslash);
                quoted.push_back(L'"');
            }
            else
            {
                quoted.append(backslashes, kBackslash);
                quoted.push_back(ch);
            }
            backslashes = 0u;
        }
        quoted.append(backslashes * 2u, kBackslash);
        quoted.push_back(L'"');
        return quoted;
    }

    bool Start(const std::vector<std::string>& args, std::string* outError)
    {
        if (args.empty())
        {
            SetError(outError, "FFmpeg command argument list is empty");
            return false;
        }

        SECURITY_ATTRIBUTES securityAttributes{};
        securityAttributes.nLength = sizeof(securityAttributes);
        securityAttributes.bInheritHandle = TRUE;

        HANDLE readPipe = nullptr;
        HANDLE writePipe = nullptr;
        if (!::CreatePipe(&readPipe, &writePipe, &securityAttributes, 0u))
        {
            SetError(outError, "CreatePipe failed for FFmpeg stdin (Win32 error " +
                                   std::to_string(::GetLastError()) + ")");
            return false;
        }
        if (!::SetHandleInformation(writePipe, HANDLE_FLAG_INHERIT, 0u))
        {
            const DWORD errorCode = ::GetLastError();
            ::CloseHandle(readPipe);
            ::CloseHandle(writePipe);
            SetError(outError, "SetHandleInformation failed for FFmpeg stdin (Win32 error " +
                                   std::to_string(errorCode) + ")");
            return false;
        }

        HANDLE nullOutput = ::CreateFileW(
            L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            &securityAttributes, OPEN_EXISTING, 0u, nullptr);

        std::wstring commandLine;
        for (std::size_t index = 0u; index < args.size(); ++index)
        {
            if (index > 0u)
            {
                commandLine.push_back(L' ');
            }
            commandLine += QuoteWindowsArg(Utf8ToWide(args[index]));
        }

        STARTUPINFOW startupInfo{};
        startupInfo.cb = sizeof(startupInfo);
        startupInfo.dwFlags = STARTF_USESTDHANDLES;
        startupInfo.hStdInput = readPipe;
        startupInfo.hStdOutput = nullOutput != INVALID_HANDLE_VALUE ? nullOutput : nullptr;
        startupInfo.hStdError = nullOutput != INVALID_HANDLE_VALUE ? nullOutput : nullptr;

        PROCESS_INFORMATION processInfo{};
        const BOOL created = ::CreateProcessW(
            nullptr,
            commandLine.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &startupInfo,
            &processInfo);
        const DWORD createError = created ? 0u : ::GetLastError();

        ::CloseHandle(readPipe);
        if (nullOutput != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(nullOutput);
        }

        if (!created)
        {
            ::CloseHandle(writePipe);
            SetError(outError, "Failed to launch FFmpeg process (Win32 error " +
                                   std::to_string(createError) + ")");
            return false;
        }

        ::CloseHandle(processInfo.hThread);
        ChildProcess = processInfo.hProcess;
        StdinWrite = writePipe;
        return true;
    }

    bool WriteAll(std::span<const uint8_t> bytes, std::string* outError)
    {
        if (StdinWrite == nullptr)
        {
            SetError(outError, "FFmpeg stdin pipe is not open");
            return false;
        }
        std::size_t totalWritten = 0u;
        while (totalWritten < bytes.size())
        {
            const std::size_t remaining = bytes.size() - totalWritten;
            const DWORD chunkSize = static_cast<DWORD>(
                std::min<std::size_t>(remaining, static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
            DWORD bytesWritten = 0u;
            if (!::WriteFile(StdinWrite, bytes.data() + totalWritten, chunkSize, &bytesWritten, nullptr) ||
                bytesWritten == 0u)
            {
                SetError(outError, "Failed to write frame data to FFmpeg stdin pipe (Win32 error " +
                                       std::to_string(::GetLastError()) + ")");
                return false;
            }
            totalWritten += static_cast<std::size_t>(bytesWritten);
        }
        return true;
    }

    bool CloseAndWait(std::string* outError)
    {
        if (StdinWrite != nullptr)
        {
            ::CloseHandle(StdinWrite);
            StdinWrite = nullptr;
        }
        if (ChildProcess == nullptr)
        {
            return true;
        }
        const DWORD waitResult = ::WaitForSingleObject(ChildProcess, INFINITE);
        DWORD exitCode = 1u;
        const bool gotExitCode = waitResult == WAIT_OBJECT_0 &&
                                 ::GetExitCodeProcess(ChildProcess, &exitCode) != 0;
        ::CloseHandle(ChildProcess);
        ChildProcess = nullptr;
        if (!gotExitCode)
        {
            SetError(outError, "Failed waiting for FFmpeg process completion");
            return false;
        }
        if (exitCode != 0u)
        {
            SetError(outError, "FFmpeg exited with code " + std::to_string(exitCode));
            return false;
        }
        return true;
    }

    void Abort()
    {
        if (StdinWrite != nullptr)
        {
            ::CloseHandle(StdinWrite);
            StdinWrite = nullptr;
        }
        if (ChildProcess != nullptr)
        {
            ::TerminateProcess(ChildProcess, 1u);
            ::WaitForSingleObject(ChildProcess, INFINITE);
            ::CloseHandle(ChildProcess);
            ChildProcess = nullptr;
        }
    }
#else
    pid_t ChildPid = -1;
    int StdinWriteFd = -1;

    bool Start(const std::vector<std::string>& args, std::string* outError)
    {
        if (args.empty())
        {
            SetError(outError, "FFmpeg command argument list is empty");
            return false;
        }

        int pipeFds[2]{-1, -1};
        if (::pipe(pipeFds) != 0)
        {
            SetError(outError, std::string("pipe() failed for FFmpeg stdin: ") + std::strerror(errno));
            return false;
        }
        ::fcntl(pipeFds[1], F_SETFD, FD_CLOEXEC);
#ifdef F_SETNOSIGPIPE
        ::fcntl(pipeFds[1], F_SETNOSIGPIPE, 1);
#endif

        posix_spawn_file_actions_t actions{};
        if (::posix_spawn_file_actions_init(&actions) != 0)
        {
            ::close(pipeFds[0]);
            ::close(pipeFds[1]);
            SetError(outError, "posix_spawn_file_actions_init failed for FFmpeg pipe");
            return false;
        }

        ::posix_spawn_file_actions_adddup2(&actions, pipeFds[0], STDIN_FILENO);
        ::posix_spawn_file_actions_addclose(&actions, pipeFds[0]);
        ::posix_spawn_file_actions_addclose(&actions, pipeFds[1]);
        ::posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1u);
        for (const std::string& arg : args)
        {
            argv.push_back(const_cast<char*>(arg.c_str()));
        }
        argv.push_back(nullptr);

#if defined(__APPLE__)
        char** childEnv = *_NSGetEnviron();
#else
        char** childEnv = environ;
#endif
        pid_t childPid = -1;
        const int spawnStatus = ::posix_spawnp(&childPid, argv[0], &actions, nullptr, argv.data(), childEnv);
        ::posix_spawn_file_actions_destroy(&actions);
        ::close(pipeFds[0]);

        if (spawnStatus != 0)
        {
            ::close(pipeFds[1]);
            SetError(outError, std::string("Failed to spawn FFmpeg process: ") + std::strerror(spawnStatus));
            return false;
        }

        ChildPid = childPid;
        StdinWriteFd = pipeFds[1];
        return true;
    }

    bool WriteAll(std::span<const uint8_t> bytes, std::string* outError)
    {
        if (StdinWriteFd < 0)
        {
            SetError(outError, "FFmpeg stdin pipe is not open");
            return false;
        }
        std::size_t totalWritten = 0u;
        while (totalWritten < bytes.size())
        {
            const ssize_t written = ::write(
                StdinWriteFd, bytes.data() + totalWritten, bytes.size() - totalWritten);
            if (written < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                SetError(outError, std::string("Failed to write frame data to FFmpeg stdin pipe: ") +
                                       std::strerror(errno));
                return false;
            }
            if (written == 0)
            {
                SetError(outError, "FFmpeg stdin pipe closed unexpectedly");
                return false;
            }
            totalWritten += static_cast<std::size_t>(written);
        }
        return true;
    }

    bool CloseAndWait(std::string* outError)
    {
        if (StdinWriteFd >= 0)
        {
            ::close(StdinWriteFd);
            StdinWriteFd = -1;
        }
        if (ChildPid <= 0)
        {
            return true;
        }
        int status = 0;
        pid_t waited = -1;
        do
        {
            waited = ::waitpid(ChildPid, &status, 0);
        } while (waited < 0 && errno == EINTR);
        const int waitError = waited < 0 ? errno : 0;
        ChildPid = -1;

        if (waited < 0)
        {
            SetError(outError, std::string("waitpid failed for FFmpeg process: ") + std::strerror(waitError));
            return false;
        }
        if (WIFEXITED(status))
        {
            const int exitCode = WEXITSTATUS(status);
            if (exitCode != 0)
            {
                SetError(outError, "FFmpeg exited with code " + std::to_string(exitCode));
                return false;
            }
            return true;
        }
        if (WIFSIGNALED(status))
        {
            SetError(outError, "FFmpeg terminated by signal " + std::to_string(WTERMSIG(status)));
            return false;
        }
        SetError(outError, "FFmpeg exited abnormally");
        return false;
    }

    void Abort()
    {
        if (StdinWriteFd >= 0)
        {
            ::close(StdinWriteFd);
            StdinWriteFd = -1;
        }
        if (ChildPid > 0)
        {
            ::kill(ChildPid, SIGTERM);
            int status = 0;
            pid_t waited = -1;
            do
            {
                waited = ::waitpid(ChildPid, &status, 0);
            } while (waited < 0 && errno == EINTR);
            ChildPid = -1;
        }
    }
#endif
};

FfmpegPipeExporter::FfmpegPipeExporter() = default;

FfmpegPipeExporter::FfmpegPipeExporter(FilmPipePacketSink packetSink)
    : m_PacketSink(std::move(packetSink))
{
}

FfmpegPipeExporter::~FfmpegPipeExporter()
{
    if (m_Process)
    {
        m_Process->Abort();
    }
}

bool FfmpegPipeExporter::Begin(const FilmExportConfig& config, std::string* outError)
{
    if (m_Process)
    {
        m_Process->Abort();
        m_Process.reset();
    }
    m_Active = false;

    std::vector<std::string> args;
    if (!BuildFfmpegCommandArgs(config, args, outError))
    {
        return false;
    }

    if (!m_PacketSink)
    {
        auto process = std::make_unique<PipeProcess>();
        if (!process->Start(args, outError))
        {
            return false;
        }
        m_Process = std::move(process);
    }

    m_Config = config;
    m_CommandArgs = std::move(args);
    m_PipePixelFormat = SelectFfmpegPipePixelFormat(config);
    m_Active = true;
    return true;
}

bool FfmpegPipeExporter::WriteFrame(uint32_t /*frameIndex*/,
                                    std::span<const ColorLinear> rgbaPixels,
                                    std::string* outError)
{
    if (!m_Active)
    {
        SetError(outError, "FfmpegPipeExporter::Begin has not been called");
        return false;
    }
    const std::size_t expectedPixels = static_cast<std::size_t>(m_Config.Width) * static_cast<std::size_t>(m_Config.Height);
    if (rgbaPixels.size() != expectedPixels)
    {
        SetError(outError, "FFmpeg pipe pixel span size does not match Width * Height");
        return false;
    }
    if (!PackFrameForFfmpegPipe(rgbaPixels, m_PipePixelFormat, m_ScratchBytes, outError))
    {
        return false;
    }
    if (m_PacketSink)
    {
        return m_PacketSink(m_ScratchBytes, outError);
    }
    if (!m_Process)
    {
        SetError(outError, "FFmpeg subprocess pipe is not active");
        return false;
    }
    return m_Process->WriteAll(m_ScratchBytes, outError);
}

bool FfmpegPipeExporter::Finish(std::string* outError)
{
    m_Active = false;
    if (!m_Process)
    {
        return true;
    }
    const bool ok = m_Process->CloseAndWait(outError);
    m_Process.reset();
    return ok;
}

#ifdef __APPLE__
bool AvAssetWriterExportAdapter::BuildTargetConfig(const FilmExportConfig& config,
                                                   AvAssetWriterTargetConfig& outTarget,
                                                   std::string* outError)
{
    if (!ValidateCommonConfig(config, outError))
    {
        return false;
    }
    if (config.HdrPq10Bit && config.VideoCodec == FilmVideoCodec::H264)
    {
        SetError(outError, "HDR10 PQ AVAssetWriter output requires H.265 or ProRes");
        return false;
    }

    outTarget = AvAssetWriterTargetConfig{};
    outTarget.Width = config.Width;
    outTarget.Height = config.Height;
    outTarget.FrameRate = config.FrameRate;
    outTarget.UseHdrPq10Bit = config.HdrPq10Bit;
    outTarget.IncludeAlpha = config.IncludeAlpha;
    outTarget.OutputFileType = IsQuickTimeExtension(config.OutputPath) ? "com.apple.quicktime-movie" : "public.mpeg-4";

    switch (config.VideoCodec)
    {
    case FilmVideoCodec::ProRes422HQ:
        if (!IsQuickTimeExtension(config.OutputPath))
        {
            SetError(outError, "AVAssetWriter ProRes 422 HQ requires a .mov output path");
            return false;
        }
        outTarget.CodecFourCc = "apch";
        break;
    case FilmVideoCodec::ProRes4444:
        if (!IsQuickTimeExtension(config.OutputPath))
        {
            SetError(outError, "AVAssetWriter ProRes 4444 requires a .mov output path");
            return false;
        }
        outTarget.CodecFourCc = "ap4h";
        break;
    case FilmVideoCodec::H265:
        outTarget.CodecFourCc = "hvc1";
        break;
    case FilmVideoCodec::H264:
        outTarget.CodecFourCc = "avc1";
        break;
    }
    return true;
}
#endif

std::unique_ptr<IFilmExportBackend> CreateFilmExporter(FilmOutputFormat format, std::string* outError)
{
    switch (format)
    {
    case FilmOutputFormat::OpenExrSequence:
        return std::make_unique<ExrSequenceExporter>();
    case FilmOutputFormat::RawFloatSequence:
        return std::make_unique<RawSequenceExporter>();
    case FilmOutputFormat::FFmpegPipe:
        return std::make_unique<FfmpegPipeExporter>();
    case FilmOutputFormat::AVAssetWriterMacOS:
#ifdef __APPLE__
        return std::make_unique<AvAssetWriterExportAdapter>();
#else
        SetError(outError, "AVAssetWriter export backend is only available on macOS");
        return nullptr;
#endif
    }
    SetError(outError, "Unsupported film export format");
    return nullptr;
}

} // namespace GameEngine::Sequencer
