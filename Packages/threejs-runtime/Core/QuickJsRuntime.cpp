#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#include <cstring>
#include <fstream>
#include <sstream>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

std::string StripQueryAndHash(std::string_view spec)
{
    const size_t q = spec.find_first_of("?#");
    return std::string(q == std::string_view::npos ? spec : spec.substr(0, q));
}

bool ReadUtf8File(const std::filesystem::path& path, std::string& outText, std::string& outError)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        outError = "Cannot open module file: " + path.string();
        return false;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    outText.resize(static_cast<size_t>(size > 0 ? size : 0));
    if (size > 0 && !file.read(outText.data(), size))
    {
        outError = "Failed to read module file: " + path.string();
        return false;
    }
    return true;
}

} // namespace

QuickJsRuntime::~QuickJsRuntime()
{
    Shutdown();
}

bool QuickJsRuntime::Initialize(const ModuleLoaderConfig& config, std::string& outError)
{
    Shutdown();
    m_Config = config;
    m_Runtime = JS_NewRuntime();
    if (!m_Runtime)
    {
        outError = "JS_NewRuntime failed.";
        return false;
    }
    JS_SetMaxStackSize(m_Runtime, 8u * 1024u * 1024u);
    JS_SetModuleLoaderFunc(m_Runtime, NormalizeModuleName, LoadModule, this);
    JS_SetHostPromiseRejectionTracker(m_Runtime, OnPromiseRejection, this);
    m_UnhandledRejection.clear();

    m_Context = JS_NewContext(m_Runtime);
    if (!m_Context)
    {
        outError = "JS_NewContext failed.";
        JS_FreeRuntime(m_Runtime);
        m_Runtime = nullptr;
        return false;
    }
    return true;
}

void QuickJsRuntime::Shutdown()
{
    if (m_Context)
    {
        JS_FreeContext(m_Context);
        m_Context = nullptr;
    }
    if (m_Runtime)
    {
        JS_FreeRuntime(m_Runtime);
        m_Runtime = nullptr;
    }
}

std::string QuickJsRuntime::ResolveSpecifier(std::string_view baseName, std::string_view moduleName) const
{
    std::string clean = StripQueryAndHash(moduleName);
    if (clean.rfind("file://", 0) == 0)
        clean = clean.substr(7);

    // Import map entries
    if (clean == "three" && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "build" / "three.module.js").lexically_normal().string();
    if (clean == "three/addons" && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "examples" / "jsm" / "Addons.js").lexically_normal().string();
    constexpr std::string_view kAddonsPrefix = "three/addons/";
    if (clean.rfind(kAddonsPrefix, 0) == 0 && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "examples" / "jsm" / clean.substr(kAddonsPrefix.size())).lexically_normal().string();
    constexpr std::string_view kJsmPrefix = "three/examples/jsm/";
    if (clean.rfind(kJsmPrefix, 0) == 0 && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "examples" / "jsm" / clean.substr(kJsmPrefix.size())).lexically_normal().string();
    if (clean == "@openengine/web" && !m_Config.WebLibraryRoot.empty())
        return (m_Config.WebLibraryRoot / "index.js").lexically_normal().string();
    constexpr std::string_view kWebPrefix = "@openengine/web/";
    if (clean.rfind(kWebPrefix, 0) == 0 && !m_Config.WebLibraryRoot.empty())
        return (m_Config.WebLibraryRoot / clean.substr(kWebPrefix.size())).lexically_normal().string();

    // Relative specifiers
    if ((clean.rfind("./", 0) == 0 || clean.rfind("../", 0) == 0) && !baseName.empty())
    {
        std::string baseClean = StripQueryAndHash(baseName);
        if (baseClean.rfind("file://", 0) == 0)
            baseClean = baseClean.substr(7);
        const std::filesystem::path baseDir = std::filesystem::path(baseClean).parent_path();
        return (baseDir / clean).lexically_normal().string();
    }

    return std::filesystem::path(clean).lexically_normal().string();
}

char* QuickJsRuntime::NormalizeModuleName(JSContext* ctx, const char* baseName, const char* moduleName, void* opaque)
{
    const auto* self = static_cast<const QuickJsRuntime*>(opaque);
    const std::string resolved =
        self->ResolveSpecifier(baseName ? std::string_view(baseName) : std::string_view{},
                               moduleName ? std::string_view(moduleName) : std::string_view{});
    char* copy = static_cast<char*>(js_malloc(ctx, resolved.size() + 1));
    if (!copy)
        return nullptr;
    std::memcpy(copy, resolved.data(), resolved.size());
    copy[resolved.size()] = '\0';
    return copy;
}

JSModuleDef* QuickJsRuntime::LoadModule(JSContext* ctx, const char* moduleName, void* /*opaque*/)
{
    if (!moduleName || !*moduleName)
    {
        JS_ThrowReferenceError(ctx, "Empty module specifier");
        return nullptr;
    }

    std::filesystem::path path(moduleName);
    if (!std::filesystem::exists(path) && path.extension().empty())
    {
        std::filesystem::path withJs = path;
        withJs += ".js";
        if (std::filesystem::exists(withJs))
            path = withJs;
    }

    std::string source;
    std::string readError;
    if (!ReadUtf8File(path, source, readError))
    {
        JS_ThrowReferenceError(ctx, "%s", readError.c_str());
        return nullptr;
    }

    JSValue compiled =
        JS_Eval(ctx, source.data(), source.size(), moduleName, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(compiled))
        return nullptr;

    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
    JSValue meta = JS_GetImportMeta(ctx, mod);
    if (!JS_IsException(meta))
    {
        const std::string url = "file://" + path.string();
        JS_DefinePropertyValueStr(ctx, meta, "url", JS_NewString(ctx, url.c_str()), JS_PROP_C_W_E);
        JS_FreeValue(ctx, meta);
    }
    JS_FreeValue(ctx, compiled);
    return mod;
}

