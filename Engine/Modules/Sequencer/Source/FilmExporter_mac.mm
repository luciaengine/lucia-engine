#include "Sequencer/FilmExporter.h"

#include "Mathematics/Interpolation.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numeric>
#include <system_error>

namespace GameEngine::Sequencer
{
namespace
{

constexpr auto kMaxInputReadyWait = std::chrono::milliseconds(5000);

void WriteErrorText(std::string* outError, const std::string& message)
{
    if (outError != nullptr)
    {
        *outError = message;
    }
}

std::string DescribeNsError(NSError* error)
{
    if (error == nil)
    {
        return "Unknown AVFoundation error";
    }
    NSString* description = [error localizedDescription];
    return description != nil ? std::string([description UTF8String]) : "Unknown AVFoundation error";
}

std::string DescribeNsException(NSException* exception)
{
    if (exception == nil)
    {
        return "Unknown AVFoundation exception";
    }
    NSString* reason = [exception reason];
    if (reason != nil && [reason length] > 0u)
    {
        return std::string([reason UTF8String]);
    }
    NSString* name = [exception name];
    return name != nil ? std::string([name UTF8String]) : "Unknown AVFoundation exception";
}

NSString* ResolveAVFileType(const std::string& fileTypeIdentifier)
{
    if (fileTypeIdentifier == "com.apple.quicktime-movie")
    {
        return AVFileTypeQuickTimeMovie;
    }
    return AVFileTypeMPEG4;
}

AVVideoCodecType ResolveAVCodecType(FilmVideoCodec codec)
{
    switch (codec)
    {
    case FilmVideoCodec::ProRes422HQ: return AVVideoCodecTypeAppleProRes422HQ;
    case FilmVideoCodec::ProRes4444: return AVVideoCodecTypeAppleProRes4444;
    case FilmVideoCodec::H265: return AVVideoCodecTypeHEVC;
    case FilmVideoCodec::H264:
    default:
        return AVVideoCodecTypeH264;
    }
}

void ComputeFrameRateFraction(double frameRate, int32_t& outNumerator, int32_t& outDenominator)
{
    if (std::abs(frameRate - (24000.0 / 1001.0)) < 0.002)
    {
        outNumerator = 24000;
        outDenominator = 1001;
        return;
    }
    if (std::abs(frameRate - (30000.0 / 1001.0)) < 0.002)
    {
        outNumerator = 30000;
        outDenominator = 1001;
        return;
    }
    if (std::abs(frameRate - (60000.0 / 1001.0)) < 0.002)
    {
        outNumerator = 60000;
        outDenominator = 1001;
        return;
    }

    constexpr double kScale = 1000.0;
    const double nearestWhole = std::round(frameRate);
    if (std::abs(frameRate - nearestWhole) < 1e-6 && nearestWhole >= 1.0 &&
        nearestWhole <= static_cast<double>(std::numeric_limits<int32_t>::max()))
    {
        outNumerator = static_cast<int32_t>(nearestWhole);
        outDenominator = 1;
        return;
    }

    const int64_t scaled = std::clamp<int64_t>(
        static_cast<int64_t>(std::llround(frameRate * kScale)),
        1,
        static_cast<int64_t>(std::numeric_limits<int32_t>::max()));
    const int64_t divisor = std::gcd(scaled, static_cast<int64_t>(1000));
    outNumerator = static_cast<int32_t>(scaled / divisor);
    outDenominator = static_cast<int32_t>(1000 / divisor);
}

uint8_t ConvertLinearChannelToSrgbByte(float value)
{
    const float clamped = Math::Clamp01(std::isfinite(value) ? value : 0.0f);
    const ColorSRGB srgb = ColorLinear(clamped, 0.0f, 0.0f, 1.0f).ToSRGB();
    return static_cast<uint8_t>(std::lround(Math::Clamp01(srgb.r) * 255.0f));
}

uint32_t ConvertChannelToUnorm10(float value)
{
    const float clamped = Math::Clamp01(std::isfinite(value) ? value : 0.0f);
    return static_cast<uint32_t>(std::lround(clamped * 1023.0f));
}

bool WaitUntilInputReady(AVAssetWriter* writer, AVAssetWriterInput* input, std::string* outError)
{
    const auto deadline = std::chrono::steady_clock::now() + kMaxInputReadyWait;
    while (!input.readyForMoreMediaData)
    {
        if (writer.status != AVAssetWriterStatusWriting)
        {
            WriteErrorText(outError, "AVAssetWriter stopped accepting frames: " + DescribeNsError(writer.error));
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline)
        {
            WriteErrorText(outError, "AVAssetWriterInput did not become ready within 5 seconds");
            return false;
        }
        [NSThread sleepForTimeInterval:0.001];
    }
    return true;
}

void AttachHdrPqColorAttachments(CVPixelBufferRef pixelBuffer)
{
    CVBufferSetAttachment(pixelBuffer, kCVImageBufferColorPrimariesKey,
                          kCVImageBufferColorPrimaries_ITU_R_2020, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixelBuffer, kCVImageBufferTransferFunctionKey,
                          kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(pixelBuffer, kCVImageBufferYCbCrMatrixKey,
                          kCVImageBufferYCbCrMatrix_ITU_R_2020, kCVAttachmentMode_ShouldPropagate);
}

} // namespace

struct AvAssetWriterExportAdapter::WriterState
{
    AVAssetWriter* Writer = nil;
    AVAssetWriterInput* VideoInput = nil;
    AVAssetWriterInputPixelBufferAdaptor* Adaptor = nil;
    FilmExportConfig Config{};
    int32_t FpsNumerator = 24;
    int32_t FpsDenominator = 1;
    CMTime FrameDuration = kCMTimeInvalid;
    CMTime LastFrameTime = kCMTimeInvalid;

