// Browser Worker-compile smoke for the wasm target (E1, docs/development/web-cooked-program-fetch.mdx).
// A page can make a shader that no cook has: the compile service reports the program pending,
// WorkerShaderCompiles compiles it in a module Worker from the compiler folder served beside the
// module, saves it, and the next probe serves it. The smoke drives that path in a real browser and
// reports the design's numbers: the cold round trip, the warm Cache Storage read, the main-thread
// task bound during the compile, the unchanged main-thread compile count, and the -O vs -O0
// decision's data (both WGSLs validated on a browser device, both compiled with the Worker warm).
// One JSON result in #result; the browser gate reads the console transcript.

#include "Engine/Rendering/Web/WorkerShaderCompiles.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/HotReloadIntegration.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"

#include <emscripten/emscripten.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{

using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Rendering;

namespace fs = std::filesystem;

// The design's main-thread rule: no task over 50 ms during a compile. The smoke timeout is
// generous so a slow machine reports a number instead of hanging the gate.
constexpr double kTaskBoundMs = 50.0;
constexpr double kSmokeTimeoutMs = 60000.0;

constexpr const char kFixtureSource[] =
    "#version 450\n"
    "#extension GL_GOOGLE_include_directive : require\n"
    "#include \"Color.glsl\"\n"
    "layout(location = 0) out vec4 outColor;\n"
    "layout(set = 0, binding = 0) uniform texture2D shadowDepth;\n"
    "layout(set = 0, binding = 1) uniform samplerShadow shadowCompare;\n"
    "void main() {\n"
    "    outColor = FixtureColor() * texture(sampler2DShadow(shadowDepth, shadowCompare), vec3(0.5));\n"
    "}\n";

bool WriteColor(std::string_view source)
{
    fs::create_directories("/Fixture");
    std::ofstream stream("/Fixture/Color.glsl");
    stream << source;
    stream.close();
    NotifyShaderSourcesChanged();
    return stream.good();
}

enum class Phase
{
    kColdRequest,
    kColdAwait,
    kWarmRequest,
    kWarmAwait,
    kBaselineRequest,
    kBaselineAwait,
    kUnoptimizedRequest,
    kUnoptimizedAwait,
    kValidate,
    kFinish,
};

struct SmokeState
{
    WorkerShaderCompiles Worker{"opengine-core-shader-compiler"};
    ShaderProgramCompileRequest Request{};
    ShaderProgramCompileRequest BaselineRequest{};
    ShaderProgramCompileRequest UnoptimizedRequest{};
    Phase Phase = Phase::kColdRequest;
    std::string Error;
    std::string WgslOptimized;
    std::string WgslUnoptimized;
    std::string ValidationOptimized;
    std::string ValidationUnoptimized;
    fs::path SavedProgram;
    ShaderProgramCompileResult Pending{};
    double StartMs = 0;
    double PhaseStartMs = 0;
    double MaxTaskMs = 0;
    double ColdMs = 0;
    double WarmMs = 0;
    double OptimizedMs = 0;
    double UnoptimizedMs = 0;
    long CacheKeys = -1;
    uint64_t CompilesAtStart = 0;
};

SmokeState g_State;

void Log(const char* message)
{
    EM_ASM({ console.log(UTF8ToString($0)); }, message);
}

void Fail(const std::string& message)
{
    g_State.Error = message;
    g_State.Phase = Phase::kFinish;
    std::fprintf(stderr, "WORKER SMOKE FAIL: %s\n", message.c_str());
}

bool CheckServed(const ShaderProgramCompileResult& served, std::string& error)
{
    if (served.stageBytes.empty() || served.stageBytes.at("fs").empty())
    {
        error = "the served program carries no WGSL";
        return false;
    }
    if (!served.meta.Stages.contains("fs"))
    {
        error = "the served program carries no reflection";
        return false;
    }
    if (served.meta.Sets.size() != 1 || served.meta.Sets.front().Set != 0)
    {
        error = "the shader package is missing its shadow descriptor set";
        return false;
    }
    const auto& bindings = served.meta.Sets.front().Bindings;
    const auto comparisonSampler = std::ranges::find(bindings, 1u, &DescriptorBindingMeta::Binding);
    if (comparisonSampler == bindings.end() || !comparisonSampler->Image || !comparisonSampler->Image->Depth)
    {
        error = "the standalone shadow sampler was not reflected as a comparison sampler";
        return false;
    }
    return true;
}

