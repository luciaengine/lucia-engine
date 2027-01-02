#include "BoardAudioMedia.h"

#include "Audio/AudioDecoderConfig.h"
#include "Core/Engine.h"
#include "JobSystem/JobChannel.h"
#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"
#include "Types/PathUtils.h"
#include "UI/ThemeAccent.h"
#include "UI/UIEvents.h"
#include "UI/UIPrimitive.h"
#include "Video/VideoPlayer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <system_error>

namespace GameEngine::Editor::LucAi
{
namespace
{
std::string MakeFileKey(const std::filesystem::path& path, std::uintmax_t& outSize,
                        std::filesystem::file_time_type::rep& outTicks)
{
    outSize = 0;
    outTicks = 0;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
        return {};
    outSize = std::filesystem::file_size(path, ec);
    if (ec)
        outSize = 0;
    ec.clear();
    const auto mtime = std::filesystem::last_write_time(path, ec);
    if (!ec)
        outTicks = mtime.time_since_epoch().count();
    return PathToUtf8(path);
}

bool ExtractPeaksMiniaudio(const std::filesystem::path& path, int maxBuckets,
                           std::vector<float>& outPeaks, float& outDurationSeconds)
{
    outPeaks.clear();
    outDurationSeconds = 0.0f;

    const std::string utf8 = PathToUtf8(path);
    ma_decoder_config config = Audio::MakeDecoderConfig();
    ma_decoder decoder{};
    if (ma_decoder_init_file(utf8.c_str(), &config, &decoder) != MA_SUCCESS)
        return false;

    const ma_uint32 channels = std::max<ma_uint32>(1u, decoder.outputChannels);
    const ma_uint32 sampleRate = std::max<ma_uint32>(1u, decoder.outputSampleRate);
    ma_uint64 totalFrames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
    const int buckets = std::clamp(maxBuckets, 8, 512);

    std::vector<float> directBuckets(static_cast<size_t>(buckets), 0.0f);
    std::vector<float> chunkPeaks;
    constexpr ma_uint64 kReadFrames = 4096;
    std::vector<float> buffer(static_cast<size_t>(kReadFrames) * static_cast<size_t>(channels));
    ma_uint64 framesProcessed = 0;
    const ma_uint64 maxFrames = static_cast<ma_uint64>(sampleRate) * 1800ull; // cap at 30 min
    constexpr ma_uint64 kChunkFrames = 512;
    ma_uint64 chunkCursor = 0;
    float chunkMax = 0.0f;

    while (framesProcessed < maxFrames)
    {
        ma_uint64 framesRead = 0;
        const ma_result res = ma_decoder_read_pcm_frames(&decoder, buffer.data(), kReadFrames, &framesRead);
        if (framesRead == 0)
            break;
        const ma_uint64 step = std::max<ma_uint64>(1u, framesRead / 128u);
        for (ma_uint64 f = 0; f < framesRead; f += step)
        {
            float peak = 0.0f;
            const size_t base = static_cast<size_t>(f) * static_cast<size_t>(channels);
            for (ma_uint32 c = 0; c < channels; ++c)
                peak = std::max(peak, std::abs(buffer[base + c]));
            if (totalFrames > 0)
            {
                const int idx = std::clamp(
                    static_cast<int>((static_cast<double>(framesProcessed + f) / static_cast<double>(totalFrames)) * buckets),
                    0, buckets - 1);
                directBuckets[static_cast<size_t>(idx)] = std::max(directBuckets[static_cast<size_t>(idx)], peak);
            }
            chunkMax = std::max(chunkMax, peak);
            chunkCursor += step;
            if (chunkCursor >= kChunkFrames)
            {
                if (chunkPeaks.size() < 65536)
                    chunkPeaks.push_back(chunkMax);
                chunkCursor = 0;
                chunkMax = 0.0f;
            }
        }
        framesProcessed += framesRead;
        if (res != MA_SUCCESS)
            break;
    }

    ma_decoder_uninit(&decoder);

    if (framesProcessed == 0)
        return false;

    if (chunkCursor > 0 && chunkPeaks.size() < 65536)
        chunkPeaks.push_back(chunkMax);

    std::vector<float> result(static_cast<size_t>(buckets), 0.0f);
    if (totalFrames > 0)
    {
        result = std::move(directBuckets);
        outDurationSeconds = static_cast<float>(static_cast<double>(totalFrames) / static_cast<double>(sampleRate));
    }
    else if (!chunkPeaks.empty())
    {
        for (size_t i = 0; i < chunkPeaks.size(); ++i)
        {
            const int idx = std::clamp(
                static_cast<int>((static_cast<double>(i) / static_cast<double>(chunkPeaks.size())) * buckets),
                0, buckets - 1);
            result[static_cast<size_t>(idx)] = std::max(result[static_cast<size_t>(idx)], chunkPeaks[i]);
        }
        outDurationSeconds = static_cast<float>(static_cast<double>(framesProcessed) / static_cast<double>(sampleRate));
    }

    float maxPeak = 0.0f;
    for (float v : result)
        maxPeak = std::max(maxPeak, v);
    if (maxPeak > 1e-4f)
    {
        for (float& v : result)
            v = Math::Clamp01(v / maxPeak);
    }

    outPeaks = std::move(result);
    return true;
}

constexpr int kScrubSampleRate = 24000;
constexpr size_t kScrubGrainFrames = 1800u;   // 75 ms
constexpr size_t kScrubFadeInFrames = 96u;    // 4 ms
constexpr size_t kScrubFadeOutFrames = 360u;  // 15 ms
constexpr float kScrubMaxDurationSeconds = 300.0f;
constexpr size_t kMaxScrubCacheEntries = 4u;
constexpr float kScrubPi = 3.14159265358979323846f;

bool ExtractMonoPcmMiniaudio(const std::filesystem::path& path, int targetSampleRate,
                             float maxDurationSeconds, std::vector<float>& outSamples,
                             float& outDurationSeconds)
{
    outSamples.clear();
    outDurationSeconds = 0.0f;

    const int targetRate = std::clamp(targetSampleRate, 8000, 48000);
    const float maxDur = std::clamp(maxDurationSeconds, 1.0f, 300.0f);
    const size_t maxOutSamples = static_cast<size_t>(static_cast<double>(maxDur) * static_cast<double>(targetRate));

    const std::string utf8 = PathToUtf8(path);
    ma_decoder_config config = Audio::MakeDecoderConfig();
    ma_decoder decoder{};
    if (ma_decoder_init_file(utf8.c_str(), &config, &decoder) != MA_SUCCESS)
        return false;

    const ma_uint32 channels = std::max<ma_uint32>(1u, decoder.outputChannels);
    const ma_uint32 srcRate = std::max<ma_uint32>(1u, decoder.outputSampleRate);
    ma_uint64 totalFrames = 0;
    ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
    if (totalFrames > 0)
    {
        const double estDur = static_cast<double>(totalFrames) / static_cast<double>(srcRate);
        outSamples.reserve(std::min(maxOutSamples, static_cast<size_t>(estDur * targetRate) + 64u));
    }

    const double step = static_cast<double>(srcRate) / static_cast<double>(targetRate);
    double srcPos = 0.0;
    ma_uint64 framesProcessed = 0;
    float prevSample = 0.0f;
    bool hasPrevSample = false;
    constexpr ma_uint64 kReadFrames = 4096;
    std::vector<float> buffer(static_cast<size_t>(kReadFrames) * static_cast<size_t>(channels));

    while (outSamples.size() < maxOutSamples)
    {
        ma_uint64 framesRead = 0;
        const ma_result res = ma_decoder_read_pcm_frames(&decoder, buffer.data(), kReadFrames, &framesRead);
        if (framesRead == 0)
            break;
        const ma_uint64 frameStart = framesProcessed;
        const ma_uint64 frameEnd = frameStart + framesRead;
        const float invCh = 1.0f / static_cast<float>(channels);
        while (outSamples.size() < maxOutSamples && srcPos < static_cast<double>(frameEnd))
        {
            const double localPos = srcPos - static_cast<double>(frameStart);
            float sample = 0.0f;
            if (localPos < 0.0 && hasPrevSample)
            {
                float cur0 = 0.0f;
                for (ma_uint32 c = 0; c < channels; ++c)
                    cur0 += buffer[c];
                cur0 *= invCh;
                sample = Math::Lerp(prevSample, cur0, Math::Clamp01(static_cast<float>(localPos + 1.0)));
            }
            else
            {
                const ma_uint64 idx0 = std::min<ma_uint64>(framesRead - 1u, static_cast<ma_uint64>(std::max(0.0, localPos)));
                const ma_uint64 idx1 = std::min<ma_uint64>(framesRead - 1u, idx0 + 1u);
                const float frac = Math::Clamp01(static_cast<float>(localPos - static_cast<double>(idx0)));
                float s0 = 0.0f;
                float s1 = 0.0f;
                const size_t base0 = static_cast<size_t>(idx0) * static_cast<size_t>(channels);
                const size_t base1 = static_cast<size_t>(idx1) * static_cast<size_t>(channels);
                for (ma_uint32 c = 0; c < channels; ++c)
                {
                    s0 += buffer[base0 + c];
                    s1 += buffer[base1 + c];
                }
                sample = s0 * invCh + (s1 - s0) * invCh * frac;
            }
            outSamples.push_back(std::clamp(sample, -1.0f, 1.0f));
            srcPos += step;
        }
        float last = 0.0f;
        const size_t lastBase = static_cast<size_t>(framesRead - 1u) * static_cast<size_t>(channels);
        for (ma_uint32 c = 0; c < channels; ++c)
            last += buffer[lastBase + c];
        prevSample = last * invCh;
        hasPrevSample = true;
        framesProcessed = frameEnd;
        if (res != MA_SUCCESS)
            break;
    }

    ma_decoder_uninit(&decoder);
    if (outSamples.empty())
        return false;
    const ma_uint64 durFrames = totalFrames > 0 ? totalFrames : framesProcessed;
    outDurationSeconds = static_cast<float>(static_cast<double>(durFrames) / static_cast<double>(srcRate));
    return true;
}

bool ShouldSkipAudioDevice()
{
    if (const char* headless = std::getenv("GE_HEADLESS"); headless && headless[0] != '\0' && headless[0] != '0')
        return true;
    return false;
}
} // namespace

bool IsAudioFile(const std::filesystem::path& path)
{
    const auto ext = LowerCaseExtension(path);
    return ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg";
}

std::string FormatMediaTime(float seconds)
{
    if (seconds < 0.0f || !std::isfinite(seconds))
        seconds = 0.0f;
    const int total = static_cast<int>(seconds);
    const int m = total / 60;
    const int s = total % 60;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

struct BoardAudioWaveformCache::Impl
{
    struct Entry
    {
        std::uintmax_t Size = 0;
        std::filesystem::file_time_type::rep Ticks = 0;
        bool Pending = false;
        AudioWaveformData Data;
    };

    struct SharedEntries
    {
        std::mutex Mutex;
        FlatMap<std::string, Entry> Entries;
    };

    std::shared_ptr<SharedEntries> Shared = std::make_shared<SharedEntries>();
    std::shared_ptr<JobSystem::JobChannel> Channel;
};

BoardAudioWaveformCache& BoardAudioWaveformCache::Get()
{
    static BoardAudioWaveformCache s_Instance;
    return s_Instance;
}

BoardAudioWaveformCache::BoardAudioWaveformCache()
    : m_Impl(std::make_unique<Impl>())
{
}

BoardAudioWaveformCache::~BoardAudioWaveformCache()
{
    if (!m_Impl || !m_Impl->Channel)
        return;
    // EngineCore tears down the JobSystem before static destructors run during exit().
    if (EngineCore::GetInstance().IsInitialized())
        Shutdown();
    else
        (void)m_Impl.release();
}

void BoardAudioWaveformCache::Shutdown()
{
    std::shared_ptr<JobSystem::JobChannel> channel;
    {
        std::lock_guard<std::mutex> lock(m_Impl->Shared->Mutex);
        channel = std::move(m_Impl->Channel);
    }
    channel.reset();
}

bool BoardAudioWaveformCache::ExtractPeaksSync(const std::filesystem::path& path, int buckets,
                                               std::vector<float>& outPeaks, float& outDurationSeconds)
{
    if (path.empty())
        return false;
    if (IsAudioFile(path))
    {
        if (ExtractPeaksMiniaudio(path, buckets, outPeaks, outDurationSeconds))
            return true;
    }
    return Video::VideoPlayer::ExtractAudioWaveformPeaks(PathToUtf8(path), buckets, outPeaks, outDurationSeconds);
}

AudioWaveformData BoardAudioWaveformCache::QueryOrRequest(const std::filesystem::path& path, int buckets)
{
    if (path.empty())
        return {.Ready = true, .Failed = true, .HasAudio = false};

    std::uintmax_t size = 0;
    std::filesystem::file_time_type::rep ticks = 0;
    const std::string key = MakeFileKey(path, size, ticks);
    if (key.empty())
        return {.Ready = true, .Failed = true, .HasAudio = false};

    if (!EngineCore::GetInstance().IsInitialized())
        return {};

    auto shared = m_Impl->Shared;
    std::shared_ptr<JobSystem::JobChannel> channel;
    {
        std::lock_guard<std::mutex> lock(shared->Mutex);
        if (const auto* entry = shared->Entries.Find(key);
            entry && entry->Size == size && entry->Ticks == ticks)
        {
            if (entry->Pending)
                return {};
            return entry->Data;
        }
        if (shared->Entries.Size() > 2048)
            shared->Entries.Clear();
        shared->Entries.InsertOrAssign(key, Impl::Entry{.Size = size, .Ticks = ticks, .Pending = true});
        if (!m_Impl->Channel)
        {
            m_Impl->Channel = std::make_shared<JobSystem::JobChannel>(
                EngineCore::GetInstance().GetJobSystem(),
                JobSystem::JobChannelDesc{.Name = "AI Board audio waveforms", .MaxRunning = 2});
        }
        channel = m_Impl->Channel;
    }

    channel->Submit([shared, path, key, size, ticks, buckets] {
        AudioWaveformData data;
        data.Ready = true;
        std::vector<float> peaks;
        float duration = 0.0f;
        if (ExtractPeaksSync(path, buckets, peaks, duration) && !peaks.empty())
        {
            data.HasAudio = true;
            data.DurationSeconds = duration;
            data.Peaks = std::move(peaks);
        }
        else
        {
            data.Failed = true;
            data.HasAudio = false;
        }
        std::lock_guard<std::mutex> lock(shared->Mutex);
        if (auto* entry = shared->Entries.Find(key); entry && entry->Size == size && entry->Ticks == ticks)
        {
            entry->Pending = false;
            entry->Data = std::move(data);
        }
    });
    return {};
}

struct BoardAudioPreviewPlayer::Impl
{
    mutable std::mutex Mutex;
    ma_decoder Decoder{};
    ma_device Device{};
    bool DecoderReady = false;
    bool DeviceReady = false;
    bool Playing = false;
    bool SilentClock = false;
    std::filesystem::path CurrentPath;
    ma_uint64 TotalFrames = 0;
    ma_uint64 CursorFrames = 0;
    ma_uint32 SampleRate = 48000;
    float DurationSeconds = 0.0f;
    float ClockTimeSeconds = 0.0f;
    std::chrono::steady_clock::time_point ClockStart{};

    struct ScrubTrack
    {
        std::string Key;
        std::uintmax_t Size = 0;
        std::filesystem::file_time_type::rep Ticks = 0;
        uint64_t LastUsed = 0;
        bool Pending = false;
        bool Ready = false;
        bool HasAudio = false;
        float DurationSeconds = 0.0f;
        std::vector<float> Samples;
    };

    struct ScrubShared
    {
        mutable std::mutex Mutex;
        std::vector<std::shared_ptr<ScrubTrack>> Tracks;
        uint64_t UseCounter = 0;
        std::shared_ptr<ScrubTrack> ActiveTrack;
        size_t GrainStart = 0;
        size_t GrainLength = 0;
        size_t GrainCursor = 0;
        float GrainTimeSeconds = -1.0f;
        bool GrainActive = false;
        std::chrono::steady_clock::time_point GrainStartedAt{};
        std::string PendingKey;
        float PendingTimeSeconds = 0.0f;
        std::chrono::steady_clock::time_point PendingAt{};

        void TriggerGrainLocked(const std::shared_ptr<ScrubTrack>& track, float timeSeconds, bool allowThrottle)
        {
            if (!track || !track->HasAudio || track->Samples.empty())
                return;
            const auto now = std::chrono::steady_clock::now();
            if (allowThrottle && GrainActive && ActiveTrack == track &&
                std::chrono::duration<float>(now - GrainStartedAt).count() < 0.025f &&
                std::abs(timeSeconds - GrainTimeSeconds) < 0.025f)
            {
                return;
            }
            const float dur = track->DurationSeconds > 0.0f
                ? track->DurationSeconds
                : static_cast<float>(track->Samples.size()) / static_cast<float>(kScrubSampleRate);
            const float clamped = dur > 0.0f ? std::clamp(timeSeconds, 0.0f, dur) : 0.0f;
            if (allowThrottle && GrainActive && ActiveTrack == track &&
                std::abs(clamped - GrainTimeSeconds) < 0.004f)
            {
                return;
            }
            const size_t total = track->Samples.size();
            const size_t start = std::min(total - 1u,
                static_cast<size_t>(static_cast<double>(clamped) * static_cast<double>(kScrubSampleRate)));
            const size_t len = std::min(kScrubGrainFrames, total - start);
            if (len == 0)
                return;
            ActiveTrack = track;
            GrainStart = start;
            GrainLength = len;
            GrainCursor = 0;
            GrainTimeSeconds = clamped;
            GrainActive = true;
            GrainStartedAt = now;
        }
    };

    struct ScrubChannelHolder
    {
        std::shared_ptr<JobSystem::JobChannel> Channel;
    };

    std::shared_ptr<ScrubShared> Scrub = std::make_shared<ScrubShared>();
    std::unique_ptr<ScrubChannelHolder> ScrubChannel;
    std::mutex ScrubDeviceMutex;
    ma_device ScrubDevice{};
    bool ScrubDeviceReady = false;

    static void ScrubDataCallback(ma_device* device, void* output, const void*, ma_uint32 frameCount)
    {
        auto* shared = static_cast<ScrubShared*>(device->pUserData);
        float* out = static_cast<float*>(output);
        if (!out)
            return;
        if (!shared)
        {
            std::fill_n(out, static_cast<size_t>(frameCount), 0.0f);
            return;
        }
        std::lock_guard<std::mutex> lock(shared->Mutex);
        if (!shared->GrainActive || !shared->ActiveTrack || shared->ActiveTrack->Samples.empty())
        {
            std::fill_n(out, static_cast<size_t>(frameCount), 0.0f);
            return;
        }
        const auto& samples = shared->ActiveTrack->Samples;
        const size_t fadeIn = std::min(kScrubFadeInFrames, shared->GrainLength / 2u);
        const size_t fadeOut = std::min(kScrubFadeOutFrames, shared->GrainLength / 2u);
        for (ma_uint32 i = 0; i < frameCount; ++i)
        {
            if (shared->GrainCursor >= shared->GrainLength)
            {
                out[i] = 0.0f;
                shared->GrainActive = false;
                continue;
            }
            const size_t pos = shared->GrainCursor++;
            float env = 1.0f;
            if (fadeIn > 0 && pos < fadeIn)
            {
                const float t = static_cast<float>(pos) / static_cast<float>(fadeIn);
                env = 0.5f * (1.0f - std::cos(kScrubPi * t));
            }
            else if (fadeOut > 0 && pos >= shared->GrainLength - fadeOut)
            {
                const float t = static_cast<float>(shared->GrainLength - 1u - pos) / static_cast<float>(fadeOut);
                env = 0.5f * (1.0f - std::cos(kScrubPi * Math::Clamp01(t)));
            }
            const size_t sampleIdx = shared->GrainStart + pos;
            out[i] = sampleIdx < samples.size() ? samples[sampleIdx] * env : 0.0f;
        }
        if (shared->GrainCursor >= shared->GrainLength)
            shared->GrainActive = false;
    }

    void EnsureScrubDevice()
    {
        if (ShouldSkipAudioDevice())
            return;
        std::lock_guard<std::mutex> lock(ScrubDeviceMutex);
        if (ScrubDeviceReady)
            return;
        ma_device_config devCfg = ma_device_config_init(ma_device_type_playback);
        devCfg.playback.format = ma_format_f32;
        devCfg.playback.channels = 1;
        devCfg.sampleRate = kScrubSampleRate;
        devCfg.dataCallback = &Impl::ScrubDataCallback;
        devCfg.pUserData = Scrub.get();
        if (ma_device_init(nullptr, &devCfg, &ScrubDevice) == MA_SUCCESS &&
            ma_device_start(&ScrubDevice) == MA_SUCCESS)
        {
            ScrubDeviceReady = true;
        }
        else
        {
            ma_device_uninit(&ScrubDevice);
        }
    }

    void ShutdownScrubDevice()
    {
        std::lock_guard<std::mutex> lock(ScrubDeviceMutex);
        if (ScrubDeviceReady)
        {
            ma_device_uninit(&ScrubDevice);
            ScrubDeviceReady = false;
        }
    }

    static void DataCallback(ma_device* device, void* output, const void*, ma_uint32 frameCount)
    {
        auto* self = static_cast<Impl*>(device->pUserData);
        if (!self || !output)
            return;
        std::lock_guard<std::mutex> lock(self->Mutex);
        const ma_uint32 channels = std::max<ma_uint32>(1u, device->playback.channels);
        float* out = static_cast<float*>(output);
        if (!self->DecoderReady || !self->Playing)
        {
            std::fill_n(out, static_cast<size_t>(frameCount) * static_cast<size_t>(channels), 0.0f);
            return;
        }
        ma_uint64 framesRead = 0;
        ma_decoder_read_pcm_frames(&self->Decoder, out, frameCount, &framesRead);
        if (framesRead < frameCount)
        {
            std::fill_n(out + static_cast<size_t>(framesRead) * static_cast<size_t>(channels),
                        static_cast<size_t>(frameCount - framesRead) * static_cast<size_t>(channels), 0.0f);
            self->Playing = false;
        }
        self->CursorFrames += framesRead;
        if (self->SampleRate > 0)
            self->ClockTimeSeconds = static_cast<float>(static_cast<double>(self->CursorFrames) /
                                                        static_cast<double>(self->SampleRate));
    }

    void CloseLocked()
    {
        Playing = false;
        SilentClock = false;
        if (DeviceReady)
        {
            ma_device_uninit(&Device);
            DeviceReady = false;
        }
        if (DecoderReady)
        {
            ma_decoder_uninit(&Decoder);
            DecoderReady = false;
        }
        CurrentPath.clear();
        TotalFrames = 0;
        CursorFrames = 0;
        DurationSeconds = 0.0f;
        ClockTimeSeconds = 0.0f;
    }

    float CurrentTimeLocked() const
    {
        if (SilentClock && Playing)
        {
            const float elapsed = std::chrono::duration<float>(
                std::chrono::steady_clock::now() - ClockStart).count();
            return std::min(DurationSeconds, std::max(0.0f, ClockTimeSeconds + elapsed));
        }
        return ClockTimeSeconds;
    }

    ~Impl()
    {
        {
            std::lock_guard<std::mutex> lock(Scrub->Mutex);
            Scrub->GrainActive = false;
            Scrub->ActiveTrack.reset();
            Scrub->PendingKey.clear();
        }
        if (ScrubDeviceReady)
            ma_device_uninit(&ScrubDevice);
        if (ScrubChannel)
        {
            // EngineCore tears down JobSystem before static destructors run during exit().
            if (EngineCore::GetInstance().IsInitialized())
                ScrubChannel.reset();
            else
                (void)ScrubChannel.release();
        }
        if (DeviceReady)
            ma_device_uninit(&Device);
        if (DecoderReady)
            ma_decoder_uninit(&Decoder);
    }
};

BoardAudioPreviewPlayer& BoardAudioPreviewPlayer::Get()
{
    static BoardAudioPreviewPlayer s_Instance;
    return s_Instance;
}

BoardAudioPreviewPlayer::BoardAudioPreviewPlayer()
    : m_Impl(std::make_unique<Impl>())
{
}

BoardAudioPreviewPlayer::~BoardAudioPreviewPlayer() = default;

bool BoardAudioPreviewPlayer::TogglePlay(const std::filesystem::path& path)
{
    if (path.empty())
        return false;

    bool isAlreadyPlaying = false;
    {
        std::lock_guard<std::mutex> lock(m_Impl->Mutex);
        if (m_Impl->CurrentPath == path && (m_Impl->DecoderReady || m_Impl->SilentClock))
        {
            if (m_Impl->Playing)
            {
                if (m_Impl->SilentClock)
                    m_Impl->ClockTimeSeconds = m_Impl->CurrentTimeLocked();
                m_Impl->Playing = false;
                return false;
            }
            if (m_Impl->DurationSeconds > 0.0f && m_Impl->CurrentTimeLocked() >= m_Impl->DurationSeconds - 0.05f)
            {
                m_Impl->CursorFrames = 0;
                m_Impl->ClockTimeSeconds = 0.0f;
                if (m_Impl->DecoderReady)
                    ma_decoder_seek_to_pcm_frame(&m_Impl->Decoder, 0);
            }
            m_Impl->ClockStart = std::chrono::steady_clock::now();
            m_Impl->Playing = true;
            isAlreadyPlaying = true;
        }
    }
    if (isAlreadyPlaying)
    {
        StopScrubAudio();
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(m_Impl->Mutex);

        m_Impl->CloseLocked();
        const std::string utf8 = PathToUtf8(path);
        ma_decoder_config decConfig = Audio::MakeDecoderConfig();
        if (ma_decoder_init_file(utf8.c_str(), &decConfig, &m_Impl->Decoder) != MA_SUCCESS)
            return false;

        m_Impl->DecoderReady = true;
        m_Impl->SampleRate = std::max<ma_uint32>(1u, m_Impl->Decoder.outputSampleRate);
        ma_decoder_get_length_in_pcm_frames(&m_Impl->Decoder, &m_Impl->TotalFrames);
        m_Impl->DurationSeconds = static_cast<float>(
            static_cast<double>(m_Impl->TotalFrames) / static_cast<double>(m_Impl->SampleRate));
        m_Impl->CurrentPath = path;

        if (!ShouldSkipAudioDevice())
        {
            ma_device_config devCfg = ma_device_config_init(ma_device_type_playback);
            devCfg.playback.format = m_Impl->Decoder.outputFormat;
            devCfg.playback.channels = m_Impl->Decoder.outputChannels;
            devCfg.sampleRate = m_Impl->Decoder.outputSampleRate;
            devCfg.dataCallback = &Impl::DataCallback;
            devCfg.pUserData = m_Impl.get();
            if (ma_device_init(nullptr, &devCfg, &m_Impl->Device) == MA_SUCCESS &&
                ma_device_start(&m_Impl->Device) == MA_SUCCESS)
            {
                m_Impl->DeviceReady = true;
            }
            else
            {
                ma_device_uninit(&m_Impl->Device);
                m_Impl->SilentClock = true;
            }
        }
        else
        {
            m_Impl->SilentClock = true;
        }

        m_Impl->ClockStart = std::chrono::steady_clock::now();
        m_Impl->Playing = true;
    }
    StopScrubAudio();
    return true;
}

void BoardAudioPreviewPlayer::Pause()
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    if (m_Impl->SilentClock && m_Impl->Playing)
        m_Impl->ClockTimeSeconds = m_Impl->CurrentTimeLocked();
    m_Impl->Playing = false;
}

void BoardAudioPreviewPlayer::Stop()
{
    StopScrubAudio();
    std::shared_ptr<JobSystem::JobChannel> channel;
    {
        std::lock_guard<std::mutex> lock(m_Impl->Mutex);
        m_Impl->CloseLocked();
        if (m_Impl->ScrubChannel)
            channel = std::move(m_Impl->ScrubChannel->Channel);
    }
    channel.reset();
    m_Impl->ShutdownScrubDevice();
    {
        std::lock_guard<std::mutex> lock(m_Impl->Scrub->Mutex);
        m_Impl->Scrub->Tracks.clear();
        m_Impl->Scrub->ActiveTrack.reset();
        m_Impl->Scrub->GrainActive = false;
        m_Impl->Scrub->PendingKey.clear();
    }
}

bool BoardAudioPreviewPlayer::ExtractMonoPcmSync(const std::filesystem::path& path, int targetSampleRate,
                                                 float maxDurationSeconds, std::vector<float>& outSamples,
                                                 float& outDurationSeconds)
{
    if (path.empty())
        return false;
    if (IsAudioFile(path))
    {
        if (ExtractMonoPcmMiniaudio(path, targetSampleRate, maxDurationSeconds, outSamples, outDurationSeconds))
            return true;
    }
    return Video::VideoPlayer::ExtractAudioMonoPcm(PathToUtf8(path), targetSampleRate, maxDurationSeconds,
                                                   outSamples, outDurationSeconds);
}

void BoardAudioPreviewPlayer::ScrubAudio(const std::filesystem::path& path, float timeSeconds)
{
    if (path.empty())
        return;

    std::uintmax_t size = 0;
    std::filesystem::file_time_type::rep ticks = 0;
    const std::string key = MakeFileKey(path, size, ticks);
    if (key.empty())
        return;

    auto scrub = m_Impl->Scrub;
    std::shared_ptr<JobSystem::JobChannel> channel;
    bool needAsyncChannel = false;
    bool needSyncDecode = false;
    {
        std::lock_guard<std::mutex> lock(scrub->Mutex);
        std::shared_ptr<Impl::ScrubTrack> match;
        for (const auto& entry : scrub->Tracks)
        {
            if (entry && entry->Key == key && entry->Size == size && entry->Ticks == ticks)
            {
                match = entry;
                break;
            }
        }
        if (match)
        {
            match->LastUsed = ++scrub->UseCounter;
            if (match->Ready)
            {
                if (match->HasAudio && !match->Samples.empty())
                {
                    scrub->PendingKey.clear();
                    scrub->TriggerGrainLocked(match, timeSeconds, /*allowThrottle=*/true);
                }
                else
                {
                    return;
                }
            }
            else
            {
                scrub->PendingKey = key;
                scrub->PendingTimeSeconds = timeSeconds;
                scrub->PendingAt = std::chrono::steady_clock::now();
                return;
            }
        }
        else
        {
            if (scrub->Tracks.size() >= kMaxScrubCacheEntries)
            {
                auto victimIt = scrub->Tracks.end();
                for (auto it = scrub->Tracks.begin(); it != scrub->Tracks.end(); ++it)
                {
                    if (*it != scrub->ActiveTrack &&
                        (victimIt == scrub->Tracks.end() || (*it)->LastUsed < (*victimIt)->LastUsed))
                    {
                        victimIt = it;
                    }
                }
                if (victimIt != scrub->Tracks.end())
                    scrub->Tracks.erase(victimIt);
            }
            auto entry = std::make_shared<Impl::ScrubTrack>();
            entry->Key = key;
            entry->Size = size;
            entry->Ticks = ticks;
            entry->LastUsed = ++scrub->UseCounter;
            entry->Pending = true;
            scrub->Tracks.push_back(entry);
            scrub->PendingKey = key;
            scrub->PendingTimeSeconds = timeSeconds;
            scrub->PendingAt = std::chrono::steady_clock::now();
            if (EngineCore::GetInstance().IsInitialized())
                needAsyncChannel = true;
            else
                needSyncDecode = true;
        }
    }

    if (needAsyncChannel)
    {
        std::lock_guard<std::mutex> devLock(m_Impl->Mutex);
        if (!m_Impl->ScrubChannel)
            m_Impl->ScrubChannel = std::make_unique<Impl::ScrubChannelHolder>();
        if (!m_Impl->ScrubChannel->Channel)
        {
            m_Impl->ScrubChannel->Channel = std::make_shared<JobSystem::JobChannel>(
                EngineCore::GetInstance().GetJobSystem(),
                JobSystem::JobChannelDesc{.Name = "AI Board scrub audio", .MaxRunning = 1});
        }
        channel = m_Impl->ScrubChannel->Channel;
    }

    if (channel)
    {
        m_Impl->EnsureScrubDevice();
        channel->Submit([scrub, path, key, size, ticks] {
            std::vector<float> samples;
            float duration = 0.0f;
            const bool ok = ExtractMonoPcmSync(path, kScrubSampleRate, kScrubMaxDurationSeconds, samples, duration) &&
                            !samples.empty();
            std::lock_guard<std::mutex> lock(scrub->Mutex);
            for (const auto& entry : scrub->Tracks)
            {
                if (!entry || entry->Key != key || entry->Size != size || entry->Ticks != ticks)
                    continue;
                entry->Pending = false;
                entry->Ready = true;
                entry->HasAudio = ok;
                entry->DurationSeconds = ok ? duration : 0.0f;
                if (ok)
                    entry->Samples = std::move(samples);
                if (ok && scrub->PendingKey == key &&
                    std::chrono::duration<float>(std::chrono::steady_clock::now() - scrub->PendingAt).count() <= 0.6f)
                {
                    scrub->TriggerGrainLocked(entry, scrub->PendingTimeSeconds, /*allowThrottle=*/false);
                    scrub->PendingKey.clear();
                }
                break;
            }
        });
        return;
    }

    if (needSyncDecode)
    {
        std::vector<float> samples;
        float duration = 0.0f;
        const bool ok = ExtractMonoPcmSync(path, kScrubSampleRate, kScrubMaxDurationSeconds, samples, duration) &&
                        !samples.empty();
        std::lock_guard<std::mutex> lock(scrub->Mutex);
        for (const auto& entry : scrub->Tracks)
        {
            if (!entry || entry->Key != key || entry->Size != size || entry->Ticks != ticks)
                continue;
            entry->Pending = false;
            entry->Ready = true;
            entry->HasAudio = ok;
            entry->DurationSeconds = ok ? duration : 0.0f;
            if (ok)
                entry->Samples = std::move(samples);
            if (ok && scrub->PendingKey == key)
            {
                scrub->TriggerGrainLocked(entry, scrub->PendingTimeSeconds, /*allowThrottle=*/false);
                scrub->PendingKey.clear();
            }
            break;
        }
    }

    m_Impl->EnsureScrubDevice();
}

void BoardAudioPreviewPlayer::StopScrubAudio()
{
    std::lock_guard<std::mutex> lock(m_Impl->Scrub->Mutex);
    m_Impl->Scrub->GrainActive = false;
    m_Impl->Scrub->ActiveTrack.reset();
    m_Impl->Scrub->PendingKey.clear();
}

bool BoardAudioPreviewPlayer::IsScrubGrainActive() const
{
    std::lock_guard<std::mutex> lock(m_Impl->Scrub->Mutex);
    return m_Impl->Scrub->GrainActive;
}

void BoardAudioPreviewPlayer::Seek(float timeSeconds)
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    if (!m_Impl->DecoderReady && !m_Impl->SilentClock)
        return;
    const float clamped = std::max(0.0f, std::min(m_Impl->DurationSeconds, timeSeconds));
    m_Impl->ClockTimeSeconds = clamped;
    m_Impl->ClockStart = std::chrono::steady_clock::now();
    m_Impl->CursorFrames = static_cast<ma_uint64>(static_cast<double>(clamped) * m_Impl->SampleRate);
    if (m_Impl->DecoderReady)
        ma_decoder_seek_to_pcm_frame(&m_Impl->Decoder, m_Impl->CursorFrames);
}

