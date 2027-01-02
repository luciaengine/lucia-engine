#pragma once

#include "Video/VideoPlayer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Video
{

// FFmpeg video decoder shared by Windows/Linux and the macOS fallback for
// streams that AVFoundation color-converts incorrectly (e.g. H.264 High 4:4:4
// Predictive / planar RGB `gbrp`).
class FfmpegVideoPlayer
{
public:
    FfmpegVideoPlayer();
    ~FfmpegVideoPlayer();

    FfmpegVideoPlayer(const FfmpegVideoPlayer&) = delete;
    FfmpegVideoPlayer& operator=(const FfmpegVideoPlayer&) = delete;

    bool Load(const std::string& path);
    void Unload();
    bool IsLoaded() const;

    void Play();
    void Pause();
    void Stop();
    bool IsPlaying() const;

    void SetMuted(bool muted);
    bool IsMuted() const;
    bool HasAudio() const;

    void SetLoop(bool loop);
    bool IsLooping() const;

    void SetPlaybackSpeed(float speed);
    float GetPlaybackSpeed() const;

    float GetDuration() const;
    float GetCurrentTime() const;
    void Seek(float timeSeconds);

    int GetWidth() const;
    int GetHeight() const;
    VideoPixelFormat GetFramePixelFormat() const;

    bool PollNewFrame();
    bool WaitForFrame(float timeoutSeconds);
    const uint8_t* AcquireFramePointer(size_t* outSizeBytes);
    void GetFramePixels(uint8_t* outPixels);
    void GetFrameRGBA(uint8_t* outPixels);

    uint64_t GetPublishedFrameCount() const;
    uint64_t GetAcquiredFrameCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

bool ExtractThumbnailFrameRgbaFfmpeg(const std::string& path, int maxLongEdge,
                                     std::vector<uint8_t>& outRgba,
                                     int& outWidth, int& outHeight);

bool ExtractAudioWaveformPeaksFfmpeg(const std::string& path, int maxBuckets,
                                     std::vector<float>& outPeaks,
                                     float& outDurationSeconds);

bool ExtractAudioMonoPcmFfmpeg(const std::string& path, int targetSampleRate,
                               float maxDurationSeconds,
                               std::vector<float>& outSamples,
                               float& outDurationSeconds);

bool ExtractEmbeddedSubtitlesFfmpeg(const std::string& path,
                                    std::vector<VideoSubtitleTrack>& outTracks);

} // namespace GameEngine::Video
