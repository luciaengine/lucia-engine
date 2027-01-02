#include "Video/VideoPlayer.h"
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
#include "VideoPlayerFFmpegBackend.h"
#endif

#import <AVFoundation/AVFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/QuartzCore.h>
#import <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace GameEngine::Video
{
namespace
{
using Clock = std::chrono::steady_clock;

constexpr double kDefaultFrameRate = 30.0;
// AVFoundation makes a frame available for one host-time window; pulling at
// exactly the frame interval can straddle it and see every other frame, so the
// pump runs at a multiple of the source rate. A pull that finds nothing costs
// one hasNewPixelBufferForItemTime call.
constexpr double kPullOversample = 2.0;
constexpr double kMinPullInterval = 0.001;
constexpr double kMaxPullInterval = 0.1;
// How close to the duration counts as reaching the end. AVPlayer's clock stops a
// frame short of the nominal duration on many sources.
constexpr float kEndThresholdSeconds = 0.05f;
// A pull asked for while paused (load, seek) retries: the frame for a new time
// is not available the instant the seek is issued.
constexpr int kPausedPullAttempts = 30;
constexpr double kPausedPullInterval = 0.02;
// Run-loop slice the load-time first-frame pull gives AVFoundation between tries.
constexpr CFTimeInterval kLoadPullRunLoopSlice = 0.02;
constexpr int kBytesPerPixel = 4;
constexpr float kMinThumbnailBrightness = 15.0f;
constexpr double kThumbnailSeekToleranceSeconds = 1.0;
constexpr size_t kMaxScrubCacheBytes = 128u * 1024u * 1024u;

float AveragePixelBrightness(const std::vector<uint8_t>& rgba, int width, int height)
{
    if (rgba.empty() || width <= 0 || height <= 0)
        return 0.0f;
    uint64_t sum = 0;
    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < pixelCount; ++i)
    {
        sum += rgba[i * 4u + 0u];
        sum += rgba[i * 4u + 1u];
        sum += rgba[i * 4u + 2u];
    }
    return static_cast<float>(sum) / static_cast<float>(pixelCount * 3u);
}

bool RenderCgImageToRgba(CGImageRef image, std::vector<uint8_t>& outRgba, int& outWidth, int& outHeight)
{
    if (!image)
        return false;
    const size_t width = CGImageGetWidth(image);
    const size_t height = CGImageGetHeight(image);
    if (width == 0 || height == 0)
        return false;

    const size_t bytesPerRow = width * kBytesPerPixel;
    std::vector<uint8_t> pixels(bytesPerRow * height, 0);
    CGColorSpaceRef colorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!colorSpace)
        colorSpace = CGColorSpaceCreateDeviceRGB();
    if (!colorSpace)
        return false;

    constexpr CGBitmapInfo kBitmapInfo =
        static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big;
    CGContextRef context = CGBitmapContextCreate(pixels.data(), width, height, 8, bytesPerRow,
                                                 colorSpace, kBitmapInfo);
    CGColorSpaceRelease(colorSpace);
    if (!context)
        return false;

    CGContextDrawImage(context, CGRectMake(0.0, 0.0, static_cast<CGFloat>(width), static_cast<CGFloat>(height)),
                       image);
    CGContextRelease(context);

    const size_t pixelCount = width * height;
    for (size_t i = 0; i < pixelCount; ++i)
        pixels[i * 4u + 3u] = 255u;

    outRgba = std::move(pixels);
    outWidth = static_cast<int>(width);
    outHeight = static_cast<int>(height);
    return true;
}

std::chrono::nanoseconds SecondsToDuration(double seconds)
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::duration<double>(seconds));
}

void RegisterSupplementalCodecsOnce()
{
    static std::once_flag once;
    std::call_once(once, [] {
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 110000
        if (@available(macOS 11.0, *))
            VTRegisterSupplementalVideoDecoderIfAvailable(kCMVideoCodecType_VP9);
#endif
    });
}

// AVFoundation decodes H.264 High 4:4:4 Predictive (profile_idc 244, e.g.
// planar RGB `gbrp` outputs) through a YCbCr matrix, producing green frames.
bool NeedsFfmpegColorFallback(AVAsset* asset)
{
    if (!asset)
        return false;
    for (AVAssetTrack* candidate in asset.tracks)
    {
        if (![candidate.mediaType isEqualToString:AVMediaTypeVideo])
            continue;
        for (id rawDesc in candidate.formatDescriptions)
        {
            CMFormatDescriptionRef desc = (__bridge CMFormatDescriptionRef)rawDesc;
            if (!desc)
                continue;
            CFDictionaryRef extensions = CMFormatDescriptionGetExtensions(desc);
            if (!extensions)
                continue;
            const void* matrixVal = CFDictionaryGetValue(extensions, kCMFormatDescriptionExtension_YCbCrMatrix);
            if (matrixVal && CFGetTypeID(matrixVal) == CFStringGetTypeID())
            {
                NSString* matrix = (__bridge NSString*)matrixVal;
                if ([matrix caseInsensitiveCompare:@"Identity"] == NSOrderedSame ||
                    [matrix caseInsensitiveCompare:@"GBR"] == NSOrderedSame)
                    return true;
            }
            const void* atomsVal =
                CFDictionaryGetValue(extensions, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
            if (atomsVal && CFGetTypeID(atomsVal) == CFDictionaryGetTypeID())
            {
                NSDictionary* atoms = (__bridge NSDictionary*)atomsVal;
                NSData* avcc = atoms[@"avcC"];
                if ([avcc isKindOfClass:[NSData class]] && avcc.length >= 4)
                {
                    const uint8_t* bytes = static_cast<const uint8_t*>(avcc.bytes);
                    if (bytes[1] == 244u)
                        return true;
                }
            }
        }
    }
    return false;
}
} // namespace

