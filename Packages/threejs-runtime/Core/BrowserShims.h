#pragma once

#include "NativeWorkerManager.h"
#include "WebAudioEngine.h"

#include "JsEngineApi.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

class QuickJsRuntime;

struct VirtualViewportConfig
{
    int32_t Width = 1280;
    int32_t Height = 720;
    double DevicePixelRatio = 1.0;
    bool EnableHardwareAudio = false;
};

/// Minimal browser/DOM/Web API shims installed into QuickJS-NG so upstream Three.js + @openengine/web
/// execute unmodified without a browser or WebView.
class BrowserShims
{
public:
    BrowserShims() = default;
    ~BrowserShims();

    BrowserShims(const BrowserShims&) = delete;
    BrowserShims& operator=(const BrowserShims&) = delete;

    bool Install(QuickJsRuntime& runtime, const VirtualViewportConfig& viewport, const std::filesystem::path& baseDir,
                 std::string& outError);
    void Shutdown();

    void ResizeViewport(int32_t width, int32_t height, double devicePixelRatio);
    bool StepFrame(QuickJsRuntime& runtime, std::string& outError);

    void SetClockPaused(bool paused);
    bool IsClockPaused() const { return m_ClockPaused; }
    bool HasPendingRaf() const { return !m_RafCallbacks.empty(); }
    double NowMs() const;
    int32_t ViewportWidth() const { return m_Viewport.Width; }
    int32_t ViewportHeight() const { return m_Viewport.Height; }
    double DevicePixelRatio() const { return m_Viewport.DevicePixelRatio; }
    const std::vector<std::string>& RecordedLogs() const { return m_Logs; }
    WebAudioEngine& AudioEngine() { return m_AudioEngine; }
    const WebAudioEngine& AudioEngine() const { return m_AudioEngine; }
    NativeWorkerManager& WorkerManager() { return m_WorkerManager; }
    const NativeWorkerManager& WorkerManager() const { return m_WorkerManager; }

    bool ReadOrFetchBytes(std::string_view url, std::vector<uint8_t>& outBytes, int& outStatus,
                          std::unordered_map<std::string, std::string>& outHeaders, std::string& outError) const;

    struct TouchPoint
    {
        int32_t Identifier = 0;
        float ClientX = 0.0f;
        float ClientY = 0.0f;
        float Force = 1.0f;
        float RadiusX = 1.0f;
        float RadiusY = 1.0f;
    };

    bool IsPointerLockRequested() const { return m_PointerLockRequested; }
    bool IsPointerLockActive() const { return m_PointerLockActive; }
    void SetPointerLockActive(bool active, bool error = false);
    void UpdateGamepad(int index, bool connected, const std::array<float, 4>& axes,
                       const std::array<float, 17>& buttonValues);
    void SetMaxTouchPoints(int maxTouchPoints);
    bool DispatchTouchEvent(std::string_view type, const std::vector<TouchPoint>& changedTouches, bool shiftKey = false,
                            bool ctrlKey = false, bool altKey = false, bool metaKey = false);

private:
    struct RafEntry
    {
        uint32_t Id = 0;
        JSValue Callback = JS_UNDEFINED;
    };
    struct TimerEntry
    {
        uint32_t Id = 0;
        double DueMs = 0.0;
        double IntervalMs = 0.0;
        bool Repeat = false;
        JSValue Callback = JS_UNDEFINED;
    };
    struct DecodedImage
    {
        int Width = 0;
        int Height = 0;
        std::vector<uint8_t> Rgba;
    };

    static BrowserShims* FromContext(JSContext* ctx);
    static JSValue JsLog(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv, int magic);
    static JSValue JsNowMs(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsQueueMicrotask(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsMicrotaskJob(JSContext* ctx, int argc, JSValueConst* argv);
    static JSValue JsRequestAnimationFrame(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCancelAnimationFrame(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSetTimeout(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv, int magic);
    static JSValue JsClearTimeout(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsUtf8Encode(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsUtf8Decode(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsReadLocalFile(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsDecodeImage(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCreateObjectUrl(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsRevokeObjectUrl(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsRandomBytes(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    // Web Audio bindings -> m_AudioEngine
    static JSValue JsAudioState(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioResume(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioSuspend(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioClose(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioCurrentTime(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioCreateBuffer(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioSetBufferChannel(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioCreateNode(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioConnect(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioConnectParam(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioDisconnect(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioSetParam(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioScheduleParam(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioCancelParam(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioSetNodeOption(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioStartSource(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioStopSource(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsAudioPushWorkletSamples(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    // Pointer lock & input bindings
    static JSValue JsSetPointerLockRequested(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    // Fetch & Web Worker bindings
    static JSValue JsFetchRaw(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsWorkerCreate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsWorkerPostMessage(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsWorkerTerminate(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    std::filesystem::path ResolveLocalPath(std::string_view url) const;
    bool DecodeImageBytes(const uint8_t* bytes, size_t byteCount, DecodedImage& outImage) const;

    QuickJsRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    VirtualViewportConfig m_Viewport;
    std::filesystem::path m_BaseDir;
    std::chrono::steady_clock::time_point m_LastWallTime;
    double m_VirtualNowMs = 16.0;
    bool m_ClockPaused = false;
    bool m_PointerLockRequested = false;
    bool m_PointerLockActive = false;
    int m_MaxTouchPoints = 0;

    uint32_t m_NextRafId = 1;
    uint32_t m_NextTimerId = 1;
    uint32_t m_NextBlobId = 1;
    std::vector<RafEntry> m_RafCallbacks;
    std::vector<TimerEntry> m_Timers;
    mutable std::mutex m_BlobMutex;
    std::unordered_map<std::string, std::vector<uint8_t>> m_BlobUrls;
    std::vector<std::string> m_Logs;
    WebAudioEngine m_AudioEngine;
    NativeWorkerManager m_WorkerManager;
};

} // namespace GameEngine::ThreeJsRuntime
