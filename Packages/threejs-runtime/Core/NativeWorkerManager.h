#pragma once

#include "JsEngineApi.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

struct SerializedJsValue
{
    enum class Kind : uint8_t
    {
        Undefined = 0,
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
        ArrayBuffer,
        TypedArray,
    };

    enum class TypedArrayType : uint8_t
    {
        Int8 = 0,
        Uint8,
        Uint8Clamped,
        Int16,
        Uint16,
        Int32,
        Uint32,
        Float32,
        Float64,
    };

    Kind ValueKind = Kind::Undefined;
    bool BoolVal = false;
    double NumVal = 0.0;
    std::string StrVal;
    TypedArrayType ArrayType = TypedArrayType::Uint8;
    std::vector<uint8_t> Bytes;
    std::vector<SerializedJsValue> Elements;
    std::vector<std::pair<std::string, SerializedJsValue>> Properties;
};

SerializedJsValue SerializeJsValue(JSContext* ctx, JSValueConst value);
JSValue DeserializeJsValue(JSContext* ctx, const SerializedJsValue& value);

/// Manages background OS threads running isolated QuickJS / JavaScriptCore worker runtimes
/// for Web Worker API (`new Worker(url, options)` / `postMessage` / `onmessage`).
class NativeWorkerManager
{
public:
    using FetchFn = std::function<bool(std::string_view url, std::vector<uint8_t>& outBytes, std::string& outError)>;

    NativeWorkerManager() = default;
    ~NativeWorkerManager();

    NativeWorkerManager(const NativeWorkerManager&) = delete;
    NativeWorkerManager& operator=(const NativeWorkerManager&) = delete;

    void Initialize(const std::filesystem::path& baseDir, std::filesystem::path threeRoot,
                    std::filesystem::path webLibraryRoot, std::filesystem::path projectRoot, FetchFn fetchFn);
    void Shutdown();

    uint32_t CreateWorker(std::string url, bool isModule, std::string& outError);
    bool PostToWorker(uint32_t workerId, SerializedJsValue message);
    void TerminateWorker(uint32_t workerId);

    /// Delivers queued outbound worker -> main messages into the main JS context.
    bool DrainOutboundMessages(JSContext* mainCtx, std::string& outError);
    size_t ActiveWorkerCount() const;

private:
    struct WorkerSlot
    {
        uint32_t Id = 0;
        std::string Url;
        bool IsModule = false;
        std::atomic<bool> StopRequested{false};
        std::atomic<bool> Ready{false};
        std::mutex InMutex;
        std::condition_variable InCv;
        std::vector<SerializedJsValue> InQueue;
        std::thread Thread;
    };

    struct OutboundEvent
    {
        uint32_t WorkerId = 0;
        bool IsError = false;
        std::string ErrorMessage;
        SerializedJsValue Payload;
    };

    void RunWorkerThread(const std::shared_ptr<WorkerSlot>& slot);
    void QueueOutbound(OutboundEvent ev);

    std::filesystem::path m_BaseDir;
    std::filesystem::path m_ThreeRoot;
    std::filesystem::path m_WebLibraryRoot;
    std::filesystem::path m_ProjectRoot;
    FetchFn m_FetchFn;

    mutable std::mutex m_WorkersMutex;
    uint32_t m_NextWorkerId = 1;
    std::unordered_map<uint32_t, std::shared_ptr<WorkerSlot>> m_Workers;

    std::mutex m_OutboundMutex;
    std::vector<OutboundEvent> m_Outbound;
};

} // namespace GameEngine::ThreeJsRuntime
