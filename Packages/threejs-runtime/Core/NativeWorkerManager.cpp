#include "NativeWorkerManager.h"

#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <random>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

struct WorkerThreadEnv
{
    NativeWorkerManager* Manager = nullptr;
    uint32_t WorkerId = 0;
    bool CloseRequested = false;
    uint32_t NextTimerId = 1;
    struct Timer
    {
        uint32_t Id = 0;
        double DueMs = 0.0;
        double IntervalMs = 0.0;
        bool Repeat = false;
        JSValue Callback = JS_UNDEFINED;
    };
    std::vector<Timer> Timers;
    std::chrono::steady_clock::time_point StartTime = std::chrono::steady_clock::now();
};

double WorkerNowMs(const WorkerThreadEnv& env)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - env.StartTime).count();
}

SerializedJsValue SerializeJsValueImpl(JSContext* ctx, JSValueConst value, int depth)
{
    SerializedJsValue out;
    if (depth > 32)
        return out;

    if (JS_IsUndefined(value))
    {
        out.ValueKind = SerializedJsValue::Kind::Undefined;
        return out;
    }
    if (JS_IsNull(value))
    {
        out.ValueKind = SerializedJsValue::Kind::Null;
        return out;
    }
    if (JS_IsBool(value))
    {
        out.ValueKind = SerializedJsValue::Kind::Bool;
        out.BoolVal = JS_ToBool(ctx, value) > 0;
        return out;
    }
    if (JS_IsNumber(value))
    {
        out.ValueKind = SerializedJsValue::Kind::Number;
        JS_ToFloat64(ctx, &out.NumVal, value);
        return out;
    }
    if (JS_IsStringCtx(ctx, value))
    {
        out.ValueKind = SerializedJsValue::Kind::String;
        if (const char* s = JS_ToCString(ctx, value))
        {
            out.StrVal = s;
            JS_FreeCString(ctx, s);
        }
        return out;
    }

    if (JS_IsObject(value))
    {
        size_t abLen = 0;
        if (uint8_t* abPtr = JS_GetArrayBuffer(ctx, &abLen, value))
        {
            out.ValueKind = SerializedJsValue::Kind::ArrayBuffer;
            out.Bytes.assign(abPtr, abPtr + abLen);
            return out;
        }

        // Check TypedArray via JS_GetTypedArrayTypeCtx + JS_GetTypedArrayBuffer
        const int typedKind = JS_GetTypedArrayTypeCtx(ctx, value);
        if (typedKind >= 0)
        {
            size_t byteOffset = 0;
            size_t byteLen = 0;
            size_t bytesPerEl = 0;
            JSValue backingBuf = JS_GetTypedArrayBuffer(ctx, value, &byteOffset, &byteLen, &bytesPerEl);
            if (!JS_IsException(backingBuf))
            {
                size_t backingSize = 0;
                uint8_t* raw = JS_GetArrayBuffer(ctx, &backingSize, backingBuf);
                if (raw && byteOffset + byteLen <= backingSize)
                {
                    out.ValueKind = SerializedJsValue::Kind::TypedArray;
                    out.Bytes.assign(raw + byteOffset, raw + byteOffset + byteLen);
                    switch (static_cast<JSTypedArrayEnum>(typedKind))
                    {
                    case JS_TYPED_ARRAY_FLOAT32: out.ArrayType = SerializedJsValue::TypedArrayType::Float32; break;
                    case JS_TYPED_ARRAY_FLOAT64: out.ArrayType = SerializedJsValue::TypedArrayType::Float64; break;
                    case JS_TYPED_ARRAY_INT32: out.ArrayType = SerializedJsValue::TypedArrayType::Int32; break;
                    case JS_TYPED_ARRAY_UINT32: out.ArrayType = SerializedJsValue::TypedArrayType::Uint32; break;
                    case JS_TYPED_ARRAY_INT16: out.ArrayType = SerializedJsValue::TypedArrayType::Int16; break;
                    case JS_TYPED_ARRAY_UINT16: out.ArrayType = SerializedJsValue::TypedArrayType::Uint16; break;
                    case JS_TYPED_ARRAY_INT8: out.ArrayType = SerializedJsValue::TypedArrayType::Int8; break;
                    case JS_TYPED_ARRAY_UINT8C: out.ArrayType = SerializedJsValue::TypedArrayType::Uint8Clamped; break;
                    default: out.ArrayType = SerializedJsValue::TypedArrayType::Uint8; break;
                    }
                    JS_FreeValue(ctx, backingBuf);
                    return out;
                }
                JS_FreeValue(ctx, backingBuf);
            }
            else
            {
                JSValue exc = JS_GetException(ctx);
                JS_FreeValue(ctx, exc);
            }
        }

        if (JS_IsArrayCtx(ctx, value))
        {
            out.ValueKind = SerializedJsValue::Kind::Array;
            JSValue lenVal = JS_GetPropertyStr(ctx, value, "length");
            uint32_t len = 0;
            JS_ToUint32(ctx, &len, lenVal);
            JS_FreeValue(ctx, lenVal);
            out.Elements.reserve(len);
            for (uint32_t i = 0; i < len; ++i)
            {
                JSValue item = JS_GetPropertyUint32(ctx, value, i);
                out.Elements.push_back(SerializeJsValueImpl(ctx, item, depth + 1));
                JS_FreeValue(ctx, item);
            }
            return out;
        }

        out.ValueKind = SerializedJsValue::Kind::Object;
        JSPropertyEnum* props = nullptr;
        uint32_t propCount = 0;
        if (JS_GetOwnPropertyNames(ctx, &props, &propCount, value, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0 && props)
        {
            out.Properties.reserve(propCount);
            for (uint32_t i = 0; i < propCount; ++i)
            {
                const char* key = JS_AtomToCString(ctx, props[i].atom);
                if (key)
                {
                    JSValue propVal = JS_GetProperty(ctx, value, props[i].atom);
                    if (!JS_IsFunction(ctx, propVal) && !JS_IsUndefined(propVal))
                        out.Properties.emplace_back(key, SerializeJsValueImpl(ctx, propVal, depth + 1));
                    JS_FreeValue(ctx, propVal);
                    JS_FreeCString(ctx, key);
                }
            }
            JS_FreePropertyEnum(ctx, props, propCount);
        }
        return out;
    }

    return out;
}

JSTypedArrayEnum MapToEngineTypedArrayEnum(SerializedJsValue::TypedArrayType type)
{
    switch (type)
    {
    case SerializedJsValue::TypedArrayType::Int8: return JS_TYPED_ARRAY_INT8;
    case SerializedJsValue::TypedArrayType::Uint8: return JS_TYPED_ARRAY_UINT8;
    case SerializedJsValue::TypedArrayType::Uint8Clamped: return JS_TYPED_ARRAY_UINT8C;
    case SerializedJsValue::TypedArrayType::Int16: return JS_TYPED_ARRAY_INT16;
    case SerializedJsValue::TypedArrayType::Uint16: return JS_TYPED_ARRAY_UINT16;
    case SerializedJsValue::TypedArrayType::Int32: return JS_TYPED_ARRAY_INT32;
    case SerializedJsValue::TypedArrayType::Uint32: return JS_TYPED_ARRAY_UINT32;
    case SerializedJsValue::TypedArrayType::Float32: return JS_TYPED_ARRAY_FLOAT32;
    case SerializedJsValue::TypedArrayType::Float64: return JS_TYPED_ARRAY_FLOAT64;
    }
    return JS_TYPED_ARRAY_UINT8;
}

} // namespace