void KickValidation(const std::string& wgsl, const char* slot)
{
    EM_ASM({
        const wgsl = UTF8ToString($0);
        const slot = UTF8ToString($1);
        navigator.gpu.requestAdapter().then(adapter => adapter.requestDevice()).then(device => {
            const module = device.createShaderModule({code: wgsl});
            module.getCompilationInfo().then(info => {
                const errors = info.messages.filter(message => message.type === 'error');
                globalThis[slot] = errors.length ? errors.map(message => message.message).join('\n') : 'ok';
            }).catch(error => { globalThis[slot] = String(error); });
        }).catch(error => { globalThis[slot] = String(error); });
    }, wgsl.c_str(), slot);
}

void KickCacheKeys()
{
    EM_ASM({
        caches.open('opengine-shader-programs').then(cache => cache.keys()).then(keys => {
            globalThis.geCacheKeyCount = keys.length;
        }).catch(error => { globalThis.geCacheKeyCount = -1; });
    });
}

std::string ReadSlot(const char* slot)
{
    char* text = (char*)EM_ASM_PTR({ return stringToUTF8OnStack(globalThis[UTF8ToString($0)] ?? ""); }, slot);
    return text == nullptr ? std::string() : std::string(text);
}

long ReadCacheKeyCount()
{
    return EM_ASM_INT({ return globalThis.geCacheKeyCount === undefined ? -2 : globalThis.geCacheKeyCount; });
}

std::string JsonEscape(const std::string& text)
{
    std::string out;
    for (const char c : text)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out += c;
        }
    }
    return out;
}

void WriteResult()
{
    SmokeState& s = g_State;
    const bool compilesUnchanged = ShaderCompileService::GetTotalCompilations() == s.CompilesAtStart;
    const bool passed = s.Error.empty() && compilesUnchanged && s.MaxTaskMs <= kTaskBoundMs &&
                        s.ValidationOptimized == "ok" && !s.WgslOptimized.empty() &&
                        s.WgslUnoptimized != s.WgslOptimized && s.CacheKeys >= 1 && s.WarmMs < s.ColdMs;
    const std::string json = std::string("{") +
        "\"passed\": " + (passed ? "true" : "false") +
        ", \"coldMs\": " + std::to_string(s.ColdMs) +
        ", \"warmMs\": " + std::to_string(s.WarmMs) +
        ", \"optimizedMs\": " + std::to_string(s.OptimizedMs) +
        ", \"unoptimizedMs\": " + std::to_string(s.UnoptimizedMs) +
        ", \"maxTaskMs\": " + std::to_string(s.MaxTaskMs) +
        ", \"cacheKeys\": " + std::to_string(s.CacheKeys) +
        ", \"compilesUnchanged\": " + (compilesUnchanged ? "true" : "false") +
        ", \"validationOptimized\": \"" + JsonEscape(s.ValidationOptimized) + "\"" +
        ", \"validationUnoptimized\": \"" + JsonEscape(s.ValidationUnoptimized) + "\"" +
        ", \"error\": \"" + JsonEscape(s.Error) + "\"" +
        "}";
    EM_ASM({ document.querySelector('#result').textContent = UTF8ToString($0); }, json.c_str());
    Log(json.c_str());
    std::fprintf(stderr, "%s\n", json.c_str());
}

