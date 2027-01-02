#include "VideoPlayerFFmpegBackend.h"

extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
}

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace GameEngine::Video
{

namespace
{
constexpr int64_t kSeekTimestamp = 0;
constexpr int kNoStream = -1;
constexpr double kFallbackFrameRate = 30.0;
constexpr int kRgbaBytesPerPixel = 4;

// A frame due further out than this is waited for in chunks. Bounds how long the
// decode thread can sit in one wait when playback speed is pathologically small,
// and bounds join latency for a stop that races a notify.
constexpr std::chrono::milliseconds kMaxFrameWait{250};

// How close to the end Play() considers a source spent and restarts it.
constexpr double kMinEndThreshold = 0.05;
constexpr size_t kMaxScrubCacheBytes = 128u * 1024u * 1024u;

using Clock = std::chrono::steady_clock;

Clock::duration SecondsToDuration(double seconds)
{
    using DoubleSeconds = std::chrono::duration<double>;
    return std::chrono::duration_cast<Clock::duration>(DoubleSeconds{seconds});
}
} // namespace

// Playback runs on a dedicated decode thread, not on the caller's tick.
//
// THREAD CONTRACT
//   - The FFmpeg objects (FormatCtx/CodecCtx/SwsCtx/DecodeFrame/Packet) and
//     DecodeBuffer are touched ONLY by the decode thread, or by Load/Unload while
//     no decode thread exists. No public method reaches them.
//   - Everything under Mutex is the handoff: playback state the caller writes and
//     the decoder reads, plus the published frame the decoder writes and the
//     caller reads.
//   - PresentBuffer belongs to the caller: acquiring swaps it with ReadyBuffer, so
//     the pointer handed out is never a buffer the decoder can write.
//
// PACING
//   A frame's presentation time maps to a wall-clock instant through an anchor:
//   frame p is due at AnchorTime + (p - AnchorPts) / Speed. The decoder sleeps
//   until then. Play/Seek/speed changes re-anchor and bump AnchorEpoch, which
//   wakes an in-progress wait to recompute. The caller's tick rate does not enter
//   the calculation at any point, so no amount of tick cost feeds back into it.
struct FfmpegVideoPlayer::Impl
{
    // ── Decode-thread-owned ───────────────────────────────────────────────
    AVFormatContext* FormatCtx = nullptr;
    AVCodecContext*  CodecCtx  = nullptr;
    SwsContext*      SwsCtx    = nullptr;
    AVFrame*         DecodeFrame = nullptr;
    AVPacket*        Packet      = nullptr;
    std::vector<uint8_t> DecodeBuffer;
    // Presentation time to assign when the container carries none, advanced by one
    // frame interval per decoded frame.
    double SyntheticPts = 0.0;
    bool   PendingValid = false;
    double PendingPts   = 0.0;
    bool   HasDecodedCursor = false;
    double LastDecodedPts   = -1.0;
    struct ScrubCacheEntry
    {
        int64_t FrameIndex = -1;
        double Pts = 0.0;
        uint64_t LastUsed = 0;
        std::vector<uint8_t> Pixels;
    };
    std::vector<ScrubCacheEntry> ScrubCache;
    size_t ScrubCacheBytes = 0;
    uint64_t ScrubCacheTick = 0;

    // ── Immutable between Load and Unload ─────────────────────────────────
    int    VideoStreamIndex = kNoStream;
    int    Width  = 0;
    int    Height = 0;
    float  Duration = 0.0f;
    double FrameDuration = 0.0;   // seconds per frame (1 / fps)
    double StreamTimeBase = 0.0;
    size_t FrameBytes = 0;
    bool   Loaded = false;        // written only by Load/Unload

    // ── Shared handoff ────────────────────────────────────────────────────
    mutable std::mutex Mutex;
    std::condition_variable Cv;
    std::vector<uint8_t> ReadyBuffer;
    bool   HasReadyFrame = false;
    bool   Running  = false;
    bool   Playing  = false;
    bool   Loop     = true;
    bool   Muted    = false;
    bool   Ended    = false;
    float  Speed    = 1.0f;
    double PositionPts = 0.0;
    Clock::time_point AnchorTime{};
    double   AnchorPts   = 0.0;
    uint64_t AnchorEpoch = 0;
    bool     SeekRequested = false;
    double   SeekTarget    = 0.0;
    uint64_t PublishedFrames = 0;
    uint64_t AcquiredFrames  = 0;
    // PublishedFrames at the last loop restart. A source that reaches EOF again
    // without having published anything yields nothing however often it is
    // restarted, and looping on it would spin a core forever.
    uint64_t PublishedAtLoopStart = 0;

    // ── Caller-owned ──────────────────────────────────────────────────────
    std::vector<uint8_t> PresentBuffer;
    std::thread Thread;

    ~Impl() { Unload(); }

    void ReAnchorLocked(double pts)
    {
        AnchorTime = Clock::now();
        AnchorPts = pts;
        ++AnchorEpoch;
    }

    void RequestSeekLocked(double timeSeconds)
    {
        SeekRequested = true;
        SeekTarget = timeSeconds;
        PositionPts = timeSeconds;
        ReAnchorLocked(timeSeconds);
    }

    void StartThread()
    {
        {
            std::lock_guard<std::mutex> guard(Mutex);
            Running = true;
        }
        Thread = std::thread([this] { DecodeLoop(); });
    }

    void StopThread()
    {
        {
            std::lock_guard<std::mutex> guard(Mutex);
            Running = false;
        }
        Cv.notify_all();
        if (Thread.joinable())
            Thread.join();
    }

    void Unload()
    {
        // Join BEFORE any FFmpeg teardown: the decode thread dereferences these
        // contexts without the mutex (see the thread contract), so freeing them
        // while it runs is a use-after-free no handle generation would catch.
        StopThread();

        if (Packet)
            av_packet_free(&Packet);
        if (DecodeFrame)
            av_frame_free(&DecodeFrame);
        if (SwsCtx)
        {
            sws_freeContext(SwsCtx);
            SwsCtx = nullptr;
        }
        if (CodecCtx)
            avcodec_free_context(&CodecCtx);
        if (FormatCtx)
            avformat_close_input(&FormatCtx);

        VideoStreamIndex = kNoStream;
        Width  = 0;
        Height = 0;
        Duration = 0.0f;
        FrameDuration = 0.0;
        StreamTimeBase = 0.0;
        FrameBytes = 0;
        Loaded = false;
        SyntheticPts = 0.0;
        PendingValid = false;
        PendingPts = 0.0;
        HasDecodedCursor = false;
        LastDecodedPts = -1.0;
        ScrubCache.clear();
        ScrubCacheBytes = 0;
        ScrubCacheTick = 0;

        HasReadyFrame = false;
        Playing = false;
        Ended = false;
        PositionPts = 0.0;
        AnchorPts = 0.0;
        AnchorEpoch = 0;
        PublishedAtLoopStart = 0;
        SeekRequested = false;
        SeekTarget = 0.0;
        PublishedFrames = 0;
        AcquiredFrames = 0;

        std::vector<uint8_t>().swap(DecodeBuffer);
        std::vector<uint8_t>().swap(ReadyBuffer);
        std::vector<uint8_t>().swap(PresentBuffer);
    }

    // Take ownership of the published frame, if there is one. PresentBuffer is
    // left holding the newest frame the caller has been shown either way, so a
    // caller that asks for pixels without a new frame still reads the last one.
    void AcquireIntoPresentBuffer()
    {
        std::lock_guard<std::mutex> guard(Mutex);
        if (!HasReadyFrame)
            return;
        PresentBuffer.swap(ReadyBuffer);
        HasReadyFrame = false;
        ++AcquiredFrames;
    }

    // ── Decode thread ─────────────────────────────────────────────────────

    enum class DecodeStatus
    {
        Frame,
        EndOfStream,
        Error
    };

    double ResolveFramePts()
    {
        int64_t timestamp = DecodeFrame->pts;
        if (timestamp == AV_NOPTS_VALUE)
            timestamp = DecodeFrame->best_effort_timestamp;
        if (timestamp == AV_NOPTS_VALUE)
        {
            const double pts = SyntheticPts;
            SyntheticPts += FrameDuration;
            return pts;
        }
        const double pts = static_cast<double>(timestamp) * StreamTimeBase;
        SyntheticPts = pts + FrameDuration;
        return pts;
    }

    // Pull the next decoded frame, reading packets as needed. Leaves the frame in
    // DecodeFrame. Decode thread only, called without the mutex.
    DecodeStatus PullFrame(double& outPts)
    {
        for (;;)
        {
            const int received = avcodec_receive_frame(CodecCtx, DecodeFrame);
            if (received == 0)
            {
                outPts = ResolveFramePts();
                return DecodeStatus::Frame;
            }
            if (received != AVERROR(EAGAIN) && received != AVERROR_EOF)
                return DecodeStatus::Error;

            const int read = av_read_frame(FormatCtx, Packet);
            if (read == AVERROR_EOF)
            {
                // Flush the codec so frames it still holds for reordering come out
                // before the stream is declared finished.
                avcodec_send_packet(CodecCtx, nullptr);
                if (avcodec_receive_frame(CodecCtx, DecodeFrame) == 0)
                {
                    outPts = ResolveFramePts();
                    return DecodeStatus::Frame;
                }
                return DecodeStatus::EndOfStream;
            }
            if (read < 0)
                return DecodeStatus::Error;

            if (Packet->stream_index != VideoStreamIndex)
            {
                av_packet_unref(Packet);
                continue;
            }
            const int sent = avcodec_send_packet(CodecCtx, Packet);
            av_packet_unref(Packet);
            if (sent < 0 && sent != AVERROR(EAGAIN))
                continue; // undecodable packet — keep reading rather than stall
        }
    }

    // The only seek in this file: one routine is what stops a loop restart and an
    // explicit Seek() from disagreeing about which stream's time base the target
    // is expressed in. Decode thread only, called without the mutex.
    void SeekToSeconds(double timeSeconds)
    {
        const int64_t target = StreamTimeBase > 0.0
            ? static_cast<int64_t>(timeSeconds / StreamTimeBase)
            : kSeekTimestamp;
        av_seek_frame(FormatCtx, VideoStreamIndex, target, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(CodecCtx);
        SyntheticPts = timeSeconds;
        HasDecodedCursor = false;
        LastDecodedPts = -1.0;
        ScrubCache.clear();
        ScrubCacheBytes = 0;
        ScrubCacheTick = 0;
    }

    void ScaleIntoDecodeBuffer()
    {
        uint8_t* dstData[4] = {DecodeBuffer.data(), nullptr, nullptr, nullptr};
        int dstLinesize[4] = {Width * kRgbaBytesPerPixel, 0, 0, 0};
        sws_scale(SwsCtx, DecodeFrame->data, DecodeFrame->linesize, 0, Height,
                  dstData, dstLinesize);
    }

    int64_t FrameIndexForPts(double pts) const
    {
        if (FrameDuration <= 0.0)
            return -1;
        return static_cast<int64_t>(std::llround((std::max)(0.0, pts) / FrameDuration));
    }

    ScrubCacheEntry* FindScrubCache(int64_t frameIndex)
    {
        if (frameIndex < 0)
            return nullptr;
        for (ScrubCacheEntry& entry : ScrubCache)
        {
            if (entry.FrameIndex == frameIndex)
            {
                entry.LastUsed = ++ScrubCacheTick;
                return &entry;
            }
        }
        return nullptr;
    }

    void StoreScrubCache(int64_t frameIndex, double pts, const std::vector<uint8_t>& pixels)
    {
        if (frameIndex < 0 || pixels.empty() || pixels.size() > kMaxScrubCacheBytes / 2u)
            return;
        for (ScrubCacheEntry& entry : ScrubCache)
        {
            if (entry.FrameIndex == frameIndex)
            {
                ScrubCacheBytes -= entry.Pixels.size();
                entry.Pixels = pixels;
                ScrubCacheBytes += entry.Pixels.size();
                entry.Pts = pts;
                entry.LastUsed = ++ScrubCacheTick;
                return;
            }
        }
        while (!ScrubCache.empty() && ScrubCacheBytes + pixels.size() > kMaxScrubCacheBytes)
        {
            size_t oldest = 0;
            for (size_t i = 1; i < ScrubCache.size(); ++i)
            {
                if (ScrubCache[i].LastUsed < ScrubCache[oldest].LastUsed)
                    oldest = i;
            }
            ScrubCacheBytes -= ScrubCache[oldest].Pixels.size();
            ScrubCache.erase(ScrubCache.begin() + static_cast<std::ptrdiff_t>(oldest));
        }
        ScrubCacheEntry entry;
        entry.FrameIndex = frameIndex;
        entry.Pts = pts;
        entry.LastUsed = ++ScrubCacheTick;
        entry.Pixels = pixels;
        ScrubCacheBytes += entry.Pixels.size();
        ScrubCache.push_back(std::move(entry));
    }

    void PublishLocked()
    {
        DecodeBuffer.swap(ReadyBuffer);
        HasReadyFrame = true;
        PositionPts = PendingPts;
        PendingValid = false;
        ++PublishedFrames;
    }

    void DecodeLoop()
    {
        std::unique_lock<std::mutex> lock(Mutex);
        while (Running)
        {
            if (SeekRequested)
            {
                const double target = SeekTarget;
                const bool publishWhilePaused = !Playing || Speed <= 0.0f;
                SeekRequested = false;
                PendingValid = false;
                if (publishWhilePaused)
                {
                    const int64_t targetIndex = FrameIndexForPts(target);
                    if (ScrubCacheEntry* hit = FindScrubCache(targetIndex))
                    {
                        lock.unlock();
                        DecodeBuffer = hit->Pixels;
                        lock.lock();
                        if (Running)
                        {
                            PendingPts = hit->Pts;
                            PublishLocked();
                            PositionPts = SeekRequested ? SeekTarget : hit->Pts;
                            Cv.notify_all();
                        }
                        continue;
                    }
                    // Reuse the current decode cursor on short forward scrubs so
                    // dragging publishes frames live instead of re-seeking every GOP.
                    const bool canStepForward = HasDecodedCursor && target >= LastDecodedPts &&
                                                (target - LastDecodedPts) <= 2.0;
                    if (canStepForward && target <= LastDecodedPts + FrameDuration * 0.5)
                    {
                        PositionPts = target;
                        continue;
                    }
                    lock.unlock();
                    if (!canStepForward)
                        SeekToSeconds(target);
                    double pts = 0.0;
                    bool gotFrame = false;
                    double bestPts = target;
                    for (;;)
                    {
                        const DecodeStatus status = PullFrame(pts);
                        if (status != DecodeStatus::Frame)
                            break;
                        gotFrame = true;
                        bestPts = pts;
                        if (pts + FrameDuration * 0.5 >= target)
                            break;
                        std::lock_guard<std::mutex> peek(Mutex);
                        if (!Running || (gotFrame && SeekRequested))
                            break;
                    }
                    if (gotFrame)
                    {
                        HasDecodedCursor = true;
                        LastDecodedPts = bestPts;
                        ScaleIntoDecodeBuffer();
                        StoreScrubCache(FrameIndexForPts(bestPts), bestPts, DecodeBuffer);
                        lock.lock();
                        if (Running)
                        {
                            PendingPts = bestPts;
                            PublishLocked();
                            PositionPts = SeekRequested ? SeekTarget : bestPts;
                            Cv.notify_all();
                        }
                        continue;
                    }
                    lock.lock();
                    continue;
                }
                lock.unlock();
                SeekToSeconds(target);
                lock.lock();
                continue;
            }

            // A non-positive speed holds the current frame rather than dividing by
            // it; this wait is what makes a paused or held player cost nothing.
            if (!Playing || Speed <= 0.0f)
            {
                Cv.wait(lock);
                continue;
            }

            if (!PendingValid)
            {
                lock.unlock();
                double pts = 0.0;
                const DecodeStatus status = PullFrame(pts);
                lock.lock();
                if (!Running)
                    break;
                if (SeekRequested)
                    continue;

                if (status == DecodeStatus::Error)
                {
                    Playing = false;
                    Ended = true;
                    Cv.notify_all();
                    continue;
                }
                if (status == DecodeStatus::EndOfStream)
                {
                    if (Loop && PublishedFrames > PublishedAtLoopStart)
                    {
                        PublishedAtLoopStart = PublishedFrames;
                        lock.unlock();
                        SeekToSeconds(0.0);
                        lock.lock();
                        PositionPts = 0.0;
                        Ended = false;
                        ReAnchorLocked(0.0);
                    }
                    else
                    {
                        Playing = false;
                        Ended = true;
                        if (Duration > 0.0f)
                            PositionPts = static_cast<double>(Duration);
                        Cv.notify_all();
                    }
                    continue;
                }

                // Pre-roll from a keyframe seek: these frames precede the point the
                // caller asked for and are never shown, so they never pay for a
                // colour conversion.
                if (pts < AnchorPts - FrameDuration)
                    continue;

                lock.unlock();
                ScaleIntoDecodeBuffer();
                lock.lock();
                if (!Running)
                    break;
                if (SeekRequested)
                    continue;
                PendingPts = pts;
                PendingValid = true;
            }

            const uint64_t epoch = AnchorEpoch;
            const double offsetSeconds = (PendingPts - AnchorPts) / static_cast<double>(Speed);
            const Clock::time_point now = Clock::now();
            Clock::time_point due = AnchorTime + SecondsToDuration(offsetSeconds);
            if (due > now)
            {
                due = (std::min)(due, now + kMaxFrameWait);
                Cv.wait_until(lock, due, [this, epoch] {
                    return !Running || !Playing || SeekRequested || AnchorEpoch != epoch;
                });
                continue; // re-evaluate: the frame may still not be due
            }

            PublishLocked();
            HasDecodedCursor = true;
            LastDecodedPts = PositionPts;
            Cv.notify_all();
        }
    }
};

FfmpegVideoPlayer::FfmpegVideoPlayer()
    : m_Impl(std::make_unique<Impl>())
{
}

FfmpegVideoPlayer::~FfmpegVideoPlayer() = default;

bool FfmpegVideoPlayer::Load(const std::string& path)
{
    m_Impl->Unload();

    if (avformat_open_input(&m_Impl->FormatCtx, path.c_str(), nullptr, nullptr) < 0)
        return false;

    if (avformat_find_stream_info(m_Impl->FormatCtx, nullptr) < 0)
    {
        m_Impl->Unload();
        return false;
    }

    // Find the first video stream.
    m_Impl->VideoStreamIndex = kNoStream;
    for (unsigned int i = 0; i < m_Impl->FormatCtx->nb_streams; ++i)
    {
        if (m_Impl->FormatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            m_Impl->VideoStreamIndex = static_cast<int>(i);
            break;
        }
    }
    if (m_Impl->VideoStreamIndex == kNoStream)
    {
        m_Impl->Unload();
        return false;
    }

    AVStream* videoStream = m_Impl->FormatCtx->streams[m_Impl->VideoStreamIndex];
    AVCodecParameters* codecPar = videoStream->codecpar;

    const AVCodec* codec = avcodec_find_decoder(codecPar->codec_id);
    if (!codec)
    {
        m_Impl->Unload();
        return false;
    }

    m_Impl->CodecCtx = avcodec_alloc_context3(codec);
    if (!m_Impl->CodecCtx)
    {
        m_Impl->Unload();
        return false;
    }

    if (avcodec_parameters_to_context(m_Impl->CodecCtx, codecPar) < 0)
    {
        m_Impl->Unload();
        return false;
    }

    const unsigned int hwThreads = std::thread::hardware_concurrency();
    m_Impl->CodecCtx->thread_count = static_cast<int>(std::clamp(hwThreads > 0u ? hwThreads : 2u, 1u, 4u));
    m_Impl->CodecCtx->thread_type = FF_THREAD_SLICE;

    if (avcodec_open2(m_Impl->CodecCtx, codec, nullptr) < 0)
    {
        m_Impl->Unload();
        return false;
    }

    m_Impl->Width  = m_Impl->CodecCtx->width;
    m_Impl->Height = m_Impl->CodecCtx->height;
    m_Impl->StreamTimeBase = av_q2d(videoStream->time_base);

    // Duration in seconds.
    if (m_Impl->FormatCtx->duration != AV_NOPTS_VALUE)
        m_Impl->Duration = static_cast<float>(m_Impl->FormatCtx->duration) /
                           static_cast<float>(AV_TIME_BASE);

    // Frame interval from the stream's average frame rate — this is the rate
    // playback is paced at.
    const AVRational avgFrameRate = videoStream->avg_frame_rate;
    if (avgFrameRate.num > 0 && avgFrameRate.den > 0)
        m_Impl->FrameDuration = static_cast<double>(avgFrameRate.den) /
                                static_cast<double>(avgFrameRate.num);
    else
        m_Impl->FrameDuration = 1.0 / kFallbackFrameRate;

    m_Impl->DecodeFrame = av_frame_alloc();
    if (!m_Impl->DecodeFrame)
    {
        m_Impl->Unload();
        return false;
    }

    const int frameBytes = av_image_get_buffer_size(AV_PIX_FMT_RGBA,
        m_Impl->Width, m_Impl->Height, 1);
    if (frameBytes <= 0)
    {
        m_Impl->Unload();
        return false;
    }

    // Three buffers, one per handoff stage: the decoder writes one, one holds the
    // published frame, one is the caller's. Publishing and acquiring are vector
    // swaps, so a frame is never copied between stages.
    m_Impl->FrameBytes = static_cast<size_t>(frameBytes);
    m_Impl->DecodeBuffer.assign(m_Impl->FrameBytes, 0);
    m_Impl->ReadyBuffer.assign(m_Impl->FrameBytes, 0);
    m_Impl->PresentBuffer.assign(m_Impl->FrameBytes, 0);

    m_Impl->SwsCtx = sws_getContext(
        m_Impl->Width, m_Impl->Height, m_Impl->CodecCtx->pix_fmt,
        m_Impl->Width, m_Impl->Height, AV_PIX_FMT_RGBA,
        SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_Impl->SwsCtx)
    {
        m_Impl->Unload();
        return false;
    }

    m_Impl->Packet = av_packet_alloc();
    if (!m_Impl->Packet)
    {
        m_Impl->Unload();
        return false;
    }

    m_Impl->Loaded = true;
    m_Impl->AnchorTime = Clock::now();
    m_Impl->StartThread();
    return true;
}

void FfmpegVideoPlayer::Unload()
{
    m_Impl->Unload();
}

bool FfmpegVideoPlayer::IsLoaded() const { return m_Impl->Loaded; }

void FfmpegVideoPlayer::Play()
{
    if (!m_Impl->Loaded)
        return;

    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        const double endThreshold = (std::max)(m_Impl->FrameDuration * 2.0, kMinEndThreshold);
        const bool spent = m_Impl->Ended ||
            (m_Impl->Duration > 0.0f &&
             m_Impl->PositionPts >= static_cast<double>(m_Impl->Duration) - endThreshold);
        if (spent)
            m_Impl->RequestSeekLocked(0.0);
        else
            m_Impl->ReAnchorLocked(m_Impl->PositionPts);
        m_Impl->Ended = false;
        m_Impl->Playing = true;
    }
    m_Impl->Cv.notify_all();
}

void FfmpegVideoPlayer::Pause()
{
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        m_Impl->Playing = false;
    }
    m_Impl->Cv.notify_all();
}