bool BoardAudioPreviewPlayer::IsLoaded(const std::filesystem::path& path) const
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    return !path.empty() && m_Impl->CurrentPath == path;
}

bool BoardAudioPreviewPlayer::IsPlaying(const std::filesystem::path& path) const
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    return !path.empty() && m_Impl->CurrentPath == path && m_Impl->Playing;
}

bool BoardAudioPreviewPlayer::IsPlayingAny() const
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    return m_Impl->Playing;
}

std::filesystem::path BoardAudioPreviewPlayer::GetCurrentPath() const
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    return m_Impl->CurrentPath;
}

float BoardAudioPreviewPlayer::GetCurrentTime() const
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    return m_Impl->CurrentTimeLocked();
}

float BoardAudioPreviewPlayer::GetDuration() const
{
    std::lock_guard<std::mutex> lock(m_Impl->Mutex);
    return m_Impl->DurationSeconds;
}

AudioWaveformBar::AudioWaveformBar(SeekCallback onSeek)
    : m_OnSeek(std::move(onSeek))
{
    SetFocusable(false);
    RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) {
        if (e.Button != 0 || !m_OnSeek)
            return;
        m_Dragging = true;
        m_LastDragRatio = -1.0f;
        e.Capture(this);
        SeekAtScreenX(e.X, false);
        e.Stop();
    });
    RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) {
        if (!m_Dragging || !m_OnSeek)
            return;
        SeekAtScreenX(e.X, true);
        e.Stop();
    });
    RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
        if (!m_Dragging)
            return;
        m_Dragging = false;
        m_LastDragRatio = -1.0f;
        if (m_OnDragEnd)
            m_OnDragEnd();
        e.Stop();
    });
}