SerializedJsValue SerializeJsValue(JSContext* ctx, JSValueConst value)
{
    return SerializeJsValueImpl(ctx, value, 0);
}

JSValue DeserializeJsValue(JSContext* ctx, const SerializedJsValue& value)
{
    switch (value.ValueKind)
    {
    case SerializedJsValue::Kind::Undefined:
        return JS_UNDEFINED;
    case SerializedJsValue::Kind::Null:
        return JS_NULL;
    case SerializedJsValue::Kind::Bool:
        return JS_NewBool(ctx, value.BoolVal ? 1 : 0);
    case SerializedJsValue::Kind::Number:
        return JS_NewFloat64(ctx, value.NumVal);
    case SerializedJsValue::Kind::String:
        return JS_NewStringLen(ctx, value.StrVal.data(), value.StrVal.size());
    case SerializedJsValue::Kind::ArrayBuffer:
    {
        static const uint8_t kDummy = 0;
        const uint8_t* ptr = value.Bytes.empty() ? &kDummy : value.Bytes.data();
        return JS_NewArrayBufferCopy(ctx, ptr, value.Bytes.size());
    }
    case SerializedJsValue::Kind::TypedArray:
    {
        static const uint8_t kDummy = 0;
        const uint8_t* ptr = value.Bytes.empty() ? &kDummy : value.Bytes.data();
        JSValue ab = JS_NewArrayBufferCopy(ctx, ptr, value.Bytes.size());
#ifdef GE_THREEJS_USE_JSC
        JSValue out = JS_NewTypedArray(ctx, 1, &ab, MapToEngineTypedArrayEnum(value.ArrayType));
#else
        JSValue args[3] = { ab, JS_NewInt32(ctx, 0), JS_UNDEFINED };
        JSValue out = JS_NewTypedArray(ctx, 3, args, MapToEngineTypedArrayEnum(value.ArrayType));
        JS_FreeValue(ctx, args[1]);
#endif
        JS_FreeValue(ctx, ab);
        return out;
    }
    case SerializedJsValue::Kind::Array:
    {
        JSValue arr = JS_NewArray(ctx);
        for (uint32_t i = 0; i < static_cast<uint32_t>(value.Elements.size()); ++i)
            JS_SetPropertyUint32(ctx, arr, i, DeserializeJsValue(ctx, value.Elements[i]));
        return arr;
    }
    case SerializedJsValue::Kind::Object:
    {
        JSValue obj = JS_NewObject(ctx);
        for (const auto& [k, v] : value.Properties)
            JS_SetPropertyStr(ctx, obj, k.c_str(), DeserializeJsValue(ctx, v));
        return obj;
    }
    }
    return JS_UNDEFINED;
}