    void Reset()
    {
        Adaptor = nil;
        VideoInput = nil;
        Writer = nil;
        FrameDuration = kCMTimeInvalid;
        LastFrameTime = kCMTimeInvalid;
    }
};

AvAssetWriterExportAdapter::AvAssetWriterExportAdapter() = default;

AvAssetWriterExportAdapter::~AvAssetWriterExportAdapter()
{
    @autoreleasepool
    {
        if (m_Active && m_WriterState && m_WriterState->Writer != nil)
        {
            [m_WriterState->Writer cancelWriting];
        }
        if (m_WriterState)
        {
            m_WriterState->Reset();
        }
        m_Active = false;
    }
}

bool AvAssetWriterExportAdapter::Begin(const FilmExportConfig& config, std::string* outError)
{
    @autoreleasepool
    {
        if (m_Active)
        {
            Finish(nullptr);
        }
        if (!BuildTargetConfig(config, m_TargetConfig, outError))
        {
            return false;
        }
        if ((config.VideoCodec == FilmVideoCodec::H264 || config.VideoCodec == FilmVideoCodec::H265) &&
            ((config.Width & 1u) != 0u || (config.Height & 1u) != 0u))
        {
            WriteErrorText(outError, "H.264 and H.265 encoding require even Width and Height");
            return false;
        }
        if (config.VideoCodec == FilmVideoCodec::ProRes422HQ && (config.Width & 1u) != 0u)
        {
            WriteErrorText(outError, "ProRes 422 HQ encoding requires an even Width");
            return false;
        }

        const std::filesystem::path parentDir = config.OutputPath.parent_path();
        if (!parentDir.empty())
        {
            std::error_code dirError;
            std::filesystem::create_directories(parentDir, dirError);
            if (dirError)
            {
                WriteErrorText(outError, "Failed to create output directory: " + dirError.message());
                return false;
            }
        }

        std::error_code fileError;
        const bool exists = std::filesystem::exists(config.OutputPath, fileError);
        if (exists && !config.OverwriteOutput)
        {
            WriteErrorText(outError, "Output movie already exists and OverwriteOutput is false");
            return false;
        }
        if (exists)
        {
            std::filesystem::remove(config.OutputPath, fileError);
            if (fileError)
            {
                WriteErrorText(outError, "Failed to remove existing output movie: " + fileError.message());
                return false;
            }
        }

        NSString* nsPath = [NSString stringWithUTF8String:config.OutputPath.string().c_str()];
        if (nsPath == nil)
        {
            WriteErrorText(outError, "Output path is not valid UTF-8");
            return false;
        }
        NSURL* outputUrl = [NSURL fileURLWithPath:nsPath];
        NSString* fileType = ResolveAVFileType(m_TargetConfig.OutputFileType);

        NSError* writerError = nil;
        AVAssetWriter* writer = [[AVAssetWriter alloc] initWithURL:outputUrl fileType:fileType error:&writerError];
        if (writer == nil)
        {
            WriteErrorText(outError, "Failed to create AVAssetWriter: " + DescribeNsError(writerError));
            return false;
        }

        const bool isProRes = config.VideoCodec == FilmVideoCodec::ProRes422HQ ||
                              config.VideoCodec == FilmVideoCodec::ProRes4444;
        NSMutableDictionary* outputSettings = [NSMutableDictionary dictionaryWithDictionary:@{
            AVVideoCodecKey: ResolveAVCodecType(config.VideoCodec),
            AVVideoWidthKey: @(config.Width),
            AVVideoHeightKey: @(config.Height)
        }];

        if (!isProRes)
        {
            NSMutableDictionary* compression = [NSMutableDictionary dictionaryWithDictionary:@{
                AVVideoExpectedSourceFrameRateKey: @(std::max(1, static_cast<int>(std::round(config.FrameRate))))
            }];
            if (config.BitrateKbps > 0u)
            {
                compression[AVVideoAverageBitRateKey] = @(static_cast<uint64_t>(config.BitrateKbps) * 1000ull);
            }
            if (config.HdrPq10Bit && config.VideoCodec == FilmVideoCodec::H265)
            {
                compression[AVVideoProfileLevelKey] = (__bridge NSString*)kVTProfileLevel_HEVC_Main10_AutoLevel;
            }
            outputSettings[AVVideoCompressionPropertiesKey] = compression;
        }

        if (config.HdrPq10Bit)
        {
            outputSettings[AVVideoColorPropertiesKey] = @{
                AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_2020,
                AVVideoTransferFunctionKey: AVVideoTransferFunction_SMPTE_ST_2084_PQ,
                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_2020
            };
        }
        else
        {
            outputSettings[AVVideoColorPropertiesKey] = @{
                AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2
            };
        }

        AVAssetWriterInput* videoInput = nil;
        @try
        {
            videoInput = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                            outputSettings:outputSettings];
        }
        @catch (NSException* exception)
        {
            WriteErrorText(outError, "AVAssetWriterInput rejected settings: " + DescribeNsException(exception));
            return false;
        }
        videoInput.expectsMediaDataInRealTime = NO;

        const OSType pixelFormatType =
            config.HdrPq10Bit ? kCVPixelFormatType_ARGB2101010LEPacked : kCVPixelFormatType_32BGRA;
        NSDictionary* pixelAttributes = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(pixelFormatType),
            (NSString*)kCVPixelBufferWidthKey: @(config.Width),
            (NSString*)kCVPixelBufferHeightKey: @(config.Height),
            (NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}
        };
        AVAssetWriterInputPixelBufferAdaptor* adaptor =
            [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:videoInput
                                                                             sourcePixelBufferAttributes:pixelAttributes];
        if (![writer canAddInput:videoInput])
        {
            WriteErrorText(outError, "AVAssetWriter cannot add video input for requested codec");
            return false;
        }
        [writer addInput:videoInput];