AudioWaveformBar::AudioWaveformBar(SimpleSeekCallback onSeek)
    : AudioWaveformBar(onSeek
                           ? SeekCallback([cb = std::move(onSeek)](float ratio, bool) { cb(ratio); })
                           : SeekCallback{})
{
}

void AudioWaveformBar::SeekAtScreenX(float screenX, bool isMove)
{
    const float w = GetLayoutWidth();
    if (w <= 1.0f || !m_OnSeek)
        return;
    const float ratio = Math::Clamp01((screenX - GetLayoutX()) / w);
    if (isMove && m_LastDragRatio >= 0.0f && std::abs(ratio - m_LastDragRatio) < 0.001f)
        return;
    m_LastDragRatio = ratio;
    m_Progress = ratio;
    m_OnSeek(ratio, isMove);
    MarkDirty(VisualDirty);
}

void AudioWaveformBar::SetPeaks(std::vector<float> peaks)
{
    if (m_Peaks == peaks)
        return;
    m_Peaks = std::move(peaks);
    MarkDirty(VisualDirty);
}

void AudioWaveformBar::SetProgress(float ratio)
{
    const float clamped = Math::Clamp01(ratio);
    if (std::abs(m_Progress - clamped) < 0.001f)
        return;
    m_Progress = clamped;
    MarkDirty(VisualDirty);
}