NativeWorkerManager::~NativeWorkerManager()
{
    Shutdown();
}

void NativeWorkerManager::Initialize(const std::filesystem::path& baseDir, std::filesystem::path threeRoot,
                                     std::filesystem::path webLibraryRoot, std::filesystem::path projectRoot,
                                     FetchFn fetchFn)
{
    Shutdown();
    m_BaseDir = baseDir;
    m_ThreeRoot = std::move(threeRoot);
    m_WebLibraryRoot = std::move(webLibraryRoot);
    m_ProjectRoot = std::move(projectRoot);
    m_FetchFn = std::move(fetchFn);
}

void NativeWorkerManager::Shutdown()
{
    std::unordered_map<uint32_t, std::shared_ptr<WorkerSlot>> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_WorkersMutex);
        snapshot.swap(m_Workers);
    }
    for (auto& [id, slot] : snapshot)
    {
        slot->StopRequested.store(true, std::memory_order_release);
        slot->InCv.notify_all();
    }
    for (auto& [id, slot] : snapshot)
    {
        if (slot->Thread.joinable())
            slot->Thread.join();
    }
    {
        std::lock_guard<std::mutex> lock(m_OutboundMutex);
        m_Outbound.clear();
    }
}

uint32_t NativeWorkerManager::CreateWorker(std::string url, bool isModule, std::string& outError)
{
    if (url.empty())
    {
        outError = "Worker URL cannot be empty";
        return 0;
    }
    auto slot = std::make_shared<WorkerSlot>();
    slot->Url = std::move(url);
    slot->IsModule = isModule;
    {
        std::lock_guard<std::mutex> lock(m_WorkersMutex);
        slot->Id = m_NextWorkerId++;
        m_Workers.emplace(slot->Id, slot);
    }
    slot->Thread = std::thread([this, slot]() { RunWorkerThread(slot); });
    return slot->Id;
}

bool NativeWorkerManager::PostToWorker(uint32_t workerId, SerializedJsValue message)
{
    std::shared_ptr<WorkerSlot> slot;
    {
        std::lock_guard<std::mutex> lock(m_WorkersMutex);
        const auto it = m_Workers.find(workerId);
        if (it == m_Workers.end())
            return false;
        slot = it->second;
    }
    {
        std::lock_guard<std::mutex> inLock(slot->InMutex);
        slot->InQueue.push_back(std::move(message));
    }
    slot->InCv.notify_one();
    return true;
}

void NativeWorkerManager::TerminateWorker(uint32_t workerId)
{
    std::shared_ptr<WorkerSlot> slot;
    {
        std::lock_guard<std::mutex> lock(m_WorkersMutex);
        const auto it = m_Workers.find(workerId);
        if (it == m_Workers.end())
            return;
        slot = std::move(it->second);
        m_Workers.erase(it);
    }
    slot->StopRequested.store(true, std::memory_order_release);
    slot->InCv.notify_all();
    if (slot->Thread.joinable())
        slot->Thread.join();
}

void NativeWorkerManager::QueueOutbound(OutboundEvent ev)
{
    std::lock_guard<std::mutex> lock(m_OutboundMutex);
    m_Outbound.push_back(std::move(ev));
}

size_t NativeWorkerManager::ActiveWorkerCount() const
{
    std::lock_guard<std::mutex> lock(m_WorkersMutex);
    return m_Workers.size();
}