// AVFoundation decodes on its own threads and paces itself off the host clock,
// but a decoded frame only becomes a published frame when someone pulls it. This
// player owns a pump thread that does that pull at the source's own rate, so
// playback advances whether or not the caller ticks — the same contract the
// FFmpeg backend's decode thread provides. The caller samples whatever frame is
// ready and never waits for a pull.
//
// Threading: Mutex guards the shared state AND serialises every AVFoundation
// call, since a caller changing rate or seeking must not overlap the pump's pull.
// It is never held across the frame copy — the pump takes the pixel buffer under
// the lock, converts outside it, and re-takes it to publish. AVFoundation objects
// are created and released by Load/Unload while no pump thread exists.
struct VideoPlayer::Impl
{
    // ── Immutable between Load and Unload ─────────────────────────────────
    AVPlayer* player = nil;
    AVPlayerItem* item = nil;
    AVPlayerItemVideoOutput* output = nil;
    float duration = 0.0f;
    double frameInterval = 1.0 / kDefaultFrameRate;
    bool loaded = false;   // written only by Load/Unload
    bool HasAudioTrack = false;

    // ── Shared handoff ────────────────────────────────────────────────────
    mutable std::mutex Mutex;
    std::condition_variable Cv;
    std::vector<uint8_t> ReadyBuffer;
    bool HasReadyFrame = false;
    bool Running = false;
    bool Playing = false;
    bool Loop = true;
    bool Muted = false;
    bool Ended = false;
    float Speed = 1.0f;
    int Width = 0;
    int Height = 0;
    float Position = 0.0f;
    // Pulls still owed to a paused player so a seek or a first frame shows up
    // without the caller resuming playback.
    int PausedPullsLeft = 0;
    uint64_t PublishedFrames = 0;
    uint64_t AcquiredFrames = 0;

    struct SeekSync
    {
        std::mutex Mutex;
        bool Alive = true;
        VideoPlayer::Impl* Owner = nullptr;
    };
    struct ScrubCacheEntry
    {
        int64_t FrameIndex = -1;
        float Pts = 0.0f;
        uint64_t LastUsed = 0;
        std::vector<uint8_t> Pixels;
    };
    bool SeekInFlight = false;
    bool HasQueuedSeek = false;
    float QueuedSeekTime = 0.0f;
    float LastDispatchedSeekTime = -1.0f;
    bool NeedsExactSettle = false;
    float ExactSettleTime = 0.0f;
    std::chrono::steady_clock::time_point LastPausedSeekInput{};
    std::chrono::steady_clock::time_point LastPausedDispatch{};
    uint64_t SeekGeneration = 0;
    std::shared_ptr<SeekSync> SeekState;
    std::vector<ScrubCacheEntry> ScrubCache;
    size_t ScrubCacheBytes = 0;
    uint64_t ScrubCacheTick = 0;

    // ── Seek-completion conversion scratch (always lock before Mutex) ─────
    std::mutex ScrubConvertMutex;
    std::vector<uint8_t> ScrubScratchBuffer;

    // ── Pump-thread-owned ─────────────────────────────────────────────────
    std::vector<uint8_t> DecodeBuffer;

    // ── Caller-owned ──────────────────────────────────────────────────────
    std::vector<uint8_t> PresentBuffer;
    std::thread Thread;
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    std::unique_ptr<FfmpegVideoPlayer> FfmpegFallback;
    // Audio-only AVPlayer companion used when video decoding falls back to
    // FFmpeg (e.g. H.264 High 4:4:4 gbrp) so native audio tracks (ALAC/AAC)
    // still play and stay synced across Play/Pause/Stop/Seek/SetMuted.
    AVPlayer* FfmpegAudioPlayer = nil;
    AVPlayerItem* FfmpegAudioItem = nil;
    bool FfmpegHasAudio = false;
#endif

    ~Impl() { Unload(); }

    void StartThread()
    {
        {
            std::lock_guard<std::mutex> guard(Mutex);
            Running = true;
        }
        Thread = std::thread([this] { PumpLoop(); });
    }

    void StopThread()
    {
        if (SeekState)
        {
            std::lock_guard<std::mutex> guard(SeekState->Mutex);
            SeekState->Alive = false;
            SeekState->Owner = nullptr;
        }
        SeekState.reset();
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
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
        FfmpegFallback.reset();
        if (FfmpegAudioPlayer)
        {
            [FfmpegAudioPlayer pause];
            [FfmpegAudioPlayer replaceCurrentItemWithPlayerItem:nil];
            [FfmpegAudioPlayer release];
            FfmpegAudioPlayer = nil;
        }
        if (FfmpegAudioItem)
        {
            [FfmpegAudioItem release];
            FfmpegAudioItem = nil;
        }
        FfmpegHasAudio = false;
#endif
        // Join BEFORE releasing the AVFoundation objects: the pump dereferences
        // them, so tearing them down under a live thread is a use-after-free.
        StopThread();

        if (player)
            [player pause];
        if (item && output)
            [item removeOutput:output];
        if (player)
        {
            [player replaceCurrentItemWithPlayerItem:nil];
            [player release];
            player = nil;
        }
        if (output)
            [output release];
        if (item)
            [item release];
        item = nil;
        output = nil;

        duration = 0.0f;
        SeekInFlight = false;
        HasQueuedSeek = false;
        QueuedSeekTime = 0.0f;
        LastDispatchedSeekTime = -1.0f;
        SeekGeneration = 0;
        ScrubCache.clear();
        ScrubCacheBytes = 0;
        ScrubCacheTick = 0;
        frameInterval = 1.0 / kDefaultFrameRate;
        loaded = false;
        HasAudioTrack = false;

        HasReadyFrame = false;
        Playing = false;
        Ended = false;
        Width = 0;
        Height = 0;
        Position = 0.0f;
        PausedPullsLeft = 0;
        PublishedFrames = 0;
        AcquiredFrames = 0;

        std::vector<uint8_t>().swap(DecodeBuffer);
        std::vector<uint8_t>().swap(ReadyBuffer);
        std::vector<uint8_t>().swap(PresentBuffer);
        std::vector<uint8_t>().swap(ScrubScratchBuffer);
    }

    int64_t FrameIndexForTimeLocked(float timeSeconds) const
    {
        if (frameInterval <= 0.0)
            return -1;
        return static_cast<int64_t>(std::llround(static_cast<double>(std::max(0.0f, timeSeconds)) / frameInterval));
    }

    ScrubCacheEntry* FindScrubCacheLocked(int64_t frameIndex)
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

    void StoreScrubCacheLocked(int64_t frameIndex, float pts, const std::vector<uint8_t>& pixels)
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

    float CurrentTimeLocked() const
    {
        if (Ended || (!Playing && (SeekInFlight || HasQueuedSeek)))
            return Position;
        if (!player)
            return 0.0f;
        return static_cast<float>(CMTimeGetSeconds(player.currentTime));
    }

    void DispatchSeekLocked(float timeSeconds, bool fastScrub = false)
    {
        if (!player)
            return;
        const float clamped = duration > 0.0f
            ? std::clamp(timeSeconds, 0.0f, duration)
            : std::max(0.0f, timeSeconds);
        const float jumpDist = LastDispatchedSeekTime >= 0.0f
            ? std::abs(clamped - LastDispatchedSeekTime)
            : 0.0f;
        CMTime tolerance = kCMTimeZero;
        if (fastScrub && !Playing)
        {
            tolerance = jumpDist > 0.5f ? kCMTimePositiveInfinity : CMTimeMakeWithSeconds(0.25, 600);
            NeedsExactSettle = true;
            ExactSettleTime = clamped;
        }
        else
        {
            NeedsExactSettle = false;
        }
        CMTime target = CMTimeMakeWithSeconds(static_cast<Float64>(clamped), 600);
        if (!SeekState)
        {
            SeekState = std::make_shared<SeekSync>();
            SeekState->Owner = this;
        }
        std::shared_ptr<SeekSync> sync = SeekState;
        const uint64_t generation = ++SeekGeneration;
        LastDispatchedSeekTime = clamped;
        if (!Playing)
            LastPausedDispatch = std::chrono::steady_clock::now();
        SeekInFlight = true;
        // Pull the decoded frame right as each seek completes before launching a
        // queued seek, so continuous scrubbing updates live instead of waiting
        // until the mouse stops moving.
        [player seekToTime:target
           toleranceBefore:tolerance
            toleranceAfter:tolerance
         completionHandler:^(BOOL) {
             // Defer off AVFoundation's calling stack: canceling a prior seek from
             // inside SeekLocked() can fire its completion block synchronously while
             // owner->Mutex is already held.
             dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
             std::lock_guard<std::mutex> syncGuard(sync->Mutex);
             if (!sync->Alive || !sync->Owner)
                 return;
             Impl* owner = sync->Owner;
             CVPixelBufferRef readyBuffer = nullptr;
             bool isCurrent = false;
             {
                 std::lock_guard<std::mutex> guard(owner->Mutex);
                 isCurrent = (generation == owner->SeekGeneration);
                 if (!isCurrent)
                     return;
                 owner->SeekInFlight = false;
                 if (!owner->Playing)
                 {
                     owner->PausedPullsLeft = kPausedPullAttempts;
                     if (owner->output && owner->item)
                         readyBuffer = [owner->output copyPixelBufferForItemTime:[owner->item currentTime] itemTimeForDisplay:nil];
                 }
             }
             if (readyBuffer)
             {
                 int width = 0;
                 int height = 0;
                 std::lock_guard<std::mutex> convertGuard(owner->ScrubConvertMutex);
                 const bool converted = ConvertPixelBufferToBgra(readyBuffer, owner->ScrubScratchBuffer, width, height);
                 CVBufferRelease(readyBuffer);
                 if (converted)
                 {
                     std::lock_guard<std::mutex> guard(owner->Mutex);
                     if (generation == owner->SeekGeneration)
                     {
                         owner->ScrubScratchBuffer.swap(owner->ReadyBuffer);
                         owner->HasReadyFrame = true;
                         owner->Width = width;
                         owner->Height = height;
                         const float actualPts = owner->CurrentTimeLocked();
                         owner->Position = actualPts;
                         owner->StoreScrubCacheLocked(
                             owner->FrameIndexForTimeLocked(actualPts), actualPts, owner->ReadyBuffer);
                         ++owner->PublishedFrames;
                         owner->PausedPullsLeft = 0;
                     }
                 }
             }
             {
                 std::lock_guard<std::mutex> guard(owner->Mutex);
                 if (owner->HasQueuedSeek)
                 {
                     const float nextTime = owner->QueuedSeekTime;
                     owner->HasQueuedSeek = false;
                     const float nextClamped = owner->duration > 0.0f
                         ? std::clamp(nextTime, 0.0f, owner->duration)
                         : std::max(0.0f, nextTime);
                     const bool nearBoundary = nextClamped <= 0.001f ||
                         (owner->duration > 0.0f && nextClamped >= owner->duration - 0.001f);
                     const bool sameFrame = !owner->Playing && !nearBoundary &&
                         owner->LastDispatchedSeekTime >= 0.0f &&
                         std::abs(nextClamped - owner->LastDispatchedSeekTime) <
                             static_cast<float>(owner->frameInterval * 0.45);
                     if (!sameFrame)
                     {
                         const auto sinceInputMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - owner->LastPausedSeekInput).count();
                         const bool fastNext = !owner->Playing && !nearBoundary &&
                             (std::abs(nextClamped - owner->LastDispatchedSeekTime) > 0.12f || sinceInputMs < 100);
                         owner->DispatchSeekLocked(nextTime, fastNext);
                     }
                 }
             }
             owner->Cv.notify_all();
             });
         }];
    }

    void SeekLocked(float timeSeconds)
    {
        const float clamped = duration > 0.0f
            ? std::clamp(timeSeconds, 0.0f, duration)
            : std::max(0.0f, timeSeconds);
        Position = clamped;
        Ended = false;
        const auto now = std::chrono::steady_clock::now();
        bool fastScrub = false;
        if (!Playing)
        {
            const auto elapsedSinceDispatchMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - LastPausedDispatch).count();
            LastPausedSeekInput = now;
            const int64_t frameIndex = FrameIndexForTimeLocked(clamped);
            if (ScrubCacheEntry* hit = FindScrubCacheLocked(frameIndex))
            {
                ++SeekGeneration;
                LastDispatchedSeekTime = clamped;
                HasQueuedSeek = false;
                NeedsExactSettle = false;
                ReadyBuffer = hit->Pixels;
                HasReadyFrame = true;
                ++PublishedFrames;
                PausedPullsLeft = 0;
                Cv.notify_all();
                return;
            }
            const bool nearBoundary = clamped <= 0.001f ||
                (duration > 0.0f && clamped >= duration - 0.001f);
            if (!nearBoundary && LastDispatchedSeekTime >= 0.0f &&
                std::abs(clamped - LastDispatchedSeekTime) < static_cast<float>(frameInterval * 0.45))
            {
                return;
            }
            fastScrub = !nearBoundary && LastDispatchedSeekTime >= 0.0f &&
                std::abs(clamped - LastDispatchedSeekTime) > 0.15f &&
                elapsedSinceDispatchMs < 150;
        }
        if (SeekInFlight && !Playing)
        {
            HasQueuedSeek = true;
            QueuedSeekTime = clamped;
            NeedsExactSettle = true;
            ExactSettleTime = clamped;
            return;
        }
        HasQueuedSeek = false;
        DispatchSeekLocked(clamped, fastScrub);
    }

    double PullIntervalLocked() const
    {
        const double speed = Speed > 0.0f ? static_cast<double>(Speed) : 1.0;
        return std::clamp(frameInterval / (speed * kPullOversample),
                          kMinPullInterval, kMaxPullInterval);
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

    // ── Frame pull ────────────────────────────────────────────────────────

    CVPixelBufferRef CopyPixelBufferAtTimeLocked(CMTime itemTime)
    {
        if (!output || !CMTIME_IS_VALID(itemTime))
            return nullptr;
        if (![output hasNewPixelBufferForItemTime:itemTime])
            return nullptr;
        return [output copyPixelBufferForItemTime:itemTime itemTimeForDisplay:nil];
    }

    // Pull the frame that corresponds to the current host display time. After a
    // seek or a clip reload AVFoundation can temporarily miss that host-time
    // mapping, so fall back to the item's own playback time.
    CVPixelBufferRef CopyCurrentPixelBufferLocked()
    {
        if (!output || !item)
            return nullptr;
        // While paused, host time stops tracking seeks; read the item clock first,
        // and fall back to a direct copy because hasNewPixelBufferForItemTime can
        // stay false after backward or repeated scrubs while paused.
        if (!Playing)
        {
            const CMTime itemTime = [item currentTime];
            CVPixelBufferRef pausedBuffer = CopyPixelBufferAtTimeLocked(itemTime);
            if (!pausedBuffer && CMTIME_IS_VALID(itemTime))
                pausedBuffer = [output copyPixelBufferForItemTime:itemTime itemTimeForDisplay:nil];
            if (pausedBuffer)
                return pausedBuffer;
        }
        CVPixelBufferRef pixelBuffer =
            CopyPixelBufferAtTimeLocked([output itemTimeForHostTime:CACurrentMediaTime()]);
        if (!pixelBuffer)
            pixelBuffer = CopyPixelBufferAtTimeLocked([item currentTime]);
        return pixelBuffer;
    }

    // Static helper so both PumpLoop (DecodeBuffer) and seek completion (local
    // scratch buffer) convert frames without racing on DecodeBuffer or holding Mutex.
    static bool ConvertPixelBufferToBgra(CVPixelBufferRef pixelBuffer,
                                         std::vector<uint8_t>& outBuffer,
                                         int& outWidth, int& outHeight)
    {
        CVPixelBufferLockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);

        const int w = static_cast<int>(CVPixelBufferGetWidth(pixelBuffer));
        const int h = static_cast<int>(CVPixelBufferGetHeight(pixelBuffer));
        const size_t bytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer);
        const uint8_t* src = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddress(pixelBuffer));
        if (!src || w <= 0 || h <= 0)
        {
            CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
            return false;
        }

        const size_t dstStride = static_cast<size_t>(w) * kBytesPerPixel;
        outBuffer.resize(dstStride * static_cast<size_t>(h));
        uint8_t* dst = outBuffer.data();
        if (bytesPerRow == dstStride)
        {
            std::memcpy(dst, src, static_cast<size_t>(h) * dstStride);
        }
        else
        {
            for (int row = 0; row < h; ++row)
                std::memcpy(dst + row * dstStride, src + row * bytesPerRow, dstStride);
        }

        CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
        outWidth = w;
        outHeight = h;
        return true;
    }

    bool ConvertIntoDecodeBuffer(CVPixelBufferRef pixelBuffer, int& outWidth, int& outHeight)
    {
        return ConvertPixelBufferToBgra(pixelBuffer, DecodeBuffer, outWidth, outHeight);
    }

    void PublishLocked(int width, int height)
    {
        DecodeBuffer.swap(ReadyBuffer);
        HasReadyFrame = true;
        Width = width;
        Height = height;
        Position = CurrentTimeLocked();
        ++PublishedFrames;
        PausedPullsLeft = 0;
    }

    // Pull, convert and publish one frame if AVFoundation has one ready. Releases
    // the lock across the copy, so the caller must re-check any state it cached.
    // Publishing after a stop request is harmless: StopThread joins before Unload
    // touches the buffers.
    bool PullAndPublishLocked(std::unique_lock<std::mutex>& lock)
    {
        CVPixelBufferRef pixelBuffer = CopyCurrentPixelBufferLocked();
        if (!pixelBuffer)
            return false;

        lock.unlock();
        int width = 0;
        int height = 0;
        const bool converted = ConvertIntoDecodeBuffer(pixelBuffer, width, height);
        CVBufferRelease(pixelBuffer);
        lock.lock();

        if (!converted)
            return false;
        PublishLocked(width, height);
        return true;
    }

    // AVPlayer does not update this player's lightweight state at the end of the
    // source, so the pump keeps it in sync — and restarts a looping source itself
    // rather than waiting for a caller's tick to notice.
    void UpdateEndStateLocked()
    {
        if (!Playing || duration <= 0.0f)
            return;
        const float cur = CurrentTimeLocked();
        Position = cur;
        if (cur < duration - kEndThresholdSeconds)
            return;

        if (Loop)
        {
            SeekLocked(0.0f);
            return;
        }
        [player pause];
        Playing = false;
        Ended = true;
        Position = duration;
        Cv.notify_all();
    }

    // ── Pump thread ───────────────────────────────────────────────────────

    void PumpLoop()
    {
        std::unique_lock<std::mutex> lock(Mutex);
        while (Running)
        {
            @autoreleasepool
            {
                const bool owedPull = PausedPullsLeft > 0;
                const bool pendingSettle = !Playing && !SeekInFlight && !HasQueuedSeek && NeedsExactSettle;
                if (pendingSettle)
                {
                    const auto settleAt = LastPausedSeekInput + std::chrono::milliseconds(70);
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= settleAt)
                    {
                        const float settleTime = ExactSettleTime;
                        NeedsExactSettle = false;
                        DispatchSeekLocked(settleTime, /*fastScrub=*/false);
                        continue;
                    }
                    Cv.wait_until(lock, settleAt);
                    continue;
                }
                // A paused player, and a non-positive speed holding the current
                // frame, cost nothing: this wait is what makes that true.
                if (!owedPull && (!Playing || Speed <= 0.0f))
                {
                    Cv.wait(lock);
                    continue;
                }

                UpdateEndStateLocked();

                if (PullAndPublishLocked(lock))
                    Cv.notify_all();
                else if (owedPull)
                    --PausedPullsLeft;

                if (!Running)
                    break;

                const double interval = owedPull ? kPausedPullInterval : PullIntervalLocked();
                Cv.wait_for(lock, SecondsToDuration(interval), [this] { return !Running; });
            }
        }
    }

    // Load-time first frame, so a player that is never played still has something
    // to show. Runs on the caller's thread before the pump exists; the run-loop
    // slice is what gives AVFoundation a chance to produce the frame between tries.
    void PullFirstFrameBlocking()
    {
        std::unique_lock<std::mutex> lock(Mutex);
        for (int attempt = 0; attempt < kPausedPullAttempts; ++attempt)
        {
            if (PullAndPublishLocked(lock))
                return;
            lock.unlock();
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, kLoadPullRunLoopSlice, true);
            lock.lock();
        }
    }
};