void FfmpegVideoPlayer::Stop()
{
    if (!m_Impl->Loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        m_Impl->Playing = false;
        m_Impl->Ended = false;
        m_Impl->RequestSeekLocked(0.0);
    }
    m_Impl->Cv.notify_all();
}

bool FfmpegVideoPlayer::IsPlaying() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Playing;
}

void FfmpegVideoPlayer::SetMuted(bool muted)
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    m_Impl->Muted = muted;
}

bool FfmpegVideoPlayer::IsMuted() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Muted;
}

bool FfmpegVideoPlayer::HasAudio() const { return false; }

void FfmpegVideoPlayer::SetLoop(bool loop)
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    m_Impl->Loop = loop;
}

bool FfmpegVideoPlayer::IsLooping() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Loop;
}

void FfmpegVideoPlayer::SetPlaybackSpeed(float speed)
{
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        // Re-anchoring on an unchanged value would restart the pacing window every
        // tick, and callers sync this from an inspector field every tick.
        if (speed == m_Impl->Speed)
            return;
        m_Impl->Speed = speed;
        m_Impl->ReAnchorLocked(m_Impl->PositionPts);
    }
    m_Impl->Cv.notify_all();
}

float FfmpegVideoPlayer::GetPlaybackSpeed() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Speed;
}