bool NativeWorkerManager::DrainOutboundMessages(JSContext* mainCtx, std::string& outError)
{
    std::vector<OutboundEvent> batch;
    {
        std::lock_guard<std::mutex> lock(m_OutboundMutex);
        if (m_Outbound.empty())
            return true;
        batch.swap(m_Outbound);
    }

    JSValue global = JS_GetGlobalObject(mainCtx);
    JSValue dispatchFn = JS_GetPropertyStr(mainCtx, global, "__luciaDispatchWorkerEvent");
    const bool hasDispatch = JS_IsFunction(mainCtx, dispatchFn);

    for (const OutboundEvent& ev : batch)
    {
        if (!hasDispatch)
            continue;
        JSValue argv[3];
        argv[0] = JS_NewUint32(mainCtx, ev.WorkerId);
        argv[1] = JS_NewBool(mainCtx, ev.IsError ? 1 : 0);
        argv[2] = ev.IsError ? JS_NewString(mainCtx, ev.ErrorMessage.c_str())
                             : DeserializeJsValue(mainCtx, ev.Payload);
        JSValue res = JS_Call(mainCtx, dispatchFn, global, 3, argv);
        JS_FreeValue(mainCtx, argv[0]);
        JS_FreeValue(mainCtx, argv[1]);
        JS_FreeValue(mainCtx, argv[2]);
        if (JS_IsException(res))
        {
            JS_FreeValue(mainCtx, res);
            JS_FreeValue(mainCtx, dispatchFn);
            JS_FreeValue(mainCtx, global);
            outError = "Unhandled exception inside Worker onmessage handler";
            return false;
        }
        JS_FreeValue(mainCtx, res);
    }

    JS_FreeValue(mainCtx, dispatchFn);
    JS_FreeValue(mainCtx, global);
    return true;
}