VideoPlayer::VideoPlayer()
    : m_Impl(std::make_unique<Impl>())
{
}

VideoPlayer::~VideoPlayer() = default;

bool VideoPlayer::Load(const std::string& path)
{
    m_Impl->Unload();
    RegisterSupplementalCodecsOnce();

    @autoreleasepool
    {
        NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
        NSURL* url = [NSURL fileURLWithPath:nsPath];

        AVAsset* asset = [AVAsset assetWithURL:url];
        if (!asset)
        {
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
            auto fallback = std::make_unique<FfmpegVideoPlayer>();
            fallback->SetMuted(m_Impl->Muted);
            fallback->SetLoop(m_Impl->Loop);
            fallback->SetPlaybackSpeed(m_Impl->Speed);
            if (fallback->Load(path))
            {
                m_Impl->FfmpegFallback = std::move(fallback);
                m_Impl->loaded = true;
                return true;
            }
#endif
            return false;
        }

#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
        if (NeedsFfmpegColorFallback(asset))
        {
            auto fallback = std::make_unique<FfmpegVideoPlayer>();
            fallback->SetMuted(m_Impl->Muted);
            fallback->SetLoop(m_Impl->Loop);
            fallback->SetPlaybackSpeed(m_Impl->Speed);
            if (fallback->Load(path))
            {
                m_Impl->FfmpegFallback = std::move(fallback);
                for (AVAssetTrack* candidate in asset.tracks)
                {
                    if ([candidate.mediaType isEqualToString:AVMediaTypeAudio])
                    {
                        m_Impl->FfmpegHasAudio = true;
                        break;
                    }
                }
                if (m_Impl->FfmpegHasAudio)
                {
                    m_Impl->FfmpegAudioItem = [[AVPlayerItem alloc] initWithAsset:asset];
                    for (AVPlayerItemTrack* itemTrack in m_Impl->FfmpegAudioItem.tracks)
                    {
                        if ([itemTrack.assetTrack.mediaType isEqualToString:AVMediaTypeVideo])
                            itemTrack.enabled = NO;
                    }
                    m_Impl->FfmpegAudioPlayer = [[AVPlayer alloc] initWithPlayerItem:m_Impl->FfmpegAudioItem];
                    m_Impl->FfmpegAudioPlayer.muted = m_Impl->Muted;
                    if ([m_Impl->FfmpegAudioPlayer respondsToSelector:@selector(setAutomaticallyWaitsToMinimizeStalling:)])
                        m_Impl->FfmpegAudioPlayer.automaticallyWaitsToMinimizeStalling = NO;
                    [m_Impl->FfmpegAudioPlayer setRate:0.0f];
                }
                m_Impl->loaded = true;
                return true;
            }
        }
#endif

        // Synchronously get duration and video track dimensions.
        m_Impl->duration = static_cast<float>(CMTimeGetSeconds(asset.duration));
        if (m_Impl->duration <= 0.0f)
            m_Impl->duration = 0.0f;

        AVAssetTrack* track = nil;
        for (AVAssetTrack* candidate in asset.tracks)
        {
            if (!track && [candidate.mediaType isEqualToString:AVMediaTypeVideo])
                track = candidate;
            if ([candidate.mediaType isEqualToString:AVMediaTypeAudio])
                m_Impl->HasAudioTrack = true;
        }
        if (!track)
            return false;

        CGSize naturalSize = track.naturalSize;
        CGAffineTransform t = track.preferredTransform;
        // Account for rotation (portrait video has swapped dimensions after transform).
        CGSize displaySize = CGSizeApplyAffineTransform(naturalSize, t);
        m_Impl->Width = static_cast<int>(std::abs(displaySize.width));
        m_Impl->Height = static_cast<int>(std::abs(displaySize.height));
        if (m_Impl->Width <= 0 || m_Impl->Height <= 0)
        {
            m_Impl->Width  = static_cast<int>(naturalSize.width);
            m_Impl->Height = static_cast<int>(naturalSize.height);
        }

        // The pump's pull rate. A source that declares no frame rate is pulled at
        // a sane default; over-pulling only costs an availability check.
        const double frameRate = static_cast<double>(track.nominalFrameRate);
        m_Impl->frameInterval = frameRate > 0.0 ? 1.0 / frameRate : 1.0 / kDefaultFrameRate;

        // Set up AVPlayerItemVideoOutput to pull decoded BGRA frames.
        NSDictionary* pixelAttribs = @{
            (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
            (NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}
        };
        m_Impl->output = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:pixelAttribs];

        m_Impl->item = [[AVPlayerItem alloc] initWithAsset:asset];
        [m_Impl->item addOutput:m_Impl->output];

        m_Impl->player = [[AVPlayer alloc] initWithPlayerItem:m_Impl->item];
        m_Impl->player.muted = m_Impl->Muted;
        if ([m_Impl->player respondsToSelector:@selector(setAutomaticallyWaitsToMinimizeStalling:)])
            m_Impl->player.automaticallyWaitsToMinimizeStalling = NO;
        [m_Impl->player setRate:0.0f];  // start paused

        // Fault the frame buffers in before playback starts. First touch of a 4K
        // BGRA frame costs over a hundred milliseconds, and paying it on the pump
        // thread stalls publication for as long as it takes.
        const size_t frameBytes =
            static_cast<size_t>(m_Impl->Width) * m_Impl->Height * kBytesPerPixel;
        m_Impl->DecodeBuffer.assign(frameBytes, 0);
        m_Impl->ReadyBuffer.assign(frameBytes, 0);
        m_Impl->PresentBuffer.assign(frameBytes, 0);
        m_Impl->ScrubScratchBuffer.assign(frameBytes, 0);

        m_Impl->Position = 0.0f;
        [m_Impl->player seekToTime:kCMTimeZero toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
        m_Impl->PullFirstFrameBlocking();

        m_Impl->loaded = true;
        m_Impl->StartThread();
        return true;
    }
}

void VideoPlayer::Unload()
{
    m_Impl->Unload();
}

bool VideoPlayer::IsLoaded() const { return m_Impl->loaded; }

void VideoPlayer::Play()
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        m_Impl->FfmpegFallback->Play();
        if (m_Impl->FfmpegAudioPlayer)
        {
            const float cur = m_Impl->FfmpegFallback->GetCurrentTime();
            const CMTime target = CMTimeMakeWithSeconds(static_cast<Float64>(cur), 600);
            [m_Impl->FfmpegAudioPlayer seekToTime:target toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
            m_Impl->FfmpegAudioPlayer.muted = m_Impl->Muted;
            [m_Impl->FfmpegAudioPlayer setRate:m_Impl->Speed];
        }
        return;
    }
#endif
    if (!m_Impl->loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        const float cur = m_Impl->CurrentTimeLocked();
        const bool spent = m_Impl->Ended ||
            (m_Impl->duration > 0.0f && cur >= m_Impl->duration - kEndThresholdSeconds);
        if (spent)
            m_Impl->SeekLocked(0.0f);
        m_Impl->Ended = false;
        m_Impl->LastDispatchedSeekTime = -1.0f;
        [m_Impl->player setRate:m_Impl->Speed];
        m_Impl->Playing = true;
    }
    m_Impl->Cv.notify_all();
}