void Frame()
{
    SmokeState& s = g_State;
    const double frameStart = emscripten_get_now();

    switch (s.Phase)
    {
    case Phase::kColdRequest:
    {
        if (ShaderCompileService::IsCompilerAvailable())
        {
            Fail("the in-process browser compiler is available; the smoke needs the deferred path alone");
            break;
        }
        if (!WriteColor("vec4 FixtureColor() { return vec4(1, 0, 0, 1); }\n"))
        {
            Fail("could not write the shader fixture");
            break;
        }
        s.Request.debugName = "Worker smoke";
        s.Request.baseDirectory = "/Fixture";
        s.Request.cacheRoot = "/Cache";
        s.Request.stages.push_back({.stage = "fs", .sourcePath = "Color.frag", .inlineSource = kFixtureSource});
        s.Worker.Install();
        s.CompilesAtStart = ShaderCompileService::GetTotalCompilations();
        if (ShaderCompileService::CompileProgramToCache(s.Request, ShaderSourceKind::Wgsl, s.Pending, &s.Error) ||
            !s.Pending.pending)
        {
            Fail("the miss did not report pending: " + s.Error);
            break;
        }
        s.PhaseStartMs = emscripten_get_now();
        s.Phase = Phase::kColdAwait;
        Log("worker smoke: the miss reported pending; the Worker compiles");
        break;
    }
    case Phase::kColdAwait:
    {
        s.Worker.Advance();
        ShaderProgramCompileResult served{};
        std::string error;
        if (ShaderCompileService::CompileProgramToCache(s.Request, ShaderSourceKind::Wgsl, served, &error))
        {
            if (!CheckServed(served, error))
            {
                Fail(error);
                break;
            }
            s.ColdMs = emscripten_get_now() - s.PhaseStartMs;
            s.WgslOptimized = std::string(served.stageBytes.at("fs").begin(), served.stageBytes.at("fs").end());
            s.SavedProgram = served.shaderPkgPath;
            KickValidation(s.WgslOptimized, "geValidationOptimized");
            KickCacheKeys();
            s.Phase = Phase::kWarmRequest;
            Log(("worker smoke: cold compile served in " + std::to_string(s.ColdMs) + " ms").c_str());
        }
        else if (!s.Pending.pending)
        {
            Fail("the Worker's program did not serve: " + error);
        }
        break;
    }
    case Phase::kWarmRequest:
    {
        // Drop the saved program: the next probe must miss the shader cache and read the program
        // from Cache Storage instead — the second visit's path, without a Worker compile.
        std::error_code ec;
        fs::remove(s.SavedProgram, ec);
        if (ec)
        {
            Fail("could not remove the saved program: " + ec.message());
            break;
        }
        s.Pending = {};
        if (ShaderCompileService::CompileProgramToCache(s.Request, ShaderSourceKind::Wgsl, s.Pending, &s.Error) ||
            !s.Pending.pending)
        {
            Fail("the Cache Storage miss did not report pending: " + s.Error);
            break;
        }
        s.PhaseStartMs = emscripten_get_now();
        s.Phase = Phase::kWarmAwait;
        break;
    }
    case Phase::kWarmAwait:
    {
        s.Worker.Advance();
        ShaderProgramCompileResult served{};
        std::string error;
        if (ShaderCompileService::CompileProgramToCache(s.Request, ShaderSourceKind::Wgsl, served, &error))
        {
            s.WarmMs = emscripten_get_now() - s.PhaseStartMs;
            if (!CheckServed(served, error))
            {
                Fail(error);
                break;
            }
            s.SavedProgram = served.shaderPkgPath;
            s.Phase = Phase::kBaselineRequest;
            Log(("worker smoke: warm Cache Storage read served in " + std::to_string(s.WarmMs) + " ms").c_str());
        }
        else if (!s.Pending.pending)
        {
            Fail("the stored program did not serve: " + error);
        }
        break;
    }
    case Phase::kBaselineRequest:
    {
        // A fresh root compiles the same source with the Worker warm: the -O cost baseline.
        s.BaselineRequest = s.Request;
        s.BaselineRequest.cacheRoot = "/Cache3";
        s.BaselineRequest.debugName = "Worker smoke baseline";
        s.Pending = {};
        if (ShaderCompileService::CompileProgramToCache(s.BaselineRequest, ShaderSourceKind::Wgsl, s.Pending,
                                                        &s.Error) || !s.Pending.pending)
        {
            Fail("the baseline miss did not report pending: " + s.Error);
            break;
        }
        s.PhaseStartMs = emscripten_get_now();
        s.Phase = Phase::kBaselineAwait;
        break;
    }
    case Phase::kBaselineAwait:
    {
        s.Worker.Advance();
        ShaderProgramCompileResult served{};
        std::string error;
        if (ShaderCompileService::CompileProgramToCache(s.BaselineRequest, ShaderSourceKind::Wgsl, served, &error))
        {
            s.OptimizedMs = emscripten_get_now() - s.PhaseStartMs;
            if (!CheckServed(served, error))
            {
                Fail(error);
                break;
            }
            s.Phase = Phase::kUnoptimizedRequest;
            Log(("worker smoke: warm optimized compile served in " + std::to_string(s.OptimizedMs) + " ms").c_str());
        }
        else if (!s.Pending.pending)
        {
            Fail("the baseline program did not serve: " + error);
        }
        break;
    }
    case Phase::kUnoptimizedRequest:
    {
        // The same source through the -O0 path: the decision's second data point.
        s.UnoptimizedRequest = s.BaselineRequest;
        s.UnoptimizedRequest.cacheRoot = "/Cache2";
        s.UnoptimizedRequest.debugName = "Worker smoke unoptimized";
        s.UnoptimizedRequest.OptimizeRenderCompile = false;
        s.Pending = {};
        if (ShaderCompileService::CompileProgramToCache(s.UnoptimizedRequest, ShaderSourceKind::Wgsl, s.Pending,
                                                        &s.Error) || !s.Pending.pending)
        {
            Fail("the unoptimized miss did not report pending: " + s.Error);
            break;
        }
        s.PhaseStartMs = emscripten_get_now();
        s.Phase = Phase::kUnoptimizedAwait;
        break;
    }
    case Phase::kUnoptimizedAwait:
    {
        s.Worker.Advance();
        ShaderProgramCompileResult served{};
        std::string error;
        if (ShaderCompileService::CompileProgramToCache(s.UnoptimizedRequest, ShaderSourceKind::Wgsl, served, &error))
        {
            s.UnoptimizedMs = emscripten_get_now() - s.PhaseStartMs;
            if (!CheckServed(served, error))
            {
                Fail(error);
                break;
            }
            s.WgslUnoptimized = std::string(served.stageBytes.at("fs").begin(), served.stageBytes.at("fs").end());
            KickValidation(s.WgslUnoptimized, "geValidationUnoptimized");
            s.Phase = Phase::kValidate;
            Log(("worker smoke: warm unoptimized compile served in " + std::to_string(s.UnoptimizedMs) + " ms").c_str());
        }
        else if (!s.Pending.pending)
        {
            Fail("the unoptimized program did not serve: " + error);
        }
        break;
    }
    case Phase::kValidate:
    {
        s.ValidationOptimized = ReadSlot("geValidationOptimized");
        s.ValidationUnoptimized = ReadSlot("geValidationUnoptimized");
        s.CacheKeys = ReadCacheKeyCount();
        if (!s.ValidationOptimized.empty() && !s.ValidationUnoptimized.empty() && s.CacheKeys != -2)
            s.Phase = Phase::kFinish;
        break;
    }
    case Phase::kFinish:
        break;
    }

    const double taskMs = emscripten_get_now() - frameStart;
    s.MaxTaskMs = std::max(s.MaxTaskMs, taskMs);
    if (s.Phase == Phase::kFinish)
    {
        WriteResult();
        emscripten_cancel_main_loop();
        return;
    }
    if (emscripten_get_now() - s.StartMs > kSmokeTimeoutMs)
        Fail("the smoke timed out");
}

} // namespace

int main()
{
    g_State.StartMs = emscripten_get_now();
    // rAF drive: the Worker answers on the event loop, so the smoke must yield between polls —
    // the same seam the page's Advance-per-frame uses.
    emscripten_set_main_loop(&Frame, 0, /*simulate_infinite_loop*/ 0);
    return g_State.Error.empty() ? 0 : 1;
}