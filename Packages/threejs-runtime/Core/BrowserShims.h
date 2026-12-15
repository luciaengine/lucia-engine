#pragma once

#include <quickjs.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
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

    double NowMs() const;
    int32_t ViewportWidth() const { return m_Viewport.Width; }
    int32_t ViewportHeight() const { return m_Viewport.Height; }
    double DevicePixelRatio() const { return m_Viewport.DevicePixelRatio; }
    const std::vector<std::string>& RecordedLogs() const { return m_Logs; }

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

    std::filesystem::path ResolveLocalPath(std::string_view url) const;
    bool DecodeImageBytes(const uint8_t* bytes, size_t byteCount, DecodedImage& outImage) const;

    QuickJsRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    VirtualViewportConfig m_Viewport;
    std::filesystem::path m_BaseDir;
    std::chrono::steady_clock::time_point m_StartTime;

    uint32_t m_NextRafId = 1;
    uint32_t m_NextTimerId = 1;
    uint32_t m_NextBlobId = 1;
    std::vector<RafEntry> m_RafCallbacks;
    std::vector<TimerEntry> m_Timers;
    std::unordered_map<std::string, std::vector<uint8_t>> m_BlobUrls;
    std::vector<std::string> m_Logs;
};

} // namespace GameEngine::ThreeJsRuntime