void VideoPlayer::Pause()
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        m_Impl->FfmpegFallback->Pause();
        if (m_Impl->FfmpegAudioPlayer)
            [m_Impl->FfmpegAudioPlayer pause];
        return;
    }
#endif
    if (!m_Impl->loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        [m_Impl->player pause];
        m_Impl->Playing = false;
    }
    m_Impl->Cv.notify_all();
}

void VideoPlayer::Stop()
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        m_Impl->FfmpegFallback->Stop();
        if (m_Impl->FfmpegAudioPlayer)
        {
            [m_Impl->FfmpegAudioPlayer pause];
            [m_Impl->FfmpegAudioPlayer seekToTime:kCMTimeZero toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
        }
        return;
    }
#endif
    if (!m_Impl->loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        [m_Impl->player pause];
        m_Impl->Playing = false;
        m_Impl->SeekLocked(0.0f);
        m_Impl->PausedPullsLeft = kPausedPullAttempts;
    }
    m_Impl->Cv.notify_all();
}

bool VideoPlayer::IsPlaying() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->IsPlaying();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Playing;
}

void VideoPlayer::SetMuted(bool muted)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        m_Impl->Muted = muted;
        m_Impl->FfmpegFallback->SetMuted(muted);
        if (m_Impl->FfmpegAudioPlayer)
            m_Impl->FfmpegAudioPlayer.muted = muted;
        return;
    }
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    m_Impl->Muted = muted;
    if (m_Impl->player)
        m_Impl->player.muted = muted;
}

