#pragma once

#include "JsEngineApi.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace GameEngine::ThreeJsRuntime
{

struct ModuleLoaderConfig
{
    std::filesystem::path ThreeRoot;
    std::filesystem::path WebLibraryRoot;
    std::filesystem::path ProjectRoot;
};

/// Owns a QuickJS-NG JSRuntime and JSContext with ES module loading (import map + relative paths)
/// and deterministic microtask job draining.
class QuickJsRuntime
{
public:
    QuickJsRuntime() = default;
    ~QuickJsRuntime();

    QuickJsRuntime(const QuickJsRuntime&) = delete;
    QuickJsRuntime& operator=(const QuickJsRuntime&) = delete;

    bool Initialize(const ModuleLoaderConfig& config, std::string& outError);
    void Shutdown();

    bool IsInitialized() const { return m_Context != nullptr; }
    JSRuntime* Runtime() const { return m_Runtime; }
    JSContext* Context() const { return m_Context; }
    const ModuleLoaderConfig& Config() const { return m_Config; }

    /// Evaluates an ES module file at `entryPath` (or an HTML document via `EvaluateHtmlFile`) and drains microtasks.
    bool EvaluateModuleFile(const std::filesystem::path& entryPath, std::string& outError);

    /// Parses an HTML document, populates DOM body/metadata, evaluates scripts in order, and drains microtasks.
    bool EvaluateHtmlFile(const std::filesystem::path& htmlPath, std::string& outError);

    /// Evaluates a classic JS script string (for internal shim installation / tests).
    bool EvaluateScript(std::string_view source, const char* filename, std::string& outError);

    /// Drains all pending QuickJS jobs (Promise callbacks, queueMicrotask).
    bool DrainMicrotasks(std::string& outError);

    /// Extracts and clears the current QuickJS exception on m_Context.
    std::string ConsumeException();

private:
#ifdef GE_THREEJS_USE_JSC
    static JSValue JsRequireModule(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    JSValue LoadOrGetModuleJsc(std::string_view baseSpec, std::string_view rawSpec);
#else
    static void OnPromiseRejection(JSContext* ctx, JSValueConst promise, JSValueConst reason, bool isHandled,
                                   void* opaque);
    static char* NormalizeModuleName(JSContext* ctx, const char* baseName, const char* moduleName, void* opaque);
    static JSModuleDef* LoadModule(JSContext* ctx, const char* moduleName, void* opaque);
#endif
    std::string ResolveSpecifier(std::string_view baseName, std::string_view moduleName) const;

    ModuleLoaderConfig m_Config;
    JSRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    std::string m_UnhandledRejection;
    std::filesystem::path m_ImportMapBaseDir;
    std::unordered_map<std::string, std::string> m_ImportMap;
};

} // namespace GameEngine::ThreeJsRuntime