void NativeWorkerManager::RunWorkerThread(const std::shared_ptr<WorkerSlot>& slot)
{
    WorkerThreadEnv env;
    env.Manager = this;
    env.WorkerId = slot->Id;

    QuickJsRuntime rt;
    ModuleLoaderConfig cfg;
    cfg.ThreeRoot = m_ThreeRoot;
    cfg.WebLibraryRoot = m_WebLibraryRoot;
    cfg.ProjectRoot = m_ProjectRoot;

    std::string err;
    if (!rt.Initialize(cfg, err))
    {
        OutboundEvent ev;
        ev.WorkerId = slot->Id;
        ev.IsError = true;
        ev.ErrorMessage = "Worker runtime init failed: " + err;
        QueueOutbound(std::move(ev));
        return;
    }

    JSContext* ctx = rt.Context();
    JS_SetRuntimeOpaque(rt.Runtime(), &env);
    JSValue global = JS_GetGlobalObject(ctx);

    auto jsLog = [](JSContext* c, JSValueConst, int argc, JSValueConst* argv, int magic) -> JSValue {
        std::string line;
        for (int i = 0; i < argc; ++i)
        {
            if (i > 0)
                line += ' ';
            if (const char* s = JS_ToCString(c, argv[i]))
            {
                line += s;
                JS_FreeCString(c, s);
            }
        }
        if (magic == 2)
            Logger::Log::Error("[ThreeJS Worker] {}", line);
        else if (magic == 1)
            Logger::Log::Warning("[ThreeJS Worker] {}", line);
        else
            Logger::Log::Info("[ThreeJS Worker] {}", line);
        return JS_UNDEFINED;
    };

    JSValue console = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, console, "log", JS_NewCFunctionMagic(ctx, jsLog, "log", 0, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, console, "info", JS_NewCFunctionMagic(ctx, jsLog, "info", 0, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunctionMagic(ctx, jsLog, "warn", 0, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, console, "error", JS_NewCFunctionMagic(ctx, jsLog, "error", 0, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, global, "console", console);

    JSValue perf = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, perf, "now", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int, JSValueConst*) -> JSValue {
        const auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        return JS_NewFloat64(c, e ? WorkerNowMs(*e) : 0.0);
    }, "now", 0));
    JS_SetPropertyStr(ctx, global, "performance", perf);

    JS_SetPropertyStr(ctx, global, "postMessage", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        if (!e || !e->Manager || argc < 1)
            return JS_UNDEFINED;
        OutboundEvent outEv;
        outEv.WorkerId = e->WorkerId;
        outEv.Payload = SerializeJsValue(c, argv[0]);
        e->Manager->QueueOutbound(std::move(outEv));
        return JS_UNDEFINED;
    }, "postMessage", 1));

    JS_SetPropertyStr(ctx, global, "close", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int, JSValueConst*) -> JSValue {
        if (auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c))))
            e->CloseRequested = true;
        return JS_UNDEFINED;
    }, "close", 0));

    JS_SetPropertyStr(ctx, global, "__luciaWorkerReadFile", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        if (!e || !e->Manager || !e->Manager->m_FetchFn || argc < 1)
            return JS_NULL;
        const char* url = JS_ToCString(c, argv[0]);
        if (!url)
            return JS_NULL;
        std::string urlStr(url);
        JS_FreeCString(c, url);
        std::vector<uint8_t> bytes;
        std::string ferr;
        if (!e->Manager->m_FetchFn(urlStr, bytes, ferr))
            return JS_NULL;
        return JS_NewUint8ArrayCopy(c, bytes.data(), bytes.size());
    }, "__luciaWorkerReadFile", 1));

    JS_SetPropertyStr(ctx, global, "importScripts", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        if (!e || !e->Manager || !e->Manager->m_FetchFn)
            return JS_UNDEFINED;
        for (int i = 0; i < argc; ++i)
        {
            const char* url = JS_ToCString(c, argv[i]);
            if (!url)
                continue;
            std::string urlStr(url);
            JS_FreeCString(c, url);
            std::vector<uint8_t> bytes;
            std::string ferr;
            if (!e->Manager->m_FetchFn(urlStr, bytes, ferr))
                return JS_ThrowTypeError(c, "importScripts failed to load '%s'", urlStr.c_str());
            const std::string scriptSrc(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            JSValue res = JS_Eval(c, scriptSrc.c_str(), scriptSrc.size(), urlStr.c_str(), JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(res))
                return res;
            JS_FreeValue(c, res);
        }
        return JS_UNDEFINED;
    }, "importScripts", 1));

    JS_SetPropertyStr(ctx, global, "queueMicrotask", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        if (argc < 1 || !JS_IsFunction(c, argv[0]))
            return JS_UNDEFINED;
        JS_EnqueueJob(c, [](JSContext* jc, int jargc, JSValueConst* jargv) -> JSValue {
            return (jargc > 0 && JS_IsFunction(jc, jargv[0])) ? JS_Call(jc, jargv[0], JS_UNDEFINED, 0, nullptr) : JS_UNDEFINED;
        }, 1, argv);
        return JS_UNDEFINED;
    }, "queueMicrotask", 1));

    JS_SetPropertyStr(ctx, global, "setTimeout", JS_NewCFunctionMagic(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv, int magic) -> JSValue {
        auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        if (!e || argc < 1 || !JS_IsFunction(c, argv[0]))
            return JS_NewInt32(c, 0);
        double delayMs = 0.0;
        if (argc >= 2)
            JS_ToFloat64(c, &delayMs, argv[1]);
        delayMs = std::max(0.0, delayMs);
        const uint32_t id = e->NextTimerId++;
        e->Timers.push_back({id, WorkerNowMs(*e) + delayMs, delayMs, magic == 1, JS_DupValue(c, argv[0])});
        return JS_NewUint32(c, id);
    }, "setTimeout", 1, JS_CFUNC_generic_magic, 0));

    JS_SetPropertyStr(ctx, global, "setInterval", JS_NewCFunctionMagic(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv, int magic) -> JSValue {
        auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        if (!e || argc < 1 || !JS_IsFunction(c, argv[0]))
            return JS_NewInt32(c, 0);
        double delayMs = 0.0;
        if (argc >= 2)
            JS_ToFloat64(c, &delayMs, argv[1]);
        delayMs = std::max(1.0, delayMs);
        const uint32_t id = e->NextTimerId++;
        e->Timers.push_back({id, WorkerNowMs(*e) + delayMs, delayMs, magic == 1, JS_DupValue(c, argv[0])});
        return JS_NewUint32(c, id);
    }, "setInterval", 1, JS_CFUNC_generic_magic, 1));

    JS_SetPropertyStr(ctx, global, "clearTimeout", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        auto* e = static_cast<WorkerThreadEnv*>(JS_GetRuntimeOpaque(JS_GetRuntime(c)));
        if (!e || argc < 1)
            return JS_UNDEFINED;
        uint32_t id = 0;
        JS_ToUint32(c, &id, argv[0]);
        for (auto it = e->Timers.begin(); it != e->Timers.end(); ++it)
        {
            if (it->Id == id)
            {
                JS_FreeValue(c, it->Callback);
                e->Timers.erase(it);
                break;
            }
        }
        return JS_UNDEFINED;
    }, "clearTimeout", 1));

    JS_SetPropertyStr(ctx, global, "__luciaWorkerRandomBytes", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        int32_t count = 0;
        if (argc >= 1)
            JS_ToInt32(c, &count, argv[0]);
        const size_t n = static_cast<size_t>(std::clamp(count, 0, 65536));
        std::vector<uint8_t> bytes(n);
        std::random_device rd;
        for (size_t i = 0; i < n; ++i)
            bytes[i] = static_cast<uint8_t>(rd() & 0xffu);
        return JS_NewUint8ArrayCopy(c, bytes.data(), bytes.size());
    }, "__luciaWorkerRandomBytes", 1));

    JS_SetPropertyStr(ctx, global, "__luciaWorkerUtf8Encode", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        if (argc < 1)
            return JS_NewUint8ArrayCopy(c, nullptr, 0);
        size_t len = 0;
        const char* s = JS_ToCStringLen(c, &len, argv[0]);
        JSValue out = s ? JS_NewUint8ArrayCopy(c, reinterpret_cast<const uint8_t*>(s), len)
                        : JS_NewUint8ArrayCopy(c, nullptr, 0);
        if (s)
            JS_FreeCString(c, s);
        return out;
    }, "__luciaWorkerUtf8Encode", 1));

    JS_SetPropertyStr(ctx, global, "__luciaWorkerUtf8Decode", JS_NewCFunction(ctx, [](JSContext* c, JSValueConst, int argc, JSValueConst* argv) -> JSValue {
        if (argc < 1)
            return JS_NewString(c, "");
        size_t len = 0;
        if (const uint8_t* ptr = JS_GetUint8Array(c, &len, argv[0]))
            return JS_NewStringLen(c, reinterpret_cast<const char*>(ptr), len);
        return JS_NewString(c, "");
    }, "__luciaWorkerUtf8Decode", 1));

    JS_FreeValue(ctx, global);

    const char* workerGlobalsScript = R"JS(