bool VideoPlayer::IsMuted() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->IsMuted();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->player ? static_cast<bool>(m_Impl->player.muted) : m_Impl->Muted;
}

bool VideoPlayer::HasAudio() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegHasAudio || m_Impl->FfmpegFallback->HasAudio();
#endif
    return m_Impl->loaded && m_Impl->HasAudioTrack;
}

void VideoPlayer::SetLoop(bool loop)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) { m_Impl->Loop = loop; m_Impl->FfmpegFallback->SetLoop(loop); return; }
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    m_Impl->Loop = loop;
}

bool VideoPlayer::IsLooping() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->IsLooping();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Loop;
}

void VideoPlayer::SetPlaybackSpeed(float speed)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        m_Impl->Speed = speed;
        m_Impl->FfmpegFallback->SetPlaybackSpeed(speed);
        if (m_Impl->FfmpegAudioPlayer && m_Impl->FfmpegFallback->IsPlaying())
            [m_Impl->FfmpegAudioPlayer setRate:speed];
        return;
    }
#endif
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        // Callers sync this from an inspector field every tick; re-issuing the
        // rate on an unchanged value would restart AVPlayer's pacing each time.
        if (speed == m_Impl->Speed)
            return;
        m_Impl->Speed = speed;
        if (m_Impl->Playing && m_Impl->player)
            [m_Impl->player setRate:speed];
    }
    m_Impl->Cv.notify_all();
}

float VideoPlayer::GetPlaybackSpeed() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetPlaybackSpeed();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Speed;
}

float VideoPlayer::GetDuration() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetDuration();
#endif
    return m_Impl->duration;
}

float VideoPlayer::GetCurrentTime() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetCurrentTime();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->CurrentTimeLocked();
}

void VideoPlayer::Seek(float timeSeconds)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        m_Impl->FfmpegFallback->Seek(timeSeconds);
        if (m_Impl->FfmpegAudioPlayer && m_Impl->FfmpegFallback->IsPlaying())
        {
            const float dur = m_Impl->FfmpegFallback->GetDuration();
            const float clamped = dur > 0.0f ? std::clamp(timeSeconds, 0.0f, dur) : std::max(0.0f, timeSeconds);
            const CMTime target = CMTimeMakeWithSeconds(static_cast<Float64>(clamped), 600);
            [m_Impl->FfmpegAudioPlayer seekToTime:target toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
        }
        return;
    }
#endif
    if (!m_Impl->loaded)
        return;
    {
        std::lock_guard<std::mutex> guard(m_Impl->Mutex);
        m_Impl->SeekLocked(timeSeconds);
        // Scrubbing a paused player still has to show the frame it landed on.
        if (!m_Impl->Playing)
            m_Impl->PausedPullsLeft = kPausedPullAttempts;
    }
    m_Impl->Cv.notify_all();
}

int VideoPlayer::GetWidth() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetWidth();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Width;
}

int VideoPlayer::GetHeight() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetHeight();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->Height;
}

VideoPixelFormat VideoPlayer::GetFramePixelFormat() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetFramePixelFormat();
#endif
    return VideoPixelFormat::BGRA8;
}

bool VideoPlayer::PollNewFrame()
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback)
    {
        if (m_Impl->FfmpegAudioPlayer && !m_Impl->FfmpegFallback->IsPlaying() && [m_Impl->FfmpegAudioPlayer rate] != 0.0f)
            [m_Impl->FfmpegAudioPlayer pause];
        return m_Impl->FfmpegFallback->PollNewFrame();
    }
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->HasReadyFrame;
}

bool VideoPlayer::WaitForFrame(float timeoutSeconds)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->WaitForFrame(timeoutSeconds);
#endif
    if (!m_Impl->loaded)
        return false;
    std::unique_lock<std::mutex> lock(m_Impl->Mutex);
    // Offline extraction (thumbnails, first-frame previews) waits on a player that
    // was never played, where the pump is idle by design.
    if (!m_Impl->HasReadyFrame && !m_Impl->Playing)
    {
        m_Impl->PausedPullsLeft = kPausedPullAttempts;
        m_Impl->Cv.notify_all();
    }
    m_Impl->Cv.wait_for(lock, SecondsToDuration(static_cast<double>(timeoutSeconds)),
        [this] { return m_Impl->HasReadyFrame || !m_Impl->Running || m_Impl->Ended; });
    return m_Impl->HasReadyFrame;
}

const uint8_t* VideoPlayer::AcquireFramePointer(size_t* outSizeBytes)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->AcquireFramePointer(outSizeBytes);
#endif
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

void VideoPlayer::GetFramePixels(uint8_t* outPixels)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) { m_Impl->FfmpegFallback->GetFramePixels(outPixels); return; }
#endif
    if (!outPixels)
        return;
    m_Impl->AcquireIntoPresentBuffer();
    if (m_Impl->PresentBuffer.empty())
        return;
    std::memcpy(outPixels, m_Impl->PresentBuffer.data(), m_Impl->PresentBuffer.size());
}

void VideoPlayer::GetFrameRGBA(uint8_t* outPixels)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) { m_Impl->FfmpegFallback->GetFrameRGBA(outPixels); return; }
#endif
    if (!outPixels)
        return;
    m_Impl->AcquireIntoPresentBuffer();
    if (m_Impl->PresentBuffer.empty())
        return;
    const uint8_t* src = m_Impl->PresentBuffer.data();
    const size_t pixelCount = m_Impl->PresentBuffer.size() / kBytesPerPixel;
    for (size_t i = 0; i < pixelCount; ++i)
    {
        outPixels[i * 4 + 0] = src[i * 4 + 2];
        outPixels[i * 4 + 1] = src[i * 4 + 1];
        outPixels[i * 4 + 2] = src[i * 4 + 0];
        outPixels[i * 4 + 3] = src[i * 4 + 3];
    }
}

bool VideoPlayer::ExtractThumbnailFrameRGBA(const std::string& path, int maxLongEdge,
                                            std::vector<uint8_t>& outRgba,
                                            int& outWidth, int& outHeight)
{
    outRgba.clear();
    outWidth = 0;
    outHeight = 0;
    if (path.empty() || maxLongEdge <= 0)
        return false;

    RegisterSupplementalCodecsOnce();

    @autoreleasepool
    {
        NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
        if (!nsPath)
            return false;
        NSURL* url = [NSURL fileURLWithPath:nsPath];
        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
        if (!asset)
            return false;

        const double duration = CMTimeGetSeconds(asset.duration);
        if (!(duration > 0.0))
            return false;

        bool hasVideoTrack = false;
        for (AVAssetTrack* candidate in asset.tracks)
        {
            if ([candidate.mediaType isEqualToString:AVMediaTypeVideo])
            {
                hasVideoTrack = true;
                break;
            }
        }
        if (!hasVideoTrack)
            return false;

#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
        if (NeedsFfmpegColorFallback(asset))
            return ExtractThumbnailFrameRgbaFfmpeg(path, maxLongEdge, outRgba, outWidth, outHeight);
#endif

        AVAssetImageGenerator* generator = [AVAssetImageGenerator assetImageGeneratorWithAsset:asset];
        generator.appliesPreferredTrackTransform = YES;
        generator.maximumSize = CGSizeMake(maxLongEdge, maxLongEdge);
        generator.requestedTimeToleranceBefore = CMTimeMakeWithSeconds(kThumbnailSeekToleranceSeconds, 600);
        generator.requestedTimeToleranceAfter = CMTimeMakeWithSeconds(kThumbnailSeekToleranceSeconds, 600);

        constexpr float kSeekSteps[] = {0.10f, 0.20f, 0.30f, 0.50f, 0.02f};
        std::vector<uint8_t> bestRgba;
        int bestWidth = 0;
        int bestHeight = 0;
        float bestBrightness = -1.0f;

        auto probeAt = [&](double timeSeconds) -> bool {
            const CMTime target = CMTimeMakeWithSeconds(std::max(0.0, timeSeconds), 600);
            NSError* error = nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            CGImageRef cgImage = [generator copyCGImageAtTime:target actualTime:NULL error:&error];
#pragma clang diagnostic pop
            if (!cgImage)
                return false;

            std::vector<uint8_t> candidateRgba;
            int candidateWidth = 0;
            int candidateHeight = 0;
            const bool rendered = RenderCgImageToRgba(cgImage, candidateRgba, candidateWidth, candidateHeight);
            CGImageRelease(cgImage);
            if (!rendered)
                return false;

            const float brightness = AveragePixelBrightness(candidateRgba, candidateWidth, candidateHeight);
            if (brightness > bestBrightness)
            {
                bestBrightness = brightness;
                bestRgba = std::move(candidateRgba);
                bestWidth = candidateWidth;
                bestHeight = candidateHeight;
            }
            return brightness >= kMinThumbnailBrightness;
        };

        for (float pct : kSeekSteps)
        {
            if (probeAt(duration * static_cast<double>(pct)))
                break;
        }
        if (bestRgba.empty())
            (void)probeAt(0.0);

        if (bestRgba.empty())
        {
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
            return ExtractThumbnailFrameRgbaFfmpeg(path, maxLongEdge, outRgba, outWidth, outHeight);
#else
            return false;
#endif
        }
        outRgba = std::move(bestRgba);
        outWidth = bestWidth;
        outHeight = bestHeight;
        return true;
    }
}

bool VideoPlayer::ExtractAudioWaveformPeaks(const std::string& path, int maxBuckets,
                                            std::vector<float>& outPeaks,
                                            float& outDurationSeconds)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    return ExtractAudioWaveformPeaksFfmpeg(path, maxBuckets, outPeaks, outDurationSeconds);
#else
    (void)path;
    (void)maxBuckets;
    outPeaks.clear();
    outDurationSeconds = 0.0f;
    return false;
#endif
}

bool VideoPlayer::ExtractAudioMonoPcm(const std::string& path, int targetSampleRate,
                                      float maxDurationSeconds,
                                      std::vector<float>& outSamples,
                                      float& outDurationSeconds)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    return ExtractAudioMonoPcmFfmpeg(path, targetSampleRate, maxDurationSeconds, outSamples, outDurationSeconds);
#else
    (void)path;
    (void)targetSampleRate;
    (void)maxDurationSeconds;
    outSamples.clear();
    outDurationSeconds = 0.0f;
    return false;
#endif
}

bool VideoPlayer::ExtractEmbeddedSubtitles(const std::string& path,
                                           std::vector<VideoSubtitleTrack>& outTracks)
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    return ExtractEmbeddedSubtitlesFfmpeg(path, outTracks);
#else
    (void)path;
    outTracks.clear();
    return false;
#endif
}

uint64_t VideoPlayer::GetPublishedFrameCount() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetPublishedFrameCount();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->PublishedFrames;
}

uint64_t VideoPlayer::GetAcquiredFrameCount() const
{
#if defined(GE_HAVE_FFMPEG) && GE_HAVE_FFMPEG
    if (m_Impl->FfmpegFallback) return m_Impl->FfmpegFallback->GetAcquiredFrameCount();
#endif
    std::lock_guard<std::mutex> guard(m_Impl->Mutex);
    return m_Impl->AcquiredFrames;
}

} // namespace GameEngine::Video