void AudioWaveformBar::SetAccentColor(uint32_t argb)
{
    m_AccentArgb = argb;
    MarkDirty(VisualDirty);
}

void AudioWaveformBar::SetStatusText(std::string text)
{
    m_StatusText = std::move(text);
    MarkDirty(VisualDirty);
}

void AudioWaveformBar::OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle& style,
                                            float x, float y, float w, float h)
{
    if (w <= 2.0f || h <= 2.0f)
        return;
    const float cs = ctx.ContentScale;
    if (m_DrawBackground)
    {
        const uint32_t bg = UI::PackFromARGB(0x6612161Cu);
        ctx.Emit(UI::MakeRect(x * cs, y * cs, w * cs, h * cs, bg, 3.0f * cs, 3.0f * cs, 3.0f * cs, 3.0f * cs));
    }

    const uint32_t accent = UI::PackFromARGB(m_AccentArgb != 0 ? m_AccentArgb : UI::ResolveAccentArgb(style));
    const uint32_t unplayed = UI::PackFromARGB(0x709AA5B4u);
    const uint32_t playhead = UI::PackFromARGB(0xEEFFFFFFu);

    if (m_Peaks.empty())
    {
        const float midY = y + h * 0.5f - 1.0f;
        ctx.Emit(UI::MakeRect((x + 4.0f) * cs, midY * cs, std::max(1.0f, w - 8.0f) * cs, 2.0f * cs, unplayed));
        return;
    }

    const float padX = 4.0f;
    const float padY = 3.0f;
    const float innerW = std::max(1.0f, w - padX * 2.0f);
    const float innerH = std::max(2.0f, h - padY * 2.0f);
    const float centerY = y + h * 0.5f;
    const size_t count = m_Peaks.size();
    const float stride = innerW / static_cast<float>(count);
    const float barW = std::max(1.0f, stride * 0.65f);

    for (size_t i = 0; i < count; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(count);
        const float amp = Math::Clamp01(m_Peaks[i]);
        const float barH = std::max(2.0f, amp * innerH);
        const float bx = x + padX + static_cast<float>(i) * stride;
        const float by = centerY - barH * 0.5f;
        ctx.Emit(UI::MakeRect(bx * cs, by * cs, barW * cs, barH * cs, t <= m_Progress ? accent : unplayed));
    }

    if (m_Progress > 0.0f && m_Progress <= 1.0f)
    {
        const float px = x + padX + m_Progress * innerW - 0.75f;
        ctx.Emit(UI::MakeRect(px * cs, (y + 1.0f) * cs, 1.5f * cs, std::max(1.0f, h - 2.0f) * cs, playhead));
    }
}
} // namespace GameEngine::Editor::LucAi
