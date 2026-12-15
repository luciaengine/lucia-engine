#pragma once

#include "Rendering/Materials/ShaderCompileTarget.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <optional>
#include <string_view>
#include <vector>

#include "Rendering/Materials/Shader/ShaderMeta.h"

namespace GameEngine { namespace Rendering {

enum class ShaderSourceKind : uint8_t;
class ShaderProgramIndex;

// Inputs for compiling a multi-stage shader \"program\" (typically from a .shader asset).
struct ShaderStageCompileSpec
{
    // Stage key: \"vs\",\"fs\",\"cs\",\"gs\",\"ms\".
    std::string stage;
    std::filesystem::path sourcePath;  // source file path (logical name even when inlineSource is set)
    std::string entryPoint = "main";   // meaningful for HLSL
    std::vector<std::string> defines;  // preprocessor defines
    // When non-empty, the stage compiles from this text directly and sourcePath is
    // used only as the logical name (diagnostics + #include search base) — the file is
    // NOT read. Generated material shaders pass their composed source here instead of
    // round-tripping through a shared on-disk file, which races when the same material is
    // built concurrently (a torn read feeds glslang truncated GLSL -> heap corruption).
    std::string inlineSource;
};

struct ShaderProgramCompileRequest
{
    std::string debugName;                 // diagnostics/log output only — never part of the cache key
    std::filesystem::path baseDirectory;   // base for resolving relative source paths
    // Read-only caches probed in order before cacheRoot (a packaged game's cooked cache). A program
    // found in one is served from it; nothing is ever written to them.
    std::vector<std::filesystem::path> readOnlyCacheRoots;
    std::filesystem::path cacheRoot;       // <workspace>/.Cache/Shaders: probed last, a miss compiles into it
    std::vector<std::filesystem::path> includeDirs;
    std::vector<ShaderStageCompileSpec> stages;
    ShaderCompileTarget Target = CurrentShaderCompileTarget();
    // A composed rigid StandardPBR mask may record its compiled defines in the
    // package when this engine surface is present in the actual include trace.
    std::filesystem::path stockMaskSurface;
    uint64_t stockMaskSurfaceHash = 0;
    // False skips the optimized GLSL compile and the optimizer's other passes: the reflection
    // input's -O0 SPIR-V feeds naga directly (the -O vs -O0 decision,
    // docs/development/web-cooked-program-fetch.mdx). The program key names the flag, so a key
    // never names two programs. Only the browser compiler honours it.
    bool OptimizeRenderCompile = true;
    // Optional program index for runtime/synthetic materials whose InputKey missed: when
    // non-null and its cooked entries name the composed cache key, a cookless runtime fetches
    // the cooked program before calling the deferred compiler.
    const ShaderProgramIndex* programIndex = nullptr;
};

struct ShaderProgramCompileResult
{
    std::filesystem::path outputDir;       // cache directory for this build: the root that served it
    std::filesystem::path shaderPkgPath;   // emitted .shaderpkg path
    ShaderMeta meta{};
    // stage -> cooked bytes in the ShaderSourceKind the compile was asked for
    // (see CompileProgramToCache).
    std::unordered_map<std::string, std::vector<uint8_t>> stageBytes;
    std::optional<std::string> cacheInfoJson; // optional JSON chunk

    // Resolved absolute (lexically normal) paths of every file this program
    // depends on beyond the top-level stage sources: the textual #include
    // closure the v6 key scanner walks (deduped, scan order), plus any
    // recorded-but-not-scannable dependencies (Slang module imports, macro-form
    // includes) from the compile's include record / a hit's cache-info.
    // Populated on cache hits, on fresh compiles, AND on compile failures that
    // got past key construction: a failed build still names every file it
    // RESOLVED, so editing one of them re-triggers the compile instead of
    // leaving the material stuck on its memoized failure.
    //
    // Scope: resolved files only. An #include operand found in no search dir is
    // recorded nowhere — the closure scan skips it, and the includer logs an
    // error and substitutes empty content without recording it — so creating
    // that missing file re-triggers nothing.
    std::vector<std::string> includeClosurePaths;

