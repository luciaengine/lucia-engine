#pragma once

#include "UI/UIElement.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Editor::LucAi
{
/// True for audio extensions supported by the AI Board inline player and waveform view.
bool IsAudioFile(const std::filesystem::path& path);

/// Formats playback seconds as "M:SS".
std::string FormatMediaTime(float seconds);

struct AudioWaveformData
{
    bool Ready = false;
    bool Failed = false;
    bool HasAudio = false;
    float DurationSeconds = 0.0f;
    std::vector<float> Peaks; // normalized [0, 1]
};

/// Caches normalized peak amplitude arrays decoded asynchronously on a bounded job channel.
/// Supports standalone audio files (.wav/.mp3/.flac/.ogg) via miniaudio and video files
/// (.mp4) via FFmpeg's audio stream extractor.
class BoardAudioWaveformCache
{
public:
    static BoardAudioWaveformCache& Get();

    /// Returns cached waveform state immediately. If missing and not yet queued, starts a
    /// background extraction job and invokes `onReady` (on a worker thread; marshal to UI
    /// safely or poll `Query()`).
    AudioWaveformData QueryOrRequest(const std::filesystem::path& path, int buckets = 96);

    /// Releases the background job channel while the engine job system is still alive.
    /// Safe to call more than once.
    void Shutdown();

    /// Synchronously extracts peaks from `path` (used by background jobs and unit tests).
    static bool ExtractPeaksSync(const std::filesystem::path& path, int buckets,
                                 std::vector<float>& outPeaks, float& outDurationSeconds);

private:
    BoardAudioWaveformCache();
    ~BoardAudioWaveformCache();
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

/// Single shared audio preview player for AI Board audio nodes (miniaudio).
/// Safely tracks playback time without opening an OS audio device when unavailable.
class BoardAudioPreviewPlayer
{
public:
    static BoardAudioPreviewPlayer& Get();

    /// Toggles playback when `path` is already loaded; otherwise loads and starts playing it.
    bool TogglePlay(const std::filesystem::path& path);
    void Pause();
    void Stop();
    void Seek(float timeSeconds);

    /// Plays a brief fade-windowed audio grain around `timeSeconds` for scrub feedback.
    void ScrubAudio(const std::filesystem::path& path, float timeSeconds);
    void StopScrubAudio();
    bool IsScrubGrainActive() const;

    /// Synchronously extracts resampled mono float PCM (used by scrub jobs and unit tests).
    static bool ExtractMonoPcmSync(const std::filesystem::path& path, int targetSampleRate,
                                   float maxDurationSeconds, std::vector<float>& outSamples,
                                   float& outDurationSeconds);

    bool IsLoaded(const std::filesystem::path& path) const;
    bool IsPlaying(const std::filesystem::path& path) const;
    bool IsPlayingAny() const;
    std::filesystem::path GetCurrentPath() const;
    float GetCurrentTime() const;
    float GetDuration() const;

private:
    BoardAudioPreviewPlayer();
    ~BoardAudioPreviewPlayer();
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

/// Compact waveform visualization bar with a playhead cursor and click/drag scrubbing.
class AudioWaveformBar final : public UIElement
{
public:
    using SeekCallback = std::function<void(float ratio, bool isMove)>;
    using SimpleSeekCallback = std::function<void(float ratio)>;
    using DragEndCallback = std::function<void()>;

    explicit AudioWaveformBar(SeekCallback onSeek = {});
    explicit AudioWaveformBar(SimpleSeekCallback onSeek);

    void SetPeaks(std::vector<float> peaks);
    void SetProgress(float ratio); // [0, 1]
    void SetAccentColor(uint32_t argb);
    void SetDrawBackground(bool draw) { m_DrawBackground = draw; }
    void SetStatusText(std::string text);
    void SetOnSeek(SeekCallback onSeek) { m_OnSeek = std::move(onSeek); }
    void SetOnSeek(SimpleSeekCallback onSeek)
    {
        if (onSeek)
            m_OnSeek = [cb = std::move(onSeek)](float ratio, bool) { cb(ratio); };
        else
            m_OnSeek = {};
    }
    void SetOnDragEnd(DragEndCallback onDragEnd) { m_OnDragEnd = std::move(onDragEnd); }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& style,
                              float x, float y, float w, float h) override;

private:
    void SeekAtScreenX(float screenX, bool isMove);

    std::vector<float> m_Peaks;
    float m_Progress = 0.0f;
    float m_LastDragRatio = -1.0f;
    uint32_t m_AccentArgb = 0xFF4A9EFFu;
    std::string m_StatusText;
    bool m_Dragging = false;
    bool m_DrawBackground = true;
    SeekCallback m_OnSeek;
    DragEndCallback m_OnDragEnd;
};
} // namespace GameEngine::Editor::LucAi