float FfmpegVideoPlayer::GetDuration() const { return m_Impl->Duration; }

float FfmpegVideoPlayer::GetCurrentTime() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return static_cast<float>(m_Impl->PositionPts);
}

void FfmpegVideoPlayer::Seek(float timeSeconds)
{
    if (!m_Impl->Loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        m_Impl->Ended = false;
        m_Impl->RequestSeekLocked(static_cast<double>(timeSeconds));
    }
    m_Impl->Cv.notify_all();
}

int FfmpegVideoPlayer::GetWidth()  const { return m_Impl->Width; }
int FfmpegVideoPlayer::GetHeight() const { return m_Impl->Height; }

VideoPixelFormat FfmpegVideoPlayer::GetFramePixelFormat() const
{
    return VideoPixelFormat::RGBA8;
}

bool FfmpegVideoPlayer::PollNewFrame()
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->HasReadyFrame;
}

bool FfmpegVideoPlayer::WaitForFrame(float timeoutSeconds)
{
    if (!m_Impl->Loaded)
        return false;
    std::unique_lock<std::mutex> lock(m_Impl->Mutex);
    m_Impl->Cv.wait_for(lock, SecondsToDuration(static_cast<double>(timeoutSeconds)),
        [this] { return m_Impl->HasReadyFrame || !m_Impl->Running || m_Impl->Ended; });
    return m_Impl->HasReadyFrame;
}