        if (![writer startWriting])
        {
            WriteErrorText(outError, "AVAssetWriter::startWriting failed: " + DescribeNsError(writer.error));
            return false;
        }
        [writer startSessionAtSourceTime:kCMTimeZero];

        auto state = std::make_unique<WriterState>();
        state->Writer = writer;
        state->VideoInput = videoInput;
        state->Adaptor = adaptor;
        state->Config = config;
        ComputeFrameRateFraction(config.FrameRate, state->FpsNumerator, state->FpsDenominator);
        state->FrameDuration = CMTimeMake(state->FpsDenominator, state->FpsNumerator);
        state->LastFrameTime = kCMTimeInvalid;

        m_WriterState = std::move(state);
        m_Active = true;
        return true;
    }
}

bool AvAssetWriterExportAdapter::WriteFrame(uint32_t frameIndex,
                                            std::span<const ColorLinear> rgbaPixels,
                                            std::string* outError)
{
    @autoreleasepool
    {
        if (!m_Active || !m_WriterState || m_WriterState->Writer == nil ||
            m_WriterState->VideoInput == nil || m_WriterState->Adaptor == nil)
        {
            WriteErrorText(outError, "AVAssetWriterExportAdapter is not active");
            return false;
        }

        const FilmExportConfig& config = m_WriterState->Config;
        const std::size_t expectedPixels =
            static_cast<std::size_t>(config.Width) * static_cast<std::size_t>(config.Height);
        if (rgbaPixels.size() != expectedPixels)
        {
            WriteErrorText(outError, "AVAssetWriter pixel span size does not match Width * Height");
            return false;
        }

        if (!WaitUntilInputReady(m_WriterState->Writer, m_WriterState->VideoInput, outError))
        {
            return false;
        }

        CVPixelBufferRef pixelBuffer = nullptr;
        const CVReturn allocResult = CVPixelBufferPoolCreatePixelBuffer(
            kCFAllocatorDefault, m_WriterState->Adaptor.pixelBufferPool, &pixelBuffer);
        if (allocResult != kCVReturnSuccess || pixelBuffer == nullptr)
        {
            WriteErrorText(outError, "Failed to allocate CVPixelBuffer for AVAssetWriter frame");
            return false;
        }

        if (config.HdrPq10Bit)
        {
            AttachHdrPqColorAttachments(pixelBuffer);
        }

        CVPixelBufferLockBaseAddress(pixelBuffer, 0);
        auto* dstBase = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(pixelBuffer));
        const std::size_t dstStride = CVPixelBufferGetBytesPerRow(pixelBuffer);
        for (uint32_t rowIndex = 0u; rowIndex < config.Height; ++rowIndex)
        {
            const std::size_t srcRowOffset = static_cast<std::size_t>(rowIndex) * static_cast<std::size_t>(config.Width);
            uint8_t* dstRow = dstBase + static_cast<std::size_t>(rowIndex) * dstStride;
            if (config.HdrPq10Bit)
            {
                auto* out32 = reinterpret_cast<uint32_t*>(dstRow);
                for (uint32_t colIndex = 0u; colIndex < config.Width; ++colIndex)
                {
                    const ColorLinear& pixel = rgbaPixels[srcRowOffset + colIndex];
                    const uint32_t r10 = ConvertChannelToUnorm10(pixel.r);
                    const uint32_t g10 = ConvertChannelToUnorm10(pixel.g);
                    const uint32_t b10 = ConvertChannelToUnorm10(pixel.b);
                    const uint32_t a2 = config.IncludeAlpha
                        ? static_cast<uint32_t>(std::lround(Math::Clamp01(std::isfinite(pixel.a) ? pixel.a : 0.0f) * 3.0f))
                        : 3u;
                    out32[colIndex] = (a2 << 30u) | (r10 << 20u) | (g10 << 10u) | b10;
                }
            }
            else
            {
                for (uint32_t colIndex = 0u; colIndex < config.Width; ++colIndex)
                {
                    const ColorLinear& pixel = rgbaPixels[srcRowOffset + colIndex];
                    const std::size_t byteOffset = static_cast<std::size_t>(colIndex) * 4u;
                    dstRow[byteOffset + 0u] = ConvertLinearChannelToSrgbByte(pixel.b);
                    dstRow[byteOffset + 1u] = ConvertLinearChannelToSrgbByte(pixel.g);
                    dstRow[byteOffset + 2u] = ConvertLinearChannelToSrgbByte(pixel.r);
                    dstRow[byteOffset + 3u] = config.IncludeAlpha
                        ? static_cast<uint8_t>(std::lround(Math::Clamp01(std::isfinite(pixel.a) ? pixel.a : 0.0f) * 255.0f))
                        : 255u;
                }
            }
        }
        CVPixelBufferUnlockBaseAddress(pixelBuffer, 0);

        CMTime frameTime = CMTimeMake(
            static_cast<int64_t>(frameIndex) * static_cast<int64_t>(m_WriterState->FpsDenominator),
            m_WriterState->FpsNumerator);
        if (CMTIME_IS_VALID(m_WriterState->LastFrameTime) &&
            CMTimeCompare(frameTime, m_WriterState->LastFrameTime) <= 0)
        {
            frameTime = CMTimeAdd(m_WriterState->LastFrameTime, m_WriterState->FrameDuration);
        }

        const bool appended = [m_WriterState->Adaptor appendPixelBuffer:pixelBuffer withPresentationTime:frameTime];
        CVPixelBufferRelease(pixelBuffer);
        if (!appended)
        {
            WriteErrorText(outError, "AVAssetWriter rejected video frame: " + DescribeNsError(m_WriterState->Writer.error));
            return false;
        }

        m_WriterState->LastFrameTime = frameTime;
        return true;
    }
}