std::string QuickJsRuntime::ConsumeException()
{
    if (!m_Context)
        return {};
    JSValue exc = JS_GetException(m_Context);
    std::string message;
    if (const char* str = JS_ToCString(m_Context, exc))
    {
        message = str;
        JS_FreeCString(m_Context, str);
    }
    JSValue stack = JS_GetPropertyStr(m_Context, exc, "stack");
    if (!JS_IsUndefined(stack) && !JS_IsException(stack))
    {
        if (const char* stackStr = JS_ToCString(m_Context, stack))
        {
            if (*stackStr)
            {
                message += '\n';
                message += stackStr;
            }
            JS_FreeCString(m_Context, stackStr);
        }
    }
    JS_FreeValue(m_Context, stack);
    JS_FreeValue(m_Context, exc);
    return message.empty() ? std::string("Unknown JS exception") : message;
}

void QuickJsRuntime::OnPromiseRejection(JSContext* ctx, JSValueConst /*promise*/, JSValueConst reason, bool isHandled,
                                        void* opaque)
{
    auto* self = static_cast<QuickJsRuntime*>(opaque);
    if (!self)
        return;
    if (isHandled)
    {
        self->m_UnhandledRejection.clear();
        return;
    }
    std::string msg = "Unhandled promise rejection";
    if (const char* str = JS_ToCString(ctx, reason))
    {
        msg = str;
        JS_FreeCString(ctx, str);
    }
    JSValue stack = JS_GetPropertyStr(ctx, reason, "stack");
    if (!JS_IsUndefined(stack) && !JS_IsException(stack))
    {
        if (const char* stackStr = JS_ToCString(ctx, stack))
        {
            if (*stackStr)
            {
                msg += '\n';
                msg += stackStr;
            }
            JS_FreeCString(ctx, stackStr);
        }
    }
    JS_FreeValue(ctx, stack);
    self->m_UnhandledRejection = msg;
    Logger::Log::Error("[ThreeJS] Unhandled Promise Rejection: {}", msg);
}

bool QuickJsRuntime::DrainMicrotasks(std::string& outError)
{
    if (!m_Runtime)
        return true;
    for (;;)
    {
        JSContext* jobCtx = nullptr;
        const int rc = JS_ExecutePendingJob(m_Runtime, &jobCtx);
        if (rc == 0)
        {
            if (!m_UnhandledRejection.empty())
            {
                outError = std::move(m_UnhandledRejection);
                m_UnhandledRejection.clear();
                return false;
            }
            return true;
        }
        if (rc < 0)
        {
            if (jobCtx)
            {
                JSValue exc = JS_GetException(jobCtx);
                const char* str = JS_ToCString(jobCtx, exc);
                outError = str ? std::string(str) : std::string("JS microtask exception");
                if (str)
                    JS_FreeCString(jobCtx, str);
                JS_FreeValue(jobCtx, exc);
            }
            else
            {
                outError = "JS microtask execution failed";
            }
            return false;
        }
    }
}

bool QuickJsRuntime::EvaluateModuleFile(const std::filesystem::path& entryPath, std::string& outError)
{
    if (!m_Context)
    {
        outError = "QuickJsRuntime not initialized.";
        return false;
    }

    const std::filesystem::path normalized = entryPath.lexically_normal();
    std::string source;
    if (!ReadUtf8File(normalized, source, outError))
        return false;

    const std::string filename = normalized.string();
    JSValue compiled =
        JS_Eval(m_Context, source.data(), source.size(), filename.c_str(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(compiled))
    {
        outError = ConsumeException();
        return false;
    }

    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
    JSValue meta = JS_GetImportMeta(m_Context, mod);
    if (!JS_IsException(meta))
    {
        const std::string url = "file://" + filename;
        JS_DefinePropertyValueStr(m_Context, meta, "url", JS_NewString(m_Context, url.c_str()), JS_PROP_C_W_E);
        JS_FreeValue(m_Context, meta);
    }

    if (JS_ResolveModule(m_Context, compiled) < 0)
    {
        JS_FreeValue(m_Context, compiled);
        outError = ConsumeException();
        return false;
    }

    JSValue result = JS_EvalFunction(m_Context, compiled);
    if (JS_IsException(result))
    {
        outError = ConsumeException();
        return false;
    }
    JS_FreeValue(m_Context, result);
    return DrainMicrotasks(outError);
}

bool QuickJsRuntime::EvaluateScript(std::string_view source, const char* filename, std::string& outError)
{
    if (!m_Context)
    {
        outError = "QuickJsRuntime not initialized.";
        return false;
    }
    JSValue result = JS_Eval(m_Context, source.data(), source.size(), filename ? filename : "<eval>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result))
    {
        outError = ConsumeException();
        return false;
    }
    JS_FreeValue(m_Context, result);
    return DrainMicrotasks(outError);
}

} // namespace GameEngine::ThreeJsRuntime