const uint8_t* FfmpegVideoPlayer::AcquireFramePointer(size_t* outSizeBytes)
{
    m_Impl->AcquireIntoPresentBuffer();
    if (m_Impl->PresentBuffer.empty())
    {
        if (outSizeBytes)
            *outSizeBytes = 0;
        return nullptr;
    }
    if (outSizeBytes)
        *outSizeBytes = m_Impl->PresentBuffer.size();
    return m_Impl->PresentBuffer.data();
}

void FfmpegVideoPlayer::GetFramePixels(uint8_t* outPixels)
{
    GetFrameRGBA(outPixels);
}

void FfmpegVideoPlayer::GetFrameRGBA(uint8_t* outPixels)
{
    if (!outPixels)
        return;
    m_Impl->AcquireIntoPresentBuffer();
    if (m_Impl->PresentBuffer.empty())
        return;
    std::memcpy(outPixels, m_Impl->PresentBuffer.data(), m_Impl->PresentBuffer.size());
}

uint64_t FfmpegVideoPlayer::GetPublishedFrameCount() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->PublishedFrames;
}

uint64_t FfmpegVideoPlayer::GetAcquiredFrameCount() const
{
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->AcquiredFrames;
}

bool ExtractThumbnailFrameRgbaFfmpeg(const std::string& path, int maxLongEdge,
                                     std::vector<uint8_t>& outRgba,
                                     int& outWidth, int& outHeight)
{
    outRgba.clear();
    outWidth = 0;
    outHeight = 0;
    if (path.empty() || maxLongEdge <= 0)
        return false;

    AVFormatContext* formatCtx = nullptr;
    if (avformat_open_input(&formatCtx, path.c_str(), nullptr, nullptr) < 0)
        return false;
    auto cleanupFormat = [&] {
        if (formatCtx)
            avformat_close_input(&formatCtx);
    };
    if (avformat_find_stream_info(formatCtx, nullptr) < 0)
    {
        cleanupFormat();
        return false;
    }

    int streamIndex = kNoStream;
    for (unsigned int i = 0; i < formatCtx->nb_streams; ++i)
    {
        if (formatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            streamIndex = static_cast<int>(i);
            break;
        }
    }
    if (streamIndex == kNoStream)
    {
        cleanupFormat();
        return false;
    }

    AVStream* stream = formatCtx->streams[streamIndex];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec)
    {
        cleanupFormat();
        return false;
    }
    AVCodecContext* codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx || avcodec_parameters_to_context(codecCtx, stream->codecpar) < 0 ||
        avcodec_open2(codecCtx, codec, nullptr) < 0)
    {
        if (codecCtx)
            avcodec_free_context(&codecCtx);
        cleanupFormat();
        return false;
    }

    const int srcW = codecCtx->width;
    const int srcH = codecCtx->height;
    if (srcW <= 0 || srcH <= 0)
    {
        avcodec_free_context(&codecCtx);
        cleanupFormat();
        return false;
    }

    const int longEdge = (std::max)(srcW, srcH);
    const float scale = longEdge > maxLongEdge ? static_cast<float>(maxLongEdge) / static_cast<float>(longEdge) : 1.0f;
    const int dstW = (std::max)(1, static_cast<int>(static_cast<float>(srcW) * scale + 0.5f));
    const int dstH = (std::max)(1, static_cast<int>(static_cast<float>(srcH) * scale + 0.5f));

    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    SwsContext* sws = nullptr;
    const double timeBase = av_q2d(stream->time_base);
    const double duration = formatCtx->duration != AV_NOPTS_VALUE
        ? static_cast<double>(formatCtx->duration) / static_cast<double>(AV_TIME_BASE)
        : 0.0;

    constexpr float kSeekSteps[] = {0.10f, 0.20f, 0.30f, 0.50f, 0.02f, 0.0f};
    constexpr float kMinBrightness = 15.0f;
    std::vector<uint8_t> bestRgba;
    float bestBrightness = -1.0f;

    auto decodeOneAt = [&](double timeSeconds) -> bool {
        if (timeSeconds > 0.0 && timeBase > 0.0)
            av_seek_frame(formatCtx, streamIndex, static_cast<int64_t>(timeSeconds / timeBase), AVSEEK_FLAG_BACKWARD);
        else
            av_seek_frame(formatCtx, streamIndex, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codecCtx);

        int packetsRead = 0;
        while (packetsRead < 120 && av_read_frame(formatCtx, packet) >= 0)
        {
            if (packet->stream_index != streamIndex)
            {
                av_packet_unref(packet);
                continue;
            }
            ++packetsRead;
            const int sent = avcodec_send_packet(codecCtx, packet);
            av_packet_unref(packet);
            if (sent < 0 && sent != AVERROR(EAGAIN))
                continue;
            if (avcodec_receive_frame(codecCtx, frame) == 0)
            {
                const auto srcFmt = static_cast<AVPixelFormat>(frame->format);
                if (!sws)
                {
                    sws = sws_getContext(srcW, srcH, srcFmt, dstW, dstH, AV_PIX_FMT_RGBA,
                                         SWS_BILINEAR, nullptr, nullptr, nullptr);
                }
                if (!sws)
                    return false;
                std::vector<uint8_t> candidate(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * kRgbaBytesPerPixel, 0);
                uint8_t* dstData[4] = {candidate.data(), nullptr, nullptr, nullptr};
                int dstLinesize[4] = {dstW * kRgbaBytesPerPixel, 0, 0, 0};
                sws_scale(sws, frame->data, frame->linesize, 0, srcH, dstData, dstLinesize);
                const size_t pixelCount = static_cast<size_t>(dstW) * static_cast<size_t>(dstH);
                uint64_t sum = 0;
                for (size_t i = 0; i < pixelCount; ++i)
                {
                    candidate[i * 4u + 3u] = 255u;
                    sum += candidate[i * 4u + 0u] + candidate[i * 4u + 1u] + candidate[i * 4u + 2u];
                }
                const float brightness = static_cast<float>(sum) / static_cast<float>(pixelCount * 3u);
                if (brightness > bestBrightness)
                {
                    bestBrightness = brightness;
                    bestRgba = std::move(candidate);
                }
                return brightness >= kMinBrightness;
            }
        }
        return false;
    };

    if (frame && packet)
    {
        for (float pct : kSeekSteps)
        {
            if (duration <= 0.0 && pct > 0.0f)
                continue;
            if (decodeOneAt(duration * static_cast<double>(pct)))
                break;
        }
    }

    if (sws)
        sws_freeContext(sws);
    if (packet)
        av_packet_free(&packet);
    if (frame)
        av_frame_free(&frame);
    avcodec_free_context(&codecCtx);
    cleanupFormat();

    if (bestRgba.empty())
        return false;
    outRgba = std::move(bestRgba);
    outWidth = dstW;
    outHeight = dstH;
    return true;
}