    // True when CompileProgramToCache failed only because the program is still being fetched
    // (CookedProgramFetch) or compiled in the background (DeferredShaderCompiler): ask again later.
    // Never set with a compiler available.
    bool pending = false;
};

/// What a runtime without a shader compiler does about a cooked program its caches lack.
enum class CookedProgramFetch : uint8_t
{
    /// The program is not served anywhere: the miss is an error.
    Unavailable,
    /// The program is being fetched into the cache: ask again later.
    Pending,
};

/// Asks for the cooked program `key` (its cache directory name) to be fetched to `destination`,
/// the `program.shaderpkg` path of that key under the writable cache root. Called from any
/// thread, once for each request that misses, so it deduplicates by key itself.
using CookedProgramFetcher = CookedProgramFetch (*)(std::string_view key, const std::filesystem::path& destination);

/// One stage of a program that a deferred compiler compiles.
struct DeferredStageCompile
{
    /// The stage key: "vs", "fs" or "cs".
    std::string Stage;
    /// The browser shader compiler's request for the stage: the source name, the stage, the sources of
    /// its #include closure by name, the include directories, the defines and the reflection target.
    std::string RequestJson;
};

/// A program that a runtime without a shader compiler hands to its deferred compiler on a cache miss.
struct DeferredProgramCompile
{
    /// The program key: the name of its cache folder.
    std::string Key;
    /// The `<root>/<key>/program.shaderpkg` path that FinishDeferredCompile saves the program at.
    std::filesystem::path ShaderPkgPath;
    std::string DebugName;
    std::vector<DeferredStageCompile> Stages;
};

/// What a deferred compiler does with a program.
enum class DeferredCompileStart : uint8_t
{
    /// The program compiles in the background: ask again after the generation moves.
    Pending,
    /// The program failed to compile before: the error names the cause.
    Failed,
};

/// Starts the background compile of `program`, or reports that the program failed before. Called from
/// any thread, once for each request that misses, so it deduplicates by key itself. Sets `outError`
/// when it returns Failed.
using DeferredShaderCompiler = DeferredCompileStart (*)(const DeferredProgramCompile& program, std::string& outError);

/// One stage that a deferred compiler finished: its stage key, its SPIR-V and its WGSL.
struct DeferredStageResult
{
    std::string Stage;
    std::vector<uint32_t> Words;
    std::string Wgsl;
};

class ShaderCompileService
{
public:
    // Resolve a shader program to its cached .shaderpkg, compiling it if the
    // cache misses and this runtime can compile. The cache key is derived from
    // compile inputs only (source bytes, defines, entry point, stage, and the
    // CONTENT of the #include closure) and carries nothing machine-specific, so
    // a cache cooked on one machine addresses identically wherever the content
    // tree lands. Returns false and sets outError on failure — including the
    // cook-only case, where a genuine miss names the key that was expected.
    //
    // `kind` is the form the consuming device ingests
    // (IDevice::PreferredShaderSource) and decides what `out.stageBytes`
    // carries. A cache hit serves the package's WGSL chunk for every stage that
    // has one; a stage without one, and every stage of a fresh compile (the
    // compiler emits SPIR-V and nothing else), stays SPIR-V — an un-cooked
    // program then fails at module creation with the backend's own "SPIR-V
    // ingestion is absent" error instead of silently losing its stages.
    static bool CompileProgramToCache(const ShaderProgramCompileRequest& req,
                                      ShaderSourceKind kind,
                                      ShaderProgramCompileResult& out,
                                      std::string* outError = nullptr);

    // The content key CompileProgramToCache names its cache folder with, computed from the same
    // inputs and by the same code, without a compile: the key format and target, and per stage its
    // stage, language, entry point, defines, source bytes and the content of its #include closure.
    // Reads the sources; compiles nothing. False with `outError` set when a source cannot be read.
    static bool ComputeProgramKey(const ShaderProgramCompileRequest& req, std::string& outKey,
                                  std::string* outError = nullptr);

