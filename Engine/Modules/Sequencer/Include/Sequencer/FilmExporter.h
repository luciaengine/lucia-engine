#pragma once

#include "Types/Color.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Sequencer
{

/// Precision for uncompressed OpenEXR and raw float sequence frames.
enum class FilmPixelType : uint8_t
{
    Half16,
    Float32
};

/// Codec targets supported by the FFmpeg rawvideo pipe builder and platform adapters.
enum class FilmVideoCodec : uint8_t
{
    ProRes422HQ,
    ProRes4444,
    H264,
    H265
};

/// Output container/backend kind for cinematic frame export.
enum class FilmOutputFormat : uint8_t
{
    OpenExrSequence,
    RawFloatSequence,
    FFmpegPipe,
    AVAssetWriterMacOS
};

/// Raw pixel layout streamed over an FFmpeg stdin pipe.
enum class FilmPipePixelFormat : uint8_t
{
    Rgba8,
    Rgba16Le
};

/// Configuration shared across film exporter backends.
struct FilmExportConfig
{
    /// Output directory (for image/raw sequences) or movie file path (for video backends).
    std::filesystem::path OutputPath;
    /// Base filename prefix used for sequence outputs (e.g. "shot_01" -> "shot_01_000000.exr").
    std::string SequencePrefix = "frame";
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    double FrameRate = 24.0;
    FilmOutputFormat Format = FilmOutputFormat::OpenExrSequence;
    FilmPixelType PixelType = FilmPixelType::Half16;
    FilmVideoCodec VideoCodec = FilmVideoCodec::ProRes422HQ;
    /// Target bitrate in kbit/s for H.264/H.265; 0 selects constant quality (Crf).
    uint32_t BitrateKbps = 0u;
    /// Constant rate factor for H.264/H.265 when BitrateKbps is 0.
    uint32_t Crf = 18u;
    /// Retains alpha (RGBA OpenEXR, ProRes 4444 yuva444p10le).
    bool IncludeAlpha = true;
    /// Signals BT.2020 + SMPTE ST 2084 (PQ) 10-bit delivery metadata (supported for H.265 and ProRes).
    bool HdrPq10Bit = false;
    /// Explicit FFmpeg executable name or path used by BuildFfmpegCommandArgs.
    std::filesystem::path FfmpegExecutable = "ffmpeg";
    /// Passes -y when true or -n when false to FFmpeg.
    bool OverwriteOutput = true;
};

/// Callback receiving packed rawvideo frame bytes from FfmpegPipeExporter.
using FilmPipePacketSink = std::function<bool(std::span<const uint8_t> bytes, std::string* outError)>;

/// Encodes a linear RGBA32F frame into an uncompressed OpenEXR 2.0 scanline container
/// (magic 0x76 0x2F 0x31 0x01, version 2, NO_COMPRESSION, INCREASING_Y, alphabetical channels,
/// pixelAspectRatio, screenWindowCenter/Width, and framesPerSecond rational metadata).
/// Returns an empty vector and sets `outError` when inputs are invalid.
std::vector<uint8_t> EncodeUncompressedExrScanline(uint32_t width,
                                                   uint32_t height,
                                                   std::span<const ColorLinear> rgbaPixels,
                                                   FilmPixelType pixelType,
                                                   bool includeAlpha,
                                                   double frameRate = 24.0,
                                                   std::string* outError = nullptr);

/// Selects the canonical FFmpeg rawvideo pipe pixel format for a codec and HDR mode.
FilmPipePixelFormat SelectFfmpegPipePixelFormat(const FilmExportConfig& config);

/// Builds a shell-free argv vector for piping rawvideo frames into FFmpeg.
/// Supports ProRes 422 HQ, ProRes 4444, H.264, and H.265 with BT.709 or BT.2020/PQ color tags.
bool BuildFfmpegCommandArgs(const FilmExportConfig& config,
                            std::vector<std::string>& outArgs,
                            std::string* outError = nullptr);

/// Packs linear (or pre-encoded HDR PQ) RGBA32F pixels into FFmpeg rawvideo stdin bytes
/// (sRGB-clamped RGBA8 or normalized linear/code-value RGBA16LE).
bool PackFrameForFfmpegPipe(std::span<const ColorLinear> rgbaPixels,
                            FilmPipePixelFormat format,
                            std::vector<uint8_t>& outBytes,
                            std::string* outError = nullptr);

/// Abstract interface for cinematic frame and movie sequence exporters.
class IFilmExportBackend
{
public:
    virtual ~IFilmExportBackend() = default;

    /// Opens or initializes the export target for frames matching `config`.
    virtual bool Begin(const FilmExportConfig& config, std::string* outError = nullptr) = 0;

    /// Exports one linear RGBA32F frame at `frameIndex`.
    virtual bool WriteFrame(uint32_t frameIndex,
                            std::span<const ColorLinear> rgbaPixels,
                            std::string* outError = nullptr) = 0;

    /// Flushes and finalizes the export target.
    virtual bool Finish(std::string* outError = nullptr) = 0;

    /// Returns the format identifier implemented by this backend.
    virtual FilmOutputFormat GetFormat() const = 0;
};

/// Writes an uncompressed OpenEXR scanline sequence (`<OutputPath>/<prefix>_000000.exr`).
class ExrSequenceExporter final : public IFilmExportBackend
{
public:
    bool Begin(const FilmExportConfig& config, std::string* outError = nullptr) override;
    bool WriteFrame(uint32_t frameIndex,
                    std::span<const ColorLinear> rgbaPixels,
                    std::string* outError = nullptr) override;
    bool Finish(std::string* outError = nullptr) override;
    FilmOutputFormat GetFormat() const override { return FilmOutputFormat::OpenExrSequence; }

private:
    FilmExportConfig m_Config{};
    bool m_Active = false;
};

/// Writes raw interleaved float32 (.f32) or half16 (.f16) RGBA sequences without container overhead.
class RawSequenceExporter final : public IFilmExportBackend
{
public:
    bool Begin(const FilmExportConfig& config, std::string* outError = nullptr) override;
    bool WriteFrame(uint32_t frameIndex,
                    std::span<const ColorLinear> rgbaPixels,
                    std::string* outError = nullptr) override;
    bool Finish(std::string* outError = nullptr) override;
    FilmOutputFormat GetFormat() const override { return FilmOutputFormat::RawFloatSequence; }

private:
    FilmExportConfig m_Config{};
    bool m_Active = false;
};

/// Validates FFmpeg export configuration, builds the argv command protocol, and streams packed
/// rawvideo frames into a caller-supplied pipe sink or directly to an FFmpeg child process stdin
/// pipe without shell command interpolation.
class FfmpegPipeExporter final : public IFilmExportBackend
{
public:
    FfmpegPipeExporter();
    explicit FfmpegPipeExporter(FilmPipePacketSink packetSink);
    ~FfmpegPipeExporter() override;

    FfmpegPipeExporter(const FfmpegPipeExporter&) = delete;
    FfmpegPipeExporter& operator=(const FfmpegPipeExporter&) = delete;

    bool Begin(const FilmExportConfig& config, std::string* outError = nullptr) override;
    bool WriteFrame(uint32_t frameIndex,
                    std::span<const ColorLinear> rgbaPixels,
                    std::string* outError = nullptr) override;
    bool Finish(std::string* outError = nullptr) override;
    FilmOutputFormat GetFormat() const override { return FilmOutputFormat::FFmpegPipe; }

    /// Returns the argv vector constructed by the last successful Begin call.
    const std::vector<std::string>& GetCommandArgs() const { return m_CommandArgs; }
    FilmPipePixelFormat GetPipePixelFormat() const { return m_PipePixelFormat; }

private:
    struct PipeProcess;

    FilmPipePacketSink m_PacketSink;
    std::unique_ptr<PipeProcess> m_Process;
    FilmExportConfig m_Config{};
    std::vector<std::string> m_CommandArgs;
    std::vector<uint8_t> m_ScratchBytes;
    FilmPipePixelFormat m_PipePixelFormat = FilmPipePixelFormat::Rgba8;
    bool m_Active = false;
};

#ifdef __APPLE__
/// Resolved AVAssetWriter target metadata derived from FilmExportConfig on macOS.
/// Kept in pure C++ so headers remain includable without Objective-C++.
struct AvAssetWriterTargetConfig
{
    std::string OutputFileType;
    std::string CodecFourCc;
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    double FrameRate = 24.0;
    bool RequireHardwareAcceleration = true;
    bool UseHdrPq10Bit = false;
    bool IncludeAlpha = false;
};

/// macOS AVAssetWriter exporter backed by AVFoundation (ProRes 422 HQ, ProRes 4444, H.264, HEVC).
class AvAssetWriterExportAdapter final : public IFilmExportBackend
{
public:
    AvAssetWriterExportAdapter();
    ~AvAssetWriterExportAdapter() override;

    AvAssetWriterExportAdapter(const AvAssetWriterExportAdapter&) = delete;
    AvAssetWriterExportAdapter& operator=(const AvAssetWriterExportAdapter&) = delete;

    bool Begin(const FilmExportConfig& config, std::string* outError = nullptr) override;
    bool WriteFrame(uint32_t frameIndex,
                    std::span<const ColorLinear> rgbaPixels,
                    std::string* outError = nullptr) override;
    bool Finish(std::string* outError = nullptr) override;
    FilmOutputFormat GetFormat() const override { return FilmOutputFormat::AVAssetWriterMacOS; }

    /// Converts `config` into a validated AVAssetWriter target descriptor.
    static bool BuildTargetConfig(const FilmExportConfig& config,
                                  AvAssetWriterTargetConfig& outTarget,
                                  std::string* outError = nullptr);

    const AvAssetWriterTargetConfig& GetTargetConfig() const { return m_TargetConfig; }

private:
    struct WriterState;

    AvAssetWriterTargetConfig m_TargetConfig{};
    std::unique_ptr<WriterState> m_WriterState;
    bool m_Active = false;
};
#endif

/// Instantiates a film exporter backend for `format`. On non-Apple platforms requesting
/// `AVAssetWriterMacOS` returns nullptr and populates `outError`.
std::unique_ptr<IFilmExportBackend> CreateFilmExporter(FilmOutputFormat format,
                                                       std::string* outError = nullptr);

} // namespace GameEngine::Sequencer