namespace
{
float ReadSampleSigned(const AVFrame* frame, int channel, int sample)
{
    const auto fmt = static_cast<AVSampleFormat>(frame->format);
    const bool planar = av_sample_fmt_is_planar(fmt) != 0;
    const int channels = std::max(1, frame->ch_layout.nb_channels);
    const uint8_t* ptr = planar ? frame->extended_data[channel] : frame->data[0];
    if (!ptr)
        return 0.0f;
    const size_t idx = planar ? static_cast<size_t>(sample)
                              : static_cast<size_t>(sample) * static_cast<size_t>(channels) + static_cast<size_t>(channel);
    switch (fmt)
    {
    case AV_SAMPLE_FMT_U8:
    case AV_SAMPLE_FMT_U8P:
        return (static_cast<float>(ptr[idx]) - 128.0f) / 128.0f;
    case AV_SAMPLE_FMT_S16:
    case AV_SAMPLE_FMT_S16P:
    {
        int16_t v = 0;
        std::memcpy(&v, ptr + idx * sizeof(int16_t), sizeof(int16_t));
        return static_cast<float>(v) / 32768.0f;
    }
    case AV_SAMPLE_FMT_S32:
    case AV_SAMPLE_FMT_S32P:
    {
        int32_t v = 0;
        std::memcpy(&v, ptr + idx * sizeof(int32_t), sizeof(int32_t));
        return static_cast<float>(static_cast<double>(v) / 2147483648.0);
    }
    case AV_SAMPLE_FMT_FLT:
    case AV_SAMPLE_FMT_FLTP:
    {
        float v = 0.0f;
        std::memcpy(&v, ptr + idx * sizeof(float), sizeof(float));
        return std::isfinite(v) ? v : 0.0f;
    }
    case AV_SAMPLE_FMT_DBL:
    case AV_SAMPLE_FMT_DBLP:
    {
        double v = 0.0;
        std::memcpy(&v, ptr + idx * sizeof(double), sizeof(double));
        return std::isfinite(v) ? static_cast<float>(v) : 0.0f;
    }
    default:
        return 0.0f;
    }
}

float ReadSampleAbs(const AVFrame* frame, int channel, int sample)
{
    return std::abs(ReadSampleSigned(frame, channel, sample));
}

std::string CleanSubtitleText(std::string_view raw, bool isAss)
{
    std::string out;
    out.reserve(raw.size());
    bool inAssBlock = false;
    bool inHtmlTag = false;
    if (isAss)
    {
        // ASS dialogue packets start with "ReadOrder,Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text".
        int commas = 0;
        size_t pos = 0;
        while (pos < raw.size() && commas < 8)
        {
            if (raw[pos] == ',')
                ++commas;
            ++pos;
        }
        if (commas == 8)
            raw = raw.substr(pos);
    }
    for (size_t i = 0; i < raw.size(); ++i)
    {
        const char ch = raw[i];
        if (ch == '\r')
            continue;
        if (isAss && ch == '{')
        {
            inAssBlock = true;
            continue;
        }
        if (inAssBlock)
        {
            if (ch == '}')
                inAssBlock = false;
            continue;
        }
        if (isAss && ch == '\x5c' && i + 1 < raw.size())
        {
            const char next = raw[i + 1];
            if (next == 'N' || next == 'n')
            {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (next == 'h')
            {
                out.push_back(' ');
                ++i;
                continue;
            }
        }
        if (ch == '<')
        {
            inHtmlTag = true;
            continue;
        }
        if (inHtmlTag)
        {
            if (ch == '>')
                inHtmlTag = false;
            continue;
        }
        out.push_back(ch);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\t'))
        out.pop_back();
    size_t start = 0;
    while (start < out.size() && (out[start] == '\n' || out[start] == ' ' || out[start] == '\t'))
        ++start;
    return start > 0 ? out.substr(start) : out;
}
} // namespace

bool ExtractAudioWaveformPeaksFfmpeg(const std::string& path, int maxBuckets,
                                     std::vector<float>& outPeaks,
                                     float& outDurationSeconds)
{
    outPeaks.clear();
    outDurationSeconds = 0.0f;
    if (path.empty() || maxBuckets <= 0)
        return false;

    const int buckets = std::clamp(maxBuckets, 8, 2048);
    AVFormatContext* formatCtx = nullptr;
    if (avformat_open_input(&formatCtx, path.c_str(), nullptr, nullptr) < 0)
        return false;
    auto cleanupFormat = [&] {
        if (formatCtx)
            avformat_close_input(&formatCtx);
    };
    if (avformat_find_stream_info(formatCtx, nullptr) < 0)
    {
        cleanupFormat();
        return false;
    }

    int streamIndex = kNoStream;
    for (unsigned int i = 0; i < formatCtx->nb_streams; ++i)
    {
        if (formatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        {
            streamIndex = static_cast<int>(i);
            break;
        }
    }
    if (streamIndex == kNoStream)
    {
        cleanupFormat();
        return false;
    }

    AVStream* stream = formatCtx->streams[streamIndex];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec)
    {
        cleanupFormat();
        return false;
    }
    AVCodecContext* codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx || avcodec_parameters_to_context(codecCtx, stream->codecpar) < 0 ||
        avcodec_open2(codecCtx, codec, nullptr) < 0)
    {
        if (codecCtx)
            avcodec_free_context(&codecCtx);
        cleanupFormat();
        return false;
    }

    const double timeBase = av_q2d(stream->time_base);
    double duration = 0.0;
    if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0 && timeBase > 0.0)
        duration = static_cast<double>(stream->duration) * timeBase;
    else if (formatCtx->duration != AV_NOPTS_VALUE && formatCtx->duration > 0)
        duration = static_cast<double>(formatCtx->duration) / static_cast<double>(AV_TIME_BASE);