bool AvAssetWriterExportAdapter::Finish(std::string* outError)
{
    @autoreleasepool
    {
        if (!m_Active || !m_WriterState || m_WriterState->Writer == nil)
        {
            if (m_WriterState)
            {
                m_WriterState->Reset();
            }
            m_Active = false;
            return true;
        }

        AVAssetWriter* writer = m_WriterState->Writer;
        AVAssetWriterInput* videoInput = m_WriterState->VideoInput;
        if (CMTIME_IS_VALID(m_WriterState->LastFrameTime))
        {
            const CMTime endTime = CMTimeAdd(m_WriterState->LastFrameTime, m_WriterState->FrameDuration);
            [writer endSessionAtSourceTime:endTime];
        }
        [videoInput markAsFinished];

        dispatch_semaphore_t finishedSemaphore = dispatch_semaphore_create(0);
        [writer finishWritingWithCompletionHandler:^{
            dispatch_semaphore_signal(finishedSemaphore);
        }];
        dispatch_semaphore_wait(finishedSemaphore, DISPATCH_TIME_FOREVER);

        const bool completed = (writer.status == AVAssetWriterStatusCompleted);
        if (!completed)
        {
            WriteErrorText(outError, "AVAssetWriter failed to finalize movie: " + DescribeNsError(writer.error));
        }

        m_WriterState->Reset();
        m_Active = false;
        return completed;
    }
}

} // namespace GameEngine::Sequencer