    // Whether this process may compile shader source. False on builds without a
    // shader compiler (wasm), where every program must come from a pre-cooked
    // cache. Turning it off on a build that HAS one reproduces that runtime
    // exactly — the offline cook's own verification pass, and how the desktop
    // suite proves cooked variants stand alone. A shaderc-less build ignores
    // an attempt to turn it on: there is nothing to turn on.
    static bool IsCompilerAvailable();
    static void SetCompilerAvailable(bool available);

    // The fetcher a runtime without a compiler asks for a cooked program its caches lack (the web
    // library, which serves each program as its own file). Null, the default, makes such a miss
    // an error.
    static void SetCookedProgramFetcher(CookedProgramFetcher fetcher);
    // The fetcher or the deferred compiler calls this once a program it accepted has settled: the
    // program landed in the cache, or the server has none, or its compile failed. A program that was
    // pending is worth asking for again only after the generation moved.
    static void OnCookedProgramFetchSettled();
    // Asks the fetcher for the cooked program at `shaderPkgPath`, a `<root>/<key>/program.shaderpkg`
    // path that holds no file. True when the program is being fetched; false without a fetcher, or
    // when the fetcher has no such program.
    static bool RequestCookedProgram(const std::filesystem::path& shaderPkgPath);
    static uint64_t CookedProgramFetchGeneration();

    // The compiler a runtime without a shader compiler hands a cache miss to (the web library, which
    // compiles page shaders in a Worker). A program that a cook's program index names (either by
    // InputKey in MaterialBuildService or by composed program key in `programIndex`) is fetched
    // before a deferred compile is asked for; other misses go straight to the deferred compiler.
    // Null, the default, leaves every miss to the fetcher.
    static void SetDeferredCompiler(DeferredShaderCompiler compiler);
    // Reflects, validates and saves a program that the deferred compiler finished, at
    // `program.ShaderPkgPath`, where the next probe of its key finds it. The deferred compiler then
    // calls OnCookedProgramFetchSettled. False with `outError` set when reflection, validation or the
    // save failed.
    static bool FinishDeferredCompile(const DeferredProgramCompile& program, std::vector<DeferredStageResult> stages,
                                      std::string& outError);

    // Total number of successful compilations performed in this process. Used by
    // the Monitors panel to chart shader/pipeline build pressure.
    static uint64_t GetTotalCompilations();

    // True when the GE_SHADER_SLANG_LANE dev flag is set: .slang stage sources
    // compile via an external slangc (GE_SLANGC) instead of being rejected.
    // Spike-grade seam: dev-only, and the slangc version and flag set it is known to
    // behave with are recorded in SlangCompileLane.h.
    static bool IsSlangLaneEnabled();

    // Highest SPIR-V version the active rendering backend can consume. A backend-
    // agnostic capability: each backend maps its own support to a SPIR-V version
    // (Vulkan from its API version, Metal from its SPIRV-Cross input support) and
    // publishes it at device init. New requests capture this default in Target;
    // every stage uses that snapshot, raised to its compile floor (mesh needs 1.6).
    // Defaults to Spirv_1_5 until a device publishes its capability.
    static void SetMaxSupportedSpirv(SpirvTarget target);
    // The target feeds the program cache KEY, so anything that needs to compile at a
    // specific one (a test asserting a cooked cache addresses identically) has to be able
    // to set it and put back what it found — a device published its own value here and
    // every later compile in the process inherits it.
    static SpirvTarget MaxSupportedSpirv();

    // The compile target as the program cache key folds it in: the key format's version and the
    // SPIR-V target set above. Anything recorded against cache keys (a cook's program index)
    // records this beside them, since keys made under another target name other programs.
    static std::string_view CacheKeyTarget();

    // Serves the cooked program at `shaderPkgPath` the way a cache hit is served: the package's
    // stages in `kind`, its meta, and the dependencies its cache info records (only those a key
    // cannot cover, so none for a GLSL program) revalidated by content. It proves nothing about the
    // sources the program was composed from: a caller that found the program by other means than
    // the key (a cook's program index) must have checked those itself (ShaderProgramIndex::Load).
    // False when the package is missing, unreadable or stale.
    static bool ServeCachedProgram(const std::filesystem::path& shaderPkgPath, ShaderSourceKind kind,
                                   ShaderProgramCompileResult& out);
};

}} // namespace GameEngine::Rendering