    const int sampleRate = std::max(1, codecCtx->sample_rate);
    const double maxDecodeSeconds = 1800.0;
    const int64_t maxFramesToRead = static_cast<int64_t>(maxDecodeSeconds * sampleRate);

    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    std::vector<float> directBuckets(static_cast<size_t>(buckets), 0.0f);
    std::vector<float> chunkPeaks;
    int64_t totalSamples = 0;
    constexpr int kChunkSamples = 512;
    int chunkCursor = 0;
    float chunkMax = 0.0f;
    bool decodedAny = false;

    auto consumeFrame = [&](const AVFrame* f) {
        if (!f || f->nb_samples <= 0)
            return;
        const int channels = std::max(1, f->ch_layout.nb_channels);
        const int step = std::max(1, f->nb_samples / 64);
        const int64_t frameStartSample = totalSamples;
        totalSamples += f->nb_samples;
        double frameStartSec = static_cast<double>(frameStartSample) / static_cast<double>(sampleRate);
        if (f->pts != AV_NOPTS_VALUE && timeBase > 0.0)
            frameStartSec = std::max(0.0, static_cast<double>(f->pts) * timeBase);
        decodedAny = true;

        for (int s = 0; s < f->nb_samples; s += step)
        {
            float peak = 0.0f;
            for (int c = 0; c < channels; ++c)
                peak = std::max(peak, ReadSampleAbs(f, c, s));
            if (duration > 0.0)
            {
                const double t = frameStartSec + static_cast<double>(s) / static_cast<double>(sampleRate);
                const int idx = std::clamp(static_cast<int>((t / duration) * static_cast<double>(buckets)), 0, buckets - 1);
                directBuckets[static_cast<size_t>(idx)] = std::max(directBuckets[static_cast<size_t>(idx)], peak);
            }
            chunkMax = std::max(chunkMax, peak);
            chunkCursor += step;
            if (chunkCursor >= kChunkSamples)
            {
                if (chunkPeaks.size() < 65536)
                    chunkPeaks.push_back(chunkMax);
                chunkCursor = 0;
                chunkMax = 0.0f;
            }
        }
    };

    if (frame && packet)
    {
        while (totalSamples < maxFramesToRead && av_read_frame(formatCtx, packet) >= 0)
        {
            if (packet->stream_index != streamIndex)
            {
                av_packet_unref(packet);
                continue;
            }
            const int sent = avcodec_send_packet(codecCtx, packet);
            av_packet_unref(packet);
            if (sent < 0 && sent != AVERROR(EAGAIN))
                continue;
            while (avcodec_receive_frame(codecCtx, frame) == 0)
                consumeFrame(frame);
        }
        avcodec_send_packet(codecCtx, nullptr);
        while (totalSamples < maxFramesToRead && avcodec_receive_frame(codecCtx, frame) == 0)
            consumeFrame(frame);
    }

    if (packet)
        av_packet_free(&packet);
    if (frame)
        av_frame_free(&frame);
    avcodec_free_context(&codecCtx);
    cleanupFormat();

    if (!decodedAny)
        return false;

    if (chunkCursor > 0 && chunkPeaks.size() < 65536)
        chunkPeaks.push_back(chunkMax);