(function(global) {
    const _listeners = new Map();
    global.self = global;
    global.window = global;
    global.clearInterval = global.clearTimeout;
    global.TextEncoder = class { encode(s='') { return __luciaWorkerUtf8Encode(String(s)); } };
    global.TextDecoder = class {
        decode(input) {
            if (!input) return '';
            if (input instanceof ArrayBuffer) return __luciaWorkerUtf8Decode(new Uint8Array(input));
            if (ArrayBuffer.isView(input)) return __luciaWorkerUtf8Decode(new Uint8Array(input.buffer, input.byteOffset, input.byteLength));
            return '';
        }
    };
    const _b64Chars = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
    global.atob = function(str) {
        const clean = String(str).replace(/[\s=]/g, '');
        let out = '';
        for (let i = 0; i < clean.length; ) {
            const c1 = _b64Chars.indexOf(clean[i++]);
            const c2 = i < clean.length ? _b64Chars.indexOf(clean[i++]) : -1;
            const c3 = i < clean.length ? _b64Chars.indexOf(clean[i++]) : -1;
            const c4 = i < clean.length ? _b64Chars.indexOf(clean[i++]) : -1;
            const n = (c1 << 18) | (Math.max(0, c2) << 12) | (Math.max(0, c3) << 6) | Math.max(0, c4);
            out += String.fromCharCode((n >> 16) & 255);
            if (c3 >= 0) out += String.fromCharCode((n >> 8) & 255);
            if (c4 >= 0) out += String.fromCharCode(n & 255);
        }
        return out;
    };
    global.ImageData = class {
        constructor(dataOrW, wOrH, hOpt) {
            if (typeof dataOrW === 'number') {
                this.width = Math.max(1, dataOrW | 0);
                this.height = Math.max(1, wOrH | 0);
                this.data = new Uint8ClampedArray(this.width * this.height * 4);
            } else {
                this.data = dataOrW;
                this.width = wOrH | 0;
                this.height = hOpt !== undefined ? (hOpt | 0) : Math.floor((dataOrW.length / 4) / Math.max(1, this.width));
            }
        }
    };
    global.OffscreenCanvas = class {
        constructor(w = 300, h = 150) { this.width = w | 0; this.height = h | 0; this.__luciaRgba = new Uint8Array(Math.max(1, this.width) * Math.max(1, this.height) * 4); }
        getContext(t) {
            if (t !== '2d') return null;
            const self = this;
            return {
                canvas: self,
                putImageData(imgData, dx = 0, dy = 0) {
                    if (!imgData || !imgData.data) return;
                    const need = self.width * self.height * 4;
                    if (self.__luciaRgba.length !== need) self.__luciaRgba = new Uint8Array(need);
                    for (let y = 0; y < (imgData.height | 0); ++y) {
                        const yy = (dy | 0) + y; if (yy < 0 || yy >= self.height) continue;
                        for (let x = 0; x < (imgData.width | 0); ++x) {
                            const xx = (dx | 0) + x; if (xx < 0 || xx >= self.width) continue;
                            const si = (y * imgData.width + x) * 4, di = (yy * self.width + xx) * 4;
                            self.__luciaRgba.set(imgData.data.subarray(si, si + 4), di);
                        }
                    }
                },
                drawImage(src, sx = 0, sy = 0, sw, sh, dx = 0, dy = 0, dw, dh) {
                    const px = src && (src.__luciaRgba || src.data); if (!px) return;
                    const sW = src.width | 0, sH = src.height | 0;
                    const dW = (dw ?? sw ?? sW) | 0, dH = (dh ?? sh ?? sH) | 0;
                    const need = self.width * self.height * 4;
                    if (self.__luciaRgba.length !== need) self.__luciaRgba = new Uint8Array(need);
                    for (let y = 0; y < dH; ++y) {
                        const yy = (dy | 0) + y; if (yy < 0 || yy >= self.height) continue;
                        const syi = Math.min(sH - 1, Math.floor((y * sH) / Math.max(1, dH)));
                        for (let x = 0; x < dW; ++x) {
                            const xx = (dx | 0) + x; if (xx < 0 || xx >= self.width) continue;
                            const sxi = Math.min(sW - 1, Math.floor((x * sW) / Math.max(1, dW)));
                            const si = (syi * sW + sxi) * 4, di = (yy * self.width + xx) * 4;
                            self.__luciaRgba.set(px.subarray(si, si + 4), di);
                        }
                    }
                },
                getImageData(x = 0, y = 0, rw, rh) {
                    const cw = Math.max(1, (rw ?? self.width) | 0), ch = Math.max(1, (rh ?? self.height) | 0);
                    const out = new Uint8ClampedArray(cw * ch * 4);
                    for (let py = 0; py < ch; ++py) {
                        const yy = (y | 0) + py; if (yy < 0 || yy >= self.height) continue;
                        for (let px = 0; px < cw; ++px) {
                            const xx = (x | 0) + px; if (xx < 0 || xx >= self.width) continue;
                            const si = (yy * self.width + xx) * 4, di = (py * cw + px) * 4;
                            out.set(self.__luciaRgba.subarray(si, si + 4), di);
                        }
                    }
                    return new global.ImageData(out, cw, ch);
                },
            };
        }
    };
    global.addEventListener = (type, fn) => {
        if (typeof fn !== 'function') return;
        let arr = _listeners.get(type);
        if (!arr) { arr = []; _listeners.set(type, arr); }
        if (!arr.includes(fn)) arr.push(fn);
    };
    global.removeEventListener = (type, fn) => {
        const arr = _listeners.get(type);
        if (!arr) return;
        const idx = arr.indexOf(fn);
        if (idx >= 0) arr.splice(idx, 1);
    };
    global.dispatchEvent = (ev) => {
        if (!ev || !ev.type) return true;
        const arr = _listeners.get(ev.type);
        if (arr) for (const fn of [...arr]) fn.call(global, ev);
        return true;
    };
    global.__luciaWorkerReceive = (data) => {
        const ev = { type: 'message', data };
        if (typeof global.onmessage === 'function') global.onmessage(ev);
        global.dispatchEvent(ev);
    };
    global.fetch = async (input) => {
        const url = typeof input === 'string' ? input : (input && input.url ? input.url : String(input));
        const bytes = __luciaWorkerReadFile(url);
        if (!bytes) {
            return { ok: false, status: 404, url, async arrayBuffer() { return new ArrayBuffer(0); }, async text() { return ''; } };
        }
        return {
            ok: true,
            status: 200,
            url,
            async arrayBuffer() { return bytes.slice().buffer; },
            async text() { return __luciaWorkerUtf8Decode(bytes); },
            async json() { return JSON.parse(__luciaWorkerUtf8Decode(bytes)); },
        };
    };
    global.crypto = {
        getRandomValues(arr) {
            if (arr && ArrayBuffer.isView(arr)) {
                const v = new Uint8Array(arr.buffer, arr.byteOffset, arr.byteLength);
                v.set(__luciaWorkerRandomBytes(v.byteLength));
            }
            return arr;
        }
    };
    global.navigator = { userAgent: 'LuciaEngine/Worker', hardwareConcurrency: 8 };
})(globalThis);
)JS";

    if (!rt.EvaluateScript(workerGlobalsScript, "<worker-shims>", err))
    {
        OutboundEvent ev;
        ev.WorkerId = slot->Id;
        ev.IsError = true;
        ev.ErrorMessage = "Worker shim install failed: " + err;
        QueueOutbound(std::move(ev));
        return;
    }

    std::vector<uint8_t> scriptBytes;
    if (!m_FetchFn || !m_FetchFn(slot->Url, scriptBytes, err))
    {
        OutboundEvent ev;
        ev.WorkerId = slot->Id;
        ev.IsError = true;
        ev.ErrorMessage = "Worker failed to load '" + slot->Url + "': " + err;
        QueueOutbound(std::move(ev));
        return;
    }

    const std::string scriptSource(scriptBytes.begin(), scriptBytes.end());
    bool scriptOk = false;
    if (slot->IsModule || scriptSource.find("export ") != std::string::npos ||
        scriptSource.find("\nimport ") != std::string::npos)
    {
        const std::filesystem::path tmpScript =
            std::filesystem::temp_directory_path() / ("lucia_worker_" + std::to_string(slot->Id) + ".mjs");
        {
            std::ofstream out(tmpScript, std::ios::binary | std::ios::trunc);
            out.write(scriptSource.data(), static_cast<std::streamsize>(scriptSource.size()));
        }
        scriptOk = rt.EvaluateModuleFile(tmpScript, err);
        std::error_code ec;
        std::filesystem::remove(tmpScript, ec);
    }
    else
    {
        scriptOk = rt.EvaluateScript(scriptSource, slot->Url.c_str(), err);
    }

    if (!scriptOk)
    {
        OutboundEvent ev;
        ev.WorkerId = slot->Id;
        ev.IsError = true;
        ev.ErrorMessage = "Worker script error in '" + slot->Url + "': " + err;
        QueueOutbound(std::move(ev));
        for (auto& t : env.Timers)
            JS_FreeValue(ctx, t.Callback);
        env.Timers.clear();
        return;
    }

    slot->Ready.store(true, std::memory_order_release);

    while (!slot->StopRequested.load(std::memory_order_acquire) && !env.CloseRequested)
    {
        std::vector<SerializedJsValue> inbound;
        {
            std::unique_lock<std::mutex> lock(slot->InMutex);
            if (slot->InQueue.empty() && !slot->StopRequested.load(std::memory_order_acquire))
            {
                slot->InCv.wait_for(lock, std::chrono::milliseconds(2), [&slot]() {
                    return !slot->InQueue.empty() || slot->StopRequested.load(std::memory_order_acquire);
                });
            }
            inbound.swap(slot->InQueue);
        }

        if (slot->StopRequested.load(std::memory_order_acquire) || env.CloseRequested)
            break;

        if (!inbound.empty())
        {
            JSValue g = JS_GetGlobalObject(ctx);
            JSValue recv = JS_GetPropertyStr(ctx, g, "__luciaWorkerReceive");
            for (const SerializedJsValue& msg : inbound)
            {
                JSValue arg = DeserializeJsValue(ctx, msg);
                JSValue res = JS_Call(ctx, recv, g, 1, &arg);
                JS_FreeValue(ctx, arg);
                if (JS_IsException(res))
                {
                    JS_FreeValue(ctx, res);
                    OutboundEvent ev;
                    ev.WorkerId = slot->Id;
                    ev.IsError = true;
                    ev.ErrorMessage = rt.ConsumeException();
                    QueueOutbound(std::move(ev));
                }
                else
                {
                    JS_FreeValue(ctx, res);
                }
            }
            JS_FreeValue(ctx, recv);
            JS_FreeValue(ctx, g);
        }

        // Fire due worker timers
        const double now = WorkerNowMs(env);
        std::vector<WorkerThreadEnv::Timer> due;
        std::vector<WorkerThreadEnv::Timer> pending;
        for (auto& t : env.Timers)
        {
            if (t.DueMs <= now)
                due.push_back(t);
            else
                pending.push_back(t);
        }
        env.Timers = std::move(pending);
        for (auto& t : due)
        {
            JSValue res = JS_Call(ctx, t.Callback, JS_UNDEFINED, 0, nullptr);
            if (JS_IsException(res))
            {
                JS_FreeValue(ctx, res);
                OutboundEvent ev;
                ev.WorkerId = slot->Id;
                ev.IsError = true;
                ev.ErrorMessage = rt.ConsumeException();
                QueueOutbound(std::move(ev));
            }
            else
            {
                JS_FreeValue(ctx, res);
            }
            if (t.Repeat && !env.CloseRequested)
            {
                t.DueMs = now + t.IntervalMs;
                env.Timers.push_back(t);
            }
            else
            {
                JS_FreeValue(ctx, t.Callback);
            }
        }

        std::string drainErr;
        if (!rt.DrainMicrotasks(drainErr) && !drainErr.empty())
        {
            OutboundEvent ev;
            ev.WorkerId = slot->Id;
            ev.IsError = true;
            ev.ErrorMessage = drainErr;
            QueueOutbound(std::move(ev));
        }
    }

    for (auto& t : env.Timers)
        JS_FreeValue(ctx, t.Callback);
    env.Timers.clear();
}

} // namespace GameEngine::ThreeJsRuntime