    std::vector<float> result(static_cast<size_t>(buckets), 0.0f);
    if (duration > 0.0)
    {
        result = std::move(directBuckets);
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
        duration = static_cast<double>(totalSamples) / static_cast<double>(sampleRate);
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
    outDurationSeconds = static_cast<float>(std::max(0.0, duration));
    return true;
}

bool ExtractAudioMonoPcmFfmpeg(const std::string& path, int targetSampleRate,
                               float maxDurationSeconds,
                               std::vector<float>& outSamples,
                               float& outDurationSeconds)
{
    outSamples.clear();
    outDurationSeconds = 0.0f;
    if (path.empty())
        return false;

    const int targetRate = std::clamp(targetSampleRate, 8000, 48000);
    const float maxDur = std::clamp(maxDurationSeconds, 1.0f, 300.0f);
    const size_t maxOutSamples = static_cast<size_t>(static_cast<double>(maxDur) * static_cast<double>(targetRate));

    AVFormatContext* formatCtx = nullptr;
    if (avformat_open_input(&formatCtx, path.c_str(), nullptr, nullptr) < 0)
        return false;
    auto cleanupFormat = [&] {
        if (formatCtx)
            avformat_close_input(&formatCtx);
    };
    if (avformat_find_stream_info(formatCtx, nullptr) < 0)
    {
        cleanupFormat();
        return false;
    }

    int streamIndex = kNoStream;
    for (unsigned int i = 0; i < formatCtx->nb_streams; ++i)
    {
        if (formatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        {
            streamIndex = static_cast<int>(i);
            break;
        }
    }
    if (streamIndex == kNoStream)
    {
        cleanupFormat();
        return false;
    }

    AVStream* stream = formatCtx->streams[streamIndex];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec)
    {
        cleanupFormat();
        return false;
    }
    AVCodecContext* codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx || avcodec_parameters_to_context(codecCtx, stream->codecpar) < 0 ||
        avcodec_open2(codecCtx, codec, nullptr) < 0)
    {
        if (codecCtx)
            avcodec_free_context(&codecCtx);
        cleanupFormat();
        return false;
    }

    const double timeBase = av_q2d(stream->time_base);
    double duration = 0.0;
    if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0 && timeBase > 0.0)
        duration = static_cast<double>(stream->duration) * timeBase;
    else if (formatCtx->duration != AV_NOPTS_VALUE && formatCtx->duration > 0)
        duration = static_cast<double>(formatCtx->duration) / static_cast<double>(AV_TIME_BASE);

    const int srcRate = std::max(1, codecCtx->sample_rate);
    const double step = static_cast<double>(srcRate) / static_cast<double>(targetRate);
    double srcPos = 0.0;
    int64_t totalSourceSamples = 0;
    float prevSample = 0.0f;
    bool hasPrevSample = false;

    if (duration > 0.0)
        outSamples.reserve(std::min(maxOutSamples, static_cast<size_t>(duration * targetRate) + 64u));

    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();

    auto consumeFrame = [&](const AVFrame* f) {
        if (!f || f->nb_samples <= 0 || outSamples.size() >= maxOutSamples)
            return;
        const int channels = std::max(1, f->ch_layout.nb_channels);
        const int64_t frameStart = totalSourceSamples;
        const int64_t frameEnd = frameStart + f->nb_samples;
        while (outSamples.size() < maxOutSamples && srcPos < static_cast<double>(frameEnd))
        {
            const double localPos = srcPos - static_cast<double>(frameStart);
            float sample = 0.0f;
            if (localPos < 0.0 && hasPrevSample)
            {
                const float frac = static_cast<float>(localPos + 1.0);
                float cur0 = 0.0f;
                for (int c = 0; c < channels; ++c)
                    cur0 += ReadSampleSigned(f, c, 0);
                cur0 /= static_cast<float>(channels);
                sample = Math::Lerp(prevSample, cur0, Math::Clamp01(frac));
            }
            else
            {
                const int idx0 = std::clamp(static_cast<int>(localPos), 0, f->nb_samples - 1);
                const int idx1 = std::min(idx0 + 1, f->nb_samples - 1);
                const float frac = Math::Clamp01(static_cast<float>(localPos - static_cast<double>(idx0)));
                float s0 = 0.0f;
                float s1 = 0.0f;
                for (int c = 0; c < channels; ++c)
                {
                    s0 += ReadSampleSigned(f, c, idx0);
                    s1 += ReadSampleSigned(f, c, idx1);
                }
                const float invCh = 1.0f / static_cast<float>(channels);
                sample = s0 * invCh + (s1 - s0) * invCh * frac;
            }
            outSamples.push_back(std::clamp(sample, -1.0f, 1.0f));
            srcPos += step;
        }
        float last = 0.0f;
        for (int c = 0; c < channels; ++c)
            last += ReadSampleSigned(f, c, f->nb_samples - 1);
        prevSample = last / static_cast<float>(channels);
        hasPrevSample = true;
        totalSourceSamples = frameEnd;
    };

    if (frame && packet)
    {
        while (outSamples.size() < maxOutSamples && av_read_frame(formatCtx, packet) >= 0)
        {
            if (packet->stream_index != streamIndex)
            {
                av_packet_unref(packet);
                continue;
            }
            const int sent = avcodec_send_packet(codecCtx, packet);
            av_packet_unref(packet);
            if (sent < 0 && sent != AVERROR(EAGAIN))
                continue;
            while (avcodec_receive_frame(codecCtx, frame) == 0)
                consumeFrame(frame);
        }
        avcodec_send_packet(codecCtx, nullptr);
        while (outSamples.size() < maxOutSamples && avcodec_receive_frame(codecCtx, frame) == 0)
            consumeFrame(frame);
    }

    if (packet)
        av_packet_free(&packet);
    if (frame)
        av_frame_free(&frame);
    avcodec_free_context(&codecCtx);
    cleanupFormat();

    if (outSamples.empty())
        return false;
    if (duration <= 0.0 && totalSourceSamples > 0)
        duration = static_cast<double>(totalSourceSamples) / static_cast<double>(srcRate);
    outDurationSeconds = static_cast<float>(std::max(0.0, duration));
    return true;
}

bool ExtractEmbeddedSubtitlesFfmpeg(const std::string& path,
                                    std::vector<VideoSubtitleTrack>& outTracks)
{
    outTracks.clear();
    if (path.empty())
        return false;

    AVFormatContext* formatCtx = nullptr;
    if (avformat_open_input(&formatCtx, path.c_str(), nullptr, nullptr) < 0)
        return false;
    auto cleanupFormat = [&] {
        if (formatCtx)
            avformat_close_input(&formatCtx);
    };
    if (avformat_find_stream_info(formatCtx, nullptr) < 0)
    {
        cleanupFormat();
        return false;
    }

    struct StreamDecoder
    {
        int StreamIndex = kNoStream;
        double TimeBase = 0.0;
        AVCodecContext* CodecCtx = nullptr;
        VideoSubtitleTrack Track;
    };
    std::vector<StreamDecoder> decoders;
    for (unsigned int i = 0; i < formatCtx->nb_streams; ++i)
    {
        AVStream* stream = formatCtx->streams[i];
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE)
            continue;
        const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!codec)
            continue;
        AVCodecContext* ctx = avcodec_alloc_context3(codec);
        if (!ctx || avcodec_parameters_to_context(ctx, stream->codecpar) < 0 ||
            avcodec_open2(ctx, codec, nullptr) < 0)
        {
            if (ctx)
                avcodec_free_context(&ctx);
            continue;
        }
        StreamDecoder dec;
        dec.StreamIndex = static_cast<int>(i);
        dec.TimeBase = av_q2d(stream->time_base);
        dec.CodecCtx = ctx;
        dec.Track.StreamIndex = static_cast<int>(i);
        if (AVDictionaryEntry* lang = av_dict_get(stream->metadata, "language", nullptr, 0); lang && lang->value)
            dec.Track.Language = lang->value;
        if (AVDictionaryEntry* title = av_dict_get(stream->metadata, "title", nullptr, 0); title && title->value)
            dec.Track.Title = title->value;
        if (dec.Track.Language.empty())
            dec.Track.Language = "track" + std::to_string(decoders.size() + 1);
        decoders.push_back(std::move(dec));
    }

    if (decoders.empty())
    {
        cleanupFormat();
        return false;
    }

    AVPacket* packet = av_packet_alloc();
    if (packet)
    {
        while (av_read_frame(formatCtx, packet) >= 0)
        {
            for (auto& dec : decoders)
            {
                if (packet->stream_index != dec.StreamIndex)
                    continue;
                AVSubtitle sub{};
                int gotSub = 0;
                if (avcodec_decode_subtitle2(dec.CodecCtx, &sub, &gotSub, packet) >= 0 && gotSub)
                {
                    const double baseSec = packet->pts != AV_NOPTS_VALUE
                        ? static_cast<double>(packet->pts) * dec.TimeBase
                        : static_cast<double>(sub.pts) / static_cast<double>(AV_TIME_BASE);
                    const double startSec = baseSec + static_cast<double>(sub.start_display_time) / 1000.0;
                    double endSec = baseSec + static_cast<double>(sub.end_display_time) / 1000.0;
                    if (endSec <= startSec && packet->duration > 0 && dec.TimeBase > 0.0)
                        endSec = startSec + static_cast<double>(packet->duration) * dec.TimeBase;
                    if (endSec <= startSec)
                        endSec = startSec + 2.5;

                    std::string combined;
                    for (unsigned int r = 0; r < sub.num_rects; ++r)
                    {
                        const AVSubtitleRect* rect = sub.rects[r];
                        if (!rect)
                            continue;
                        std::string line;
                        if (rect->type == SUBTITLE_ASS && rect->ass)
                            line = CleanSubtitleText(rect->ass, true);
                        else if (rect->type == SUBTITLE_TEXT && rect->text)
                            line = CleanSubtitleText(rect->text, false);
                        if (!line.empty())
                        {
                            if (!combined.empty())
                                combined.push_back('\n');
                            combined += line;
                        }
                    }
                    if (!combined.empty())
                        dec.Track.Cues.push_back({static_cast<float>(std::max(0.0, startSec)),
                                                  static_cast<float>(std::max(0.0, endSec)),
                                                  std::move(combined)});
                    avsubtitle_free(&sub);
                }
                break;
            }
            av_packet_unref(packet);
        }
        av_packet_free(&packet);
    }

    for (auto& dec : decoders)
    {
        if (dec.CodecCtx)
            avcodec_free_context(&dec.CodecCtx);
        if (!dec.Track.Cues.empty())
            outTracks.push_back(std::move(dec.Track));
    }
    cleanupFormat();
    return !outTracks.empty();
}

#if !defined(__APPLE__)
struct VideoPlayer::Impl
{
    FfmpegVideoPlayer Backend;
};

VideoPlayer::VideoPlayer() : m_Impl(std::make_unique<Impl>()) {}
VideoPlayer::~VideoPlayer() = default;
bool VideoPlayer::Load(const std::string& path) { return m_Impl->Backend.Load(path); }
void VideoPlayer::Unload() { m_Impl->Backend.Unload(); }
bool VideoPlayer::IsLoaded() const { return m_Impl->Backend.IsLoaded(); }
void VideoPlayer::Play() { m_Impl->Backend.Play(); }
void VideoPlayer::Pause() { m_Impl->Backend.Pause(); }
void VideoPlayer::Stop() { m_Impl->Backend.Stop(); }
bool VideoPlayer::IsPlaying() const { return m_Impl->Backend.IsPlaying(); }
void VideoPlayer::SetMuted(bool muted) { m_Impl->Backend.SetMuted(muted); }
bool VideoPlayer::IsMuted() const { return m_Impl->Backend.IsMuted(); }
bool VideoPlayer::HasAudio() const { return m_Impl->Backend.HasAudio(); }
void VideoPlayer::SetLoop(bool loop) { m_Impl->Backend.SetLoop(loop); }
bool VideoPlayer::IsLooping() const { return m_Impl->Backend.IsLooping(); }
void VideoPlayer::SetPlaybackSpeed(float speed) { m_Impl->Backend.SetPlaybackSpeed(speed); }
float VideoPlayer::GetPlaybackSpeed() const { return m_Impl->Backend.GetPlaybackSpeed(); }
float VideoPlayer::GetDuration() const { return m_Impl->Backend.GetDuration(); }
float VideoPlayer::GetCurrentTime() const { return m_Impl->Backend.GetCurrentTime(); }
void VideoPlayer::Seek(float timeSeconds) { m_Impl->Backend.Seek(timeSeconds); }
int VideoPlayer::GetWidth() const { return m_Impl->Backend.GetWidth(); }
int VideoPlayer::GetHeight() const { return m_Impl->Backend.GetHeight(); }
VideoPixelFormat VideoPlayer::GetFramePixelFormat() const { return m_Impl->Backend.GetFramePixelFormat(); }
bool VideoPlayer::PollNewFrame() { return m_Impl->Backend.PollNewFrame(); }
bool VideoPlayer::WaitForFrame(float timeoutSeconds) { return m_Impl->Backend.WaitForFrame(timeoutSeconds); }
const uint8_t* VideoPlayer::AcquireFramePointer(size_t* outSizeBytes) { return m_Impl->Backend.AcquireFramePointer(outSizeBytes); }
void VideoPlayer::GetFramePixels(uint8_t* outPixels) { m_Impl->Backend.GetFramePixels(outPixels); }
void VideoPlayer::GetFrameRGBA(uint8_t* outPixels) { m_Impl->Backend.GetFrameRGBA(outPixels); }
bool VideoPlayer::ExtractThumbnailFrameRGBA(const std::string& path, int maxLongEdge,
                                            std::vector<uint8_t>& outRgba,
                                            int& outWidth, int& outHeight)
{
    return ExtractThumbnailFrameRgbaFfmpeg(path, maxLongEdge, outRgba, outWidth, outHeight);
}
bool VideoPlayer::ExtractAudioWaveformPeaks(const std::string& path, int maxBuckets,
                                            std::vector<float>& outPeaks,
                                            float& outDurationSeconds)
{
    return ExtractAudioWaveformPeaksFfmpeg(path, maxBuckets, outPeaks, outDurationSeconds);
}
bool VideoPlayer::ExtractAudioMonoPcm(const std::string& path, int targetSampleRate,
                                      float maxDurationSeconds,
                                      std::vector<float>& outSamples,
                                      float& outDurationSeconds)
{
    return ExtractAudioMonoPcmFfmpeg(path, targetSampleRate, maxDurationSeconds, outSamples, outDurationSeconds);
}
bool VideoPlayer::ExtractEmbeddedSubtitles(const std::string& path,
                                           std::vector<VideoSubtitleTrack>& outTracks)
{
    return ExtractEmbeddedSubtitlesFfmpeg(path, outTracks);
}
uint64_t VideoPlayer::GetPublishedFrameCount() const { return m_Impl->Backend.GetPublishedFrameCount(); }
uint64_t VideoPlayer::GetAcquiredFrameCount() const { return m_Impl->Backend.GetAcquiredFrameCount(); }
#endif

} // namespace GameEngine::Video
