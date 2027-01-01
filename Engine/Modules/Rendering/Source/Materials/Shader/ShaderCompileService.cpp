#include "Rendering/Materials/Shader/ShaderCompileService.h"

#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Common/Utils.h"
#include "Types/FlatMap.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "Rendering/Materials/Shader/ShaderMetaValidation.h"
#include "Rendering/Materials/Shader/ShaderReflection.h"
#include "../../ShaderCache/ShaderCacheArchivePrivate.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/ShaderCache/ShaderProgramIndex.h"
#include "ShaderIncludeClosure.h"
#include "ShaderSourceCache.h"
#include "StockShaderSources.h"
#include "../SlangCompileLane.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <ranges>
#include <sstream>
#include <string_view>
#include <unordered_map>

#if defined(RENDERING_HAS_SHADERC) && RENDERING_HAS_SHADERC
#include <shaderc/shaderc.hpp>
#endif

#include <nlohmann/json.hpp>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#include <cstdlib>
#endif

#if defined(__EMSCRIPTEN__)
EM_JS_DEPS(WebShaderCompiler, "$UTF8ToString,$stringToNewUTF8");
EM_JS(int, BrowserShaderCompilerAvailable, (), {
    return typeof installGeEditorShaderCompiler === 'function';
});
EM_JS(char*, BrowserPrepareShaderCompiler,
      (const uint8_t* glslc, size_t glslcSize, const uint8_t* optimizer, size_t optimizerSize,
       const uint8_t* naga, size_t nagaSize), {
    try {
        installGeEditorShaderCompiler(Module);
        Module.prepareShaderCompiler(HEAPU8.slice(glslc, glslc + glslcSize),
            HEAPU8.slice(optimizer, optimizer + optimizerSize), HEAPU8.subarray(naga, naga + nagaSize));
        return 0;
    } catch (error) {
        return stringToNewUTF8(String(error));
    }
});
EM_JS(char*, BrowserCompileShaderStage, (const char* request), {
    try {
        const result = Module.compileShaderStage(JSON.parse(UTF8ToString(request)));
        return stringToNewUTF8(JSON.stringify(result));
    } catch (error) {
        return stringToNewUTF8(JSON.stringify({error: String(error)}));
    }
});
#endif

namespace GameEngine { namespace Rendering {

namespace {
static std::atomic<uint64_t> g_TotalCompilations{0};
// Whether this process may compile shader source. A shaderc-less build can
// never turn it on; a build that has shaderc may turn it OFF to run exactly as
// a cook-only runtime does (see SetCompilerAvailable).
static std::atomic<bool> g_CompilerAvailable{
#if defined(__EMSCRIPTEN__) || (defined(RENDERING_HAS_SHADERC) && RENDERING_HAS_SHADERC) || (defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG)
    true
#else
    false
#endif
};
std::atomic<CookedProgramFetcher> g_CookedProgramFetcher{nullptr};
std::atomic<DeferredShaderCompiler> g_DeferredCompiler{nullptr};
std::atomic<uint64_t> g_CookedProgramFetchGeneration{0};
} // namespace

void ShaderCompileService::SetCookedProgramFetcher(CookedProgramFetcher fetcher)
{
    g_CookedProgramFetcher.store(fetcher, std::memory_order_release);
}

void ShaderCompileService::SetDeferredCompiler(DeferredShaderCompiler compiler)
{
    g_DeferredCompiler.store(compiler, std::memory_order_release);
}

void ShaderCompileService::OnCookedProgramFetchSettled()
{
    g_CookedProgramFetchGeneration.fetch_add(1, std::memory_order_acq_rel);
}

uint64_t ShaderCompileService::CookedProgramFetchGeneration()
{
    return g_CookedProgramFetchGeneration.load(std::memory_order_acquire);
}

bool ShaderCompileService::RequestCookedProgram(const std::filesystem::path& shaderPkgPath)
{
    const CookedProgramFetcher fetcher = g_CookedProgramFetcher.load(std::memory_order_acquire);
    return fetcher
           && fetcher(shaderPkgPath.parent_path().filename().string(), shaderPkgPath) == CookedProgramFetch::Pending;
}

bool ShaderCompileService::IsCompilerAvailable()
{
#if defined(__EMSCRIPTEN__)
    return g_CompilerAvailable.load(std::memory_order_relaxed) && BrowserShaderCompilerAvailable();
#else
    return g_CompilerAvailable.load(std::memory_order_relaxed);
#endif
}

void ShaderCompileService::SetCompilerAvailable(bool available)
{
#if defined(__EMSCRIPTEN__) || (defined(RENDERING_HAS_SHADERC) && RENDERING_HAS_SHADERC) || (defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG)
    g_CompilerAvailable.store(available, std::memory_order_relaxed);
#else
    (void)available;
#endif
}

uint64_t ShaderCompileService::GetTotalCompilations()
{
    return g_TotalCompilations.load(std::memory_order_relaxed);
}

bool ShaderCompileService::IsSlangLaneEnabled()
{
    return SlangLane::Enabled();
}


std::string_view ShaderCompileService::CacheKeyTarget()
{
    // The version stands for everything the engine itself writes into a package that the key's
    // inputs cannot see (the key format, the embedded compiler, the reflection walker's output), so
    // it is bumped whenever any of those changes, and the entries an older engine wrote are
    // orphaned rather than migrated: never addressed again.
    // v9: reflection preserves standalone comparison samplers for WebGPU layouts.
    return MaxSupportedSpirv() == SpirvTarget::Spirv_1_6
        ? "ShaderCompileServiceTarget:v9:backend-max=spv1.6;mesh-floor=spv1.6"
        : "ShaderCompileServiceTarget:v9:backend-max=spv1.5;mesh-floor=spv1.6";
}

namespace {

// A program key is the 64-bit content hash as 16 lower-case hex digits. It names the cache folder.
constexpr int kProgramKeyDigits = 16;

// Resolve a stage's source text: the in-memory inlineSource when present, else read srcPath.
static bool ResolveStageSource(const ShaderStageCompileSpec& spec,
                               const std::filesystem::path& srcPath,
                               std::string& out, std::string* outError)
{
    if (!spec.inlineSource.empty())
    {
        out = spec.inlineSource;
        return true;
    }
    const ShaderSourceCache::EntryPtr entry =
        ShaderSourceCache::Get().Read(srcPath, ShaderSourceCache::NormalizedKey(srcPath));
    if (!entry)
    {
        if (outError)
            *outError = "Failed to open file: " + PathToUtf8(srcPath);
        return false;
    }
    out = entry->Bytes;
    return true;
}

static bool IsHlslPath(const std::filesystem::path& p)
{
    const std::string extension = LowerCaseExtension(p);
    return extension == ".hlsl";
}

static bool IsGlslPath(const std::filesystem::path& p)
{
    const std::string extension = LowerCaseExtension(p);
    return extension == ".glsl" || extension == ".vert" || extension == ".frag" || extension == ".comp" ||
           extension == ".geom";
}

// Dev-flag Slang lane (see SlangCompileLane.h): .slang stages compile via an
// external slangc and are rejected loudly unless GE_SHADER_SLANG_LANE is set.
static bool IsSlangPath(const std::filesystem::path& p)
{
    const std::string extension = LowerCaseExtension(p);
    return extension == ".slang";
}

static bool MapStage(const std::string& stageLower, ShaderStageKind& outStage, std::string& outErr)
{
    if (stageLower == "vs") { outStage = ShaderStageKind::Vertex; return true; }
    if (stageLower == "fs") { outStage = ShaderStageKind::Fragment; return true; }
    if (stageLower == "cs") { outStage = ShaderStageKind::Compute; return true; }
    if (stageLower == "gs") { outStage = ShaderStageKind::Geometry; return true; }
    if (stageLower == "ms") { outStage = ShaderStageKind::Mesh; return true; }
    if (stageLower == "tcs" || stageLower == "hs") { outStage = ShaderStageKind::TessControl; return true; }
    if (stageLower == "tes" || stageLower == "ds") { outStage = ShaderStageKind::TessEval; return true; }
    outErr = "Unsupported stage key: " + stageLower;
    return false;
}

std::string BrowserShaderPath(const std::filesystem::path& path)
{
    if (path.empty())
        return {};
    return std::filesystem::absolute(path).lexically_normal().relative_path().generic_string();
}

// The browser shader compiler's request for one GLSL stage (Tools/ShaderCook/Browser/compiler.mjs):
// the stage source and the sources of `includePaths` by their browser names, the include directories,
// the defines and the SPIR-V target that reflection reads. False with `diagnostics` set when the
// stage is not GLSL with a main entry point, or is not a vertex, fragment or compute stage.
bool BuildBrowserStageRequest(const ShaderStageCompileSpec& stage, const ShaderProgramCompileRequest& request,
                              const std::vector<std::string>& includePaths, std::string& requestJson,
                              std::string& diagnostics)
{
    using nlohmann::json;
    const auto path = stage.sourcePath.is_absolute() ? stage.sourcePath : request.baseDirectory / stage.sourcePath;
    if (!IsGlslPath(path) || (!stage.entryPoint.empty() && stage.entryPoint != "main"))
    {
        diagnostics = "The browser shader compiler requires GLSL with a main entry point.";
        return false;
    }
    const std::string stageKey = ToLowerAscii(stage.stage);
    const char* toolStage = stageKey == "vs" ? "vert" : stageKey == "fs" ? "frag" : stageKey == "cs" ? "comp" : nullptr;
    if (!toolStage)
    {
        diagnostics = "The browser shader compiler supports vertex, fragment, and compute stages.";
        return false;
    }

    std::string source;
    if (!ResolveStageSource(stage, path, source, &diagnostics))
        return false;

    const std::string sourceName = BrowserShaderPath(path);
    json sources = json::object();
    for (const auto& includePath : includePaths)
    {
        const auto include = ShaderSourceCache::Get().Read(includePath, ShaderSourceCache::NormalizedKey(includePath));
        if (include)
            sources[BrowserShaderPath(includePath)] = include->Bytes;
    }
    sources[sourceName] = std::move(source);

    std::vector<std::string> includeDirectories;
    includeDirectories.reserve(request.includeDirs.size() + 1);
    for (const auto& directory : request.includeDirs)
    {
        auto relative = BrowserShaderPath(directory);
        includeDirectories.push_back(relative.empty() ? "." : std::move(relative));
    }
    auto sourceDirectory = BrowserShaderPath(path.parent_path());
    includeDirectories.push_back(sourceDirectory.empty() ? "." : std::move(sourceDirectory));

    const char* reflectionTarget = request.Target.Spirv == SpirvTarget::Spirv_1_3 ? "vulkan1.1" :
                                   request.Target.Spirv == SpirvTarget::Spirv_1_6 ? "vulkan1.3" : "vulkan1.2";
    requestJson = json{
        {"sourceName", sourceName}, {"stage", toolStage}, {"sources", std::move(sources)},
        {"includeDirectories", includeDirectories}, {"defines", stage.defines},
        {"reflectionTarget", reflectionTarget}, {"optimize", request.OptimizeRenderCompile},
    }.dump();
    return true;
}

#if defined(__EMSCRIPTEN__)
bool PrepareBrowserShaderCompiler(std::string& diagnostics)
{
    thread_local bool prepared = false;
    if (prepared)
        return true;

    auto readTool = [](const char* path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    };
    const auto glslc = readTool("/WebShaderCompiler/glslc.wasm");
    const auto optimizer = readTool("/WebShaderCompiler/spirv-opt.wasm");
    const auto naga = readTool("/WebShaderCompiler/naga-browser.wasm");
    if (glslc.empty() || optimizer.empty() || naga.empty())
    {
        diagnostics = "The browser shader compiler assets could not be read.";
        return false;
    }
    const std::unique_ptr<char, decltype(&std::free)> error(
        BrowserPrepareShaderCompiler(glslc.data(), glslc.size(), optimizer.data(), optimizer.size(),
                                     naga.data(), naga.size()), &std::free);
    if (error)
    {
        diagnostics = error.get();
        return false;
    }
    prepared = true;
    return true;
}

bool CompileBrowserStage(const ShaderStageCompileSpec& stage,
                         const ShaderProgramCompileRequest& request,
                         const std::vector<std::string>& includePaths,
                         std::vector<uint32_t>& words,
                         std::vector<uint8_t>& wgsl,
                         std::string& diagnostics)
{
    using nlohmann::json;
    std::string input;
    if (!BuildBrowserStageRequest(stage, request, includePaths, input, diagnostics))
        return false;
    if (!PrepareBrowserShaderCompiler(diagnostics))
        return false;
    const std::unique_ptr<char, decltype(&std::free)> reply(BrowserCompileShaderStage(input.c_str()), &std::free);
    if (!reply)
    {
        diagnostics = "The browser shader compiler returned no response.";
        return false;
    }
    const auto result = json::parse(reply.get(), nullptr, false);
    if (result.is_object() && result.contains("error"))
    {
        diagnostics = result.at("error").get<std::string>();
        return false;
    }
    if (!result.is_object() || !result.contains("words") || !result.contains("wgsl"))
    {
        diagnostics = "The browser shader compiler returned an invalid response.";
        return false;
    }
    words = result.at("words").get<std::vector<uint32_t>>();
    const auto& text = result.at("wgsl").get_ref<const std::string&>();
    wgsl.assign(text.begin(), text.end());
    return true;
}
#endif

#if defined(RENDERING_HAS_SHADERC) && RENDERING_HAS_SHADERC

class FileIncluder final : public shaderc::CompileOptions::IncluderInterface
{
public:
    explicit FileIncluder(std::vector<std::filesystem::path> dirs,
                          FlatMap<std::string, uint64_t>* outIncludeHashes)
        : m_Dirs(std::move(dirs))
        , m_DirsSignature(ShaderSourceCache::MakeRootsSignature(m_Dirs))
        , m_OutIncludeHashes(outIncludeHashes)
    {
    }

    shaderc_include_result* GetInclude(const char* requested_source,
                                       shaderc_include_type /*type*/,
                                       const char* requesting_source,
                                       size_t /*include_depth*/) override
    {
        auto* result = new shaderc_include_result();
        const std::string operand(requested_source ? requested_source : "");
        const std::filesystem::path requestingDir =
            requesting_source && requesting_source[0] ? PathFromUtf8(requesting_source).parent_path()
                                                      : std::filesystem::path{};

        // The same resolution and the same bytes the key's closure walk folded
        // (CollectIncludeClosure), so the program compiled here is the one its key names.
        ShaderSourceCache& cache = ShaderSourceCache::Get();
        const ShaderSourceCache::ResolutionPtr resolved =
            cache.Resolve(requestingDir, m_Dirs, m_DirsSignature, operand);
        const ShaderSourceCache::EntryPtr entry = resolved ? cache.Read(resolved->Candidate, resolved->Key) : nullptr;
        if (entry)
        {
            if (m_OutIncludeHashes && !m_OutIncludeHashes->Contains(resolved->Key))
                m_OutIncludeHashes->InsertOrAssign(resolved->Key, entry->Hash);

            m_OwnedStrings.emplace_back(PathToUtf8(resolved->Candidate));
            m_OwnedEntries.push_back(entry);
            const std::string& resolvedName = m_OwnedStrings.back();

            result->source_name = resolvedName.c_str();
            result->source_name_length = resolvedName.size();
            result->content = entry->Bytes.c_str();
            result->content_length = entry->Bytes.size();
            result->user_data = nullptr;
            return result;
        }

        // shaderc reads an empty result as an include that succeeded, so a missing file drops its
        // contents with no error. Log every include that the search cannot find.
        {
            std::vector<std::string> searched;
            if (!requestingDir.empty())
                searched.push_back(PathToUtf8(requestingDir / operand));
            for (const auto& dir : m_Dirs)
                searched.push_back(PathToUtf8(dir / operand));
            Logger::Log::Error("ShaderCompileService: #include \"{}\" (from '{}') {} — shaderc "
                               "will substitute EMPTY content. Searched: [{}]",
                               operand, requesting_source ? requesting_source : "<root>",
                               resolved ? "UNREADABLE" : "NOT FOUND", Join(searched, ", "));
        }
        m_OwnedStrings.emplace_back(operand);
        const std::string& nm = m_OwnedStrings.back();
        result->source_name = nm.c_str();
        result->source_name_length = nm.size();
        result->content = "";
        result->content_length = 0;
        result->user_data = nullptr;
        return result;
    }

    void ReleaseInclude(shaderc_include_result* data) override
    {
        delete data;
    }

private:
    std::vector<std::filesystem::path> m_Dirs;
    std::string m_DirsSignature;
    FlatMap<std::string, uint64_t>* m_OutIncludeHashes = nullptr;
    // Keeps the source names whose c_str() we hand to shaderc alive for the whole compile.
    // MUST be std::deque (not std::vector): shaderc holds those pointers across later
    // GetInclude calls (nested includes), and std::vector reallocation on a subsequent
    // emplace_back would invalidate them -> use-after-free / heap corruption in glslang's
    // SPIR-V generation. std::deque::push_back never invalidates references to existing
    // elements, so the pointers stay valid until the includer is destroyed.
    std::deque<std::string> m_OwnedStrings;
    // The held sources whose bytes shaderc reads in place: an announcement may empty the
    // cache mid-compile, and these keep the bytes alive until the includer is destroyed.
    std::vector<ShaderSourceCache::EntryPtr> m_OwnedEntries;
};

static shaderc_shader_kind ToShadercKind(ShaderStageKind k)
{
    switch (k)
    {
    case ShaderStageKind::Vertex:   return shaderc_vertex_shader;
    case ShaderStageKind::Fragment: return shaderc_fragment_shader;
    case ShaderStageKind::Compute:  return shaderc_compute_shader;
    case ShaderStageKind::Geometry: return shaderc_geometry_shader;
    case ShaderStageKind::Mesh:     return shaderc_mesh_shader;
    default:                        return shaderc_glsl_infer_from_source;
    }
}

// Per-stage compile floor: GL_EXT_mesh_shader can only be compiled at SPIR-V 1.6;
// other stages have no floor (1.5 compiles fine and loads on the widest range of
// drivers). This is a property of the shader/toolchain, not of any backend.
static SpirvTarget StageMinSpirv(ShaderStageKind k)
{
    return k == ShaderStageKind::Mesh ? SpirvTarget::Spirv_1_6
                                      : SpirvTarget::Spirv_1_3;
}

// Emit at the backend's max SPIR-V version, raised to the stage's compile floor.
static SpirvTarget ChooseSpirv(ShaderStageKind stage, SpirvTarget backendMax)
{
    const SpirvTarget floor = StageMinSpirv(stage);
    return static_cast<int>(floor) > static_cast<int>(backendMax) ? floor : backendMax;
}

static bool CompileOneStage(const ShaderStageCompileSpec& spec,
                            const ShaderProgramCompileRequest& req,
                            ShaderStageKind stageKind,
                            std::vector<uint32_t>& outWords,
                            std::string& outDiagnostics,
                            FlatMap<std::string, uint64_t>* outIncludeHashes)
{
    const std::filesystem::path srcPath = spec.sourcePath.is_absolute() ? spec.sourcePath : (req.baseDirectory / spec.sourcePath);
    std::string sourceText;
    std::string readErr;
    if (!ResolveStageSource(spec, srcPath, sourceText, &readErr))
    {
        outDiagnostics = readErr;
        return false;
    }

    const bool isHlsl = IsHlslPath(srcPath);
    const bool isGlsl = IsGlslPath(srcPath);
    const bool isSlang = IsSlangPath(srcPath);
    if (!isHlsl && !isGlsl && !isSlang)
    {
        outDiagnostics = "Unknown shader source language for: " + PathToUtf8(srcPath);
        return false;
    }

    // GLSL entry point must be main (backends bind pName "main"); Slang supports
    // arbitrary entry point names inside multi-entry-point modules and emits "main".
    if (isGlsl)
    {
        if (!spec.entryPoint.empty() && ToLowerAscii(spec.entryPoint) != "main")
        {
            outDiagnostics = "GLSL entry point must be 'main' (got '" + spec.entryPoint + "')";
            return false;
        }
    }

    if (isSlang)
    {
        if (ChooseSpirv(stageKind, req.Target.Spirv) == SpirvTarget::Spirv_1_3)
        {
            outDiagnostics = "The Slang compiler lane requires Vulkan 1.2; use GLSL or HLSL on Vulkan 1.1 devices.";
            return false;
        }
        SlangLane::StageInput si{};
        si.sourcePath = srcPath;
        si.inlineSource = spec.inlineSource;
        si.stageKey = ToLowerAscii(spec.stage);
        si.entryPoint = spec.entryPoint.empty() ? std::string("main") : spec.entryPoint;
        si.defines = spec.defines;
        // Same effective search order as the GLSL FileIncluder: the source's
        // own directory (native for file compiles, appended for inline ones),
        // then req.includeDirs.
        si.includeDirs = req.includeDirs;
        si.includeDirs.push_back(srcPath.parent_path());
        si.targetSpirv16 = ChooseSpirv(stageKind, req.Target.Spirv) == SpirvTarget::Spirv_1_6;
        si.scratchDir = req.cacheRoot / "SlangScratch";

        std::vector<std::string> moduleDeps;
        std::string diag;
        if (!SlangLane::CompileStage(si, outWords, diag, moduleDeps))
        {
            outDiagnostics =
                "Source: " + PathToUtf8(srcPath) + "\n" +
                "Stage: " + spec.stage + "\n" +
                "slang lane:\n" + diag;
            return false;
        }
        // Imported modules feed the same include-hash revalidation the GLSL
        // includer populates: a module edit flips the cached entry stale.
        if (outIncludeHashes)
        {
            for (const auto& dep : moduleDeps)
            {
                if (outIncludeHashes->Contains(dep))
                    continue;
                std::string bytes;
                std::string depErr;
                if (!ReadShaderFileText(dep, bytes, &depErr))
                {
                    outDiagnostics = "SlangLane: failed hashing module dependency '" + dep +
                                     "': " + depErr;
                    return false;
                }
                outIncludeHashes->InsertOrAssign(dep, HashShaderBytes(bytes.data(), bytes.size()));
            }
        }
        return true;
    }

    shaderc::Compiler compiler;
    shaderc::CompileOptions options;
    // shaderc needs a target env paired with the SPIR-V version; that pairing is
    // internal toolchain plumbing. The emitted SPIR-V is either consumed directly
    // (Vulkan) or cross-compiled to MSL (Metal) by the backend.
    if (ChooseSpirv(stageKind, req.Target.Spirv) == SpirvTarget::Spirv_1_6)
    {
        options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        options.SetTargetSpirv(shaderc_spirv_version_1_6);
    }
    else if (ChooseSpirv(stageKind, req.Target.Spirv) == SpirvTarget::Spirv_1_3)
    {
        options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
        options.SetTargetSpirv(shaderc_spirv_version_1_3);
    }
    else
    {
        options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_2);
        options.SetTargetSpirv(shaderc_spirv_version_1_5);
    }
    // Older Adreno drivers spend far more time shading unoptimized fragments. The
    // SPIR-V optimization recipe removes names unless debug information is requested.
    // Material descriptors use those names to resolve buffers and textures.
    const bool usesVertexModifier =
        std::ranges::find(spec.defines, "HAS_VERTEX_OUTPUT_MODIFIER") != spec.defines.end();
    const bool usesParticleBuffer =
        std::ranges::find(spec.defines, "GE_USER_PARTICLE_BUFFER") != spec.defines.end();
    // The legacy driver rejects optimized terrain, grass, and ocean programs. The
    // particle fragment is the tested exception to the vertex-modifier exclusion.
    if (req.Target.OptimizeCompatibilityFragments && stageKind == ShaderStageKind::Fragment &&
        (!usesVertexModifier || usesParticleBuffer))
    {
        options.SetGenerateDebugInfo();
        options.SetOptimizationLevel(shaderc_optimization_level_performance);
    }
    else
    {
        options.SetOptimizationLevel(shaderc_optimization_level_zero);
    }

    if (isHlsl)
    {
        options.SetSourceLanguage(shaderc_source_language_hlsl);
    }
    else
    {
        options.SetSourceLanguage(shaderc_source_language_glsl);
    }

    // A define is NAME or NAME=VALUE, as on a compiler command line.
    for (const auto& d : spec.defines)
    {
        if (d.empty())
            continue;
        const size_t assignment = d.find('=');
        if (assignment == std::string::npos)
            options.AddMacroDefinition(d);
        else
            options.AddMacroDefinition(d.substr(0, assignment), d.substr(assignment + 1));
    }

    // Include paths
    std::vector<std::filesystem::path> includeDirs = req.includeDirs;
    includeDirs.push_back(srcPath.parent_path());
    options.SetIncluder(std::make_unique<FileIncluder>(includeDirs, outIncludeHashes));

    const shaderc_shader_kind sk = ToShadercKind(stageKind);
    if (sk == shaderc_glsl_infer_from_source)
    {
        outDiagnostics = "Stage not supported by shaderc in this build: " + spec.stage;
        return false;
    }

    shaderc::SpvCompilationResult result =
        compiler.CompileGlslToSpv(sourceText, sk, PathToUtf8(srcPath).c_str(),
                                  isHlsl ? spec.entryPoint.c_str() : "main",
                                  options);

    outDiagnostics = result.GetErrorMessage();
    if (result.GetCompilationStatus() != shaderc_compilation_status_success)
    {
        // Provide a useful diagnostic even when shaderc returns an empty message.
        if (outDiagnostics.empty())
        {
            outDiagnostics = "Shader compilation failed (no diagnostics from shaderc)";
        }
        outDiagnostics =
            "Source: " + PathToUtf8(srcPath) + "\n" +
            "Stage: " + spec.stage + "\n" +
            "Entry: " + (isHlsl ? spec.entryPoint : std::string("main")) + "\n" +
            "Defines: " + Join(spec.defines, ", ") + "\n" +
            "shaderc:\n" + outDiagnostics;
        return false;
    }

    outWords.assign(result.cbegin(), result.cend());
    return true;
}

#endif // shaderc

// One stage with its source file name and its defines: "vs:file [defines: A B]", or "fs:file [defines:]".
std::string DescribeStage(const ShaderStageCompileSpec& stage)
{
    const std::string defines = stage.defines.empty() ? std::string() : " " + Join(stage.defines, " ");
    return stage.stage + ":" + PathToUtf8(stage.sourcePath.filename()) + " [defines:" + defines + "]";
}

// Every stage of `req`, joined by ", ". The defines are the variant key in its compiled form (pass and
// material keywords, vertex layout, profile), so the text can be compared with what an offline cook asked for.
std::string DescribeStages(const ShaderProgramCompileRequest& req)
{
    return Join(req.stages | std::views::transform(DescribeStage), ", ");
}

// Serves the cached package at `pkgPath` into `out` when it exists, loads and is still valid for
// this request: every dependency the key could not cover (`closure` lists what it did) still hashes
// as recorded. A missing, unreadable or stale package returns false and leaves `out`'s payload empty.
bool TryServeCachedProgram(const std::filesystem::path& pkgPath, ShaderSourceKind kind,
                           const IncludeClosure& closure, ShaderProgramCompileResult& out,
                           bool trustReadOnly = false)
{
    std::vector<uint8_t> bytes;
    if (!ReadShaderCacheFile(pkgPath, bytes))
        return false;
    ShaderPackage pkg{};
    if (ParseShaderPkgFromBytes(bytes, kind, pkg) != ShaderPackageReadResult::Read)
        return false;
    if (trustReadOnly)
    {
        out.meta = std::move(pkg.meta);
        out.stageBytes = std::move(pkg.stageBytes);
        out.cacheInfoJson = std::move(pkg.cacheInfoJson);
        return true;
    }

    // Residual staleness check for dependencies the KEY cannot cover. Everything in
    // `closure.covered` is already keyed by content, so reaching this entry proves those bytes are
    // what was compiled. What remains are dependencies no textual #include scan can resolve (Slang
    // `import` modules recorded from slangc's depfile, macro-form directives), which still need a
    // content hash. There is deliberately no mtime shortcut: an mtime-preserving rewrite is
    // precisely the case that must be caught.
    //
    // Stale until proven fresh: a missing or unparseable cacheInfoJson, an unreadable include or a
    // hash mismatch recompiles. Recompiling needlessly costs time; serving stale SPIR-V is wrong.
    if (!pkg.cacheInfoJson.has_value() || pkg.cacheInfoJson->empty())
        return false;
    ShaderCacheInfo ci{};
    std::string ciErr;
    if (!ParseShaderCacheInfoJson(*pkg.cacheInfoJson, ci, &ciErr))
        return false;
    for (const auto& inc : ci.includes)
    {
        // An include folded into the key needs no re-read: the key match already proved it.
        if (inc.path.empty() || closure.covered.contains(inc.path))
            continue;
        // Through the shared source cache: the bytes held since the last announced edit, the same
        // ones a compile of this program would read now.
        const ShaderSourceCache::EntryPtr cached = ShaderSourceCache::Get().Read(inc.path, inc.path);
        if (!cached || cached->Hash != inc.hash64)
            return false;
    }

    // The recorded include set can exceed the scanned closure (Slang module imports, macro-form
    // directives): merge the extras so the exposed dependency list is ground truth.
    for (const auto& inc : ci.includes)
    {
        if (!inc.path.empty() && !closure.covered.contains(inc.path))
            out.includeClosurePaths.push_back(inc.path);
    }
    out.meta = std::move(pkg.meta);
    out.stageBytes = std::move(pkg.stageBytes);
    out.cacheInfoJson = std::move(pkg.cacheInfoJson);
    return true;
}


bool CanRecordStockMask(const ShaderProgramCompileRequest& req, const IncludeClosure& closure,
                        std::string& outStockMaskPath)
{
    outStockMaskPath = req.stockMaskSurface.empty()
        ? std::string{} : ShaderSourceCache::NormalizedKey(req.stockMaskSurface);
#if defined(__EMSCRIPTEN__)
    (void)closure;
    return false;
#else
    if (outStockMaskPath.empty() || !closure.covered.contains(outStockMaskPath))
        return false;
    const auto stockShaderRoot = std::filesystem::path(outStockMaskPath).parent_path().parent_path();
    for (size_t index = 0; index < closure.paths.size(); ++index)
        if (!MatchesStockShaderSource(std::filesystem::path(closure.paths[index]).lexically_relative(stockShaderRoot),
                                      closure.hashes[index]))
            return false;
    return true;
#endif
}

// The program's content key: the key format and target, then per stage its stage, language, entry
// point, every define, its source bytes and the content of its #include closure, accumulated across
// stages into `closure`. Relocatable: nothing machine-specific enters (CompileProgramToCache states why).
bool ComputeProgramKeyWithClosure(const ShaderProgramCompileRequest& req, IncludeClosure& closure, std::string& key,
                                  std::string& error, uint64_t sourceGeneration = UINT64_MAX)
{
    uint64_t h = kShaderHashOffsetBasis;
    // Encode key-format version + chosen compile target so 1.2 and 1.3 builds
    // Encode key-format version + chosen compile target so 1.2 and 1.3 builds
    // never collide in a shared cache (CacheKeyTarget). The version stands for
    // everything the engine itself writes into a package that the key's inputs
    // cannot see — the key format, the embedded compiler, the reflection
    // walker's output — so it is bumped whenever any of those changes, and the
    // entries an older engine wrote are orphaned rather than migrated.
    // v9: reflection preserves standalone comparison samplers for WebGPU layouts.
    h = HashShaderString(h, std::to_string(req.Target.Hash()));
    h = HashShaderString(h, req.Target.Spirv == SpirvTarget::Spirv_1_6
            ? "ShaderCompileServiceTarget:v9:backend-max=spv1.6;mesh-floor=spv1.6"
            : req.Target.Spirv == SpirvTarget::Spirv_1_3
                ? "ShaderCompileServiceTarget:v9:backend-max=spv1.3;mesh-floor=spv1.6"
                : "ShaderCompileServiceTarget:v9:backend-max=spv1.5;mesh-floor=spv1.6");
    // The optimize flag changes the WGSL the browser compiler returns, so the key names it: a key
    // never names two programs.
    if (!req.OptimizeRenderCompile)
        h = HashShaderString(h, "render-spirv=O0");
    // Accumulated across stages: vs and fs of one material share most of their
    // include closure, so a file already folded by an earlier stage need not be
    // read again — the key covers it either way.
    for (const auto& s : req.stages)
    {
        h = HashShaderString(h, ToLowerAscii(s.stage));
        const std::filesystem::path srcPath = s.sourcePath.is_absolute() ? s.sourcePath : (req.baseDirectory / s.sourcePath);
        // Of the source path, only its extension feeds the key: it selects the
        // source language (IsHlslPath/IsGlslPath/IsSlangPath). The name and the
        // directory are location, not content.
        //
        // The language string doubles as the compiler-lane discriminator:
        // "slang" is a NEW value (.slang previously hard-errored before any
        // cache write), so no pre-existing glsl/hlsl entry can alias a slang
        // key. The Slang lane additionally folds the external slangc's version
        // (the embedded shaderc needs no such fold: it only changes with an
        // engine rebuild, which the key-format version above accounts for).
        const bool stageIsSlang = IsSlangPath(srcPath);
        h = HashShaderString(h, IsHlslPath(srcPath) ? "hlsl" : (stageIsSlang ? "slang" : "glsl"));
        if (stageIsSlang)
        {
            // Reject up front (before any cache probe): with the lane off, a
            // .slang request must not serve a cache entry a flag-on run wrote.
            std::string laneErr;
            if (!SlangLane::EnsureAvailable(&laneErr))
            {
                error = laneErr;
                return false;
            }
            h = HashShaderString(h, SlangLane::KeyDiscriminator());
        }
        h = HashShaderString(h, s.entryPoint);
        for (const auto& d : s.defines)
            h = HashShaderString(h, d);

        // Hash source bytes as well: the in-memory source when provided, else the file.
        std::string bytes;
        std::string err;
        if (!ResolveStageSource(s, srcPath, bytes, &err))
        {
            error = err;
            return false;
        }
        h = HashShaderBytes(bytes.data(), bytes.size(), h);

        // Includes are compile inputs exactly as much as the top-level bytes:
        // fold their content too. This is what makes an mtime-preserving,
        // same-length edit of a surface shader or an engine include produce a
        // DIFFERENT key instead of relying on a staleness check to notice.
        // Content only — the resolved paths are machine-specific; scan order is
        // deterministic, so position carries the ordering the paths used to.
        std::vector<std::filesystem::path> searchDirs = req.includeDirs;
        const std::filesystem::path requestingDir = srcPath.parent_path();
        searchDirs.push_back(requestingDir);
        const size_t foldedBefore = closure.paths.size();
        if (sourceGeneration == UINT64_MAX)
        {
            CollectIncludeClosure(bytes, srcPath, searchDirs, closure);
        }
        else
        {
            static std::mutex s_ClosureMutex;
            static uint64_t s_ClosureGeneration = UINT64_MAX;
            static FastHashMap<std::string, std::shared_ptr<const IncludeClosure>> s_ClosureCache;
            const std::string rootsSignature = ShaderSourceCache::MakeRootsSignature(searchDirs);
            const uint64_t bytesHash = HashShaderBytes(bytes.data(), bytes.size());
            // Key on requestingDir (not srcPath filename): CollectIncludeClosure only depends on
            // the directory, so materials with distinct synthetic names sharing composed source hit.
            std::string closureKey = requestingDir.generic_string();
            closureKey += '|';
            closureKey += rootsSignature;
            closureKey += '|';
            closureKey += FormatHex(bytesHash, 16);

            std::shared_ptr<const IncludeClosure> stageClosure;
            {
                std::lock_guard<std::mutex> lock(s_ClosureMutex);
                if (s_ClosureGeneration != sourceGeneration)
                {
                    s_ClosureCache.clear();
                    s_ClosureGeneration = sourceGeneration;
                }
                if (const auto it = s_ClosureCache.find(closureKey); it != s_ClosureCache.end())
                    stageClosure = it->second;
            }
            if (!stageClosure)
            {
                auto computed = std::make_shared<IncludeClosure>();
                CollectIncludeClosureWithSignature(bytes, requestingDir, searchDirs, rootsSignature, *computed);
                if (sourceGeneration == ShaderSourceCache::Get().Generation())
                {
                    std::lock_guard<std::mutex> lock(s_ClosureMutex);
                    if (s_ClosureGeneration == sourceGeneration)
                        stageClosure = s_ClosureCache.try_emplace(std::move(closureKey), computed).first->second;
                }
                if (!stageClosure)
                    stageClosure = std::move(computed);
            }
            const IncludeClosure& resolvedStage = *stageClosure;
            for (size_t i = 0; i < resolvedStage.paths.size(); ++i)
            {
                const std::string& p = resolvedStage.paths[i];
                const bool isCovered = resolvedStage.covered.count(p) != 0;
                if (!isCovered || closure.covered.insert(p).second)
                {
                    closure.paths.push_back(p);
                    closure.hashes.push_back(resolvedStage.hashes[i]);
                }
            }
        }
        for (size_t i = foldedBefore; i < closure.paths.size(); ++i)
            h = HashShaderBytes(&closure.hashes[i], sizeof(uint64_t), h);
    }
    std::string stockMaskPath;
    if (CanRecordStockMask(req, closure, stockMaskPath))
    {
        h = HashShaderString(h, kStockMaskCoverageDefine);
        h = HashShaderBytes(&req.stockMaskSurfaceHash, sizeof(req.stockMaskSurfaceHash), h);
    }
    key = FormatHex(h, kProgramKeyDigits);
    return true;
}

// Writes a compile failure to the caller's error, when it asks for one; an empty message reads as unknown.
void SetCompileError(std::string* outError, const std::string& message)
{
    if (!outError)
        return;
    *outError = message.empty() ? std::string("Unknown shader compile error") : message;
}

// Hands a miss to the deferred compiler: one browser request per stage. Sets `out.pending` when the
// program compiles in the background, and the error otherwise.
void StartDeferredCompile(DeferredShaderCompiler compiler, const ShaderProgramCompileRequest& req,
                          const std::string& key, ShaderProgramCompileResult& out, std::string* outError)
{
    DeferredProgramCompile program{};
    program.Key = key;
    program.ShaderPkgPath = out.shaderPkgPath;
    program.DebugName = req.debugName;
    program.Stages.reserve(req.stages.size());
    for (const ShaderStageCompileSpec& stage : req.stages)
    {
        DeferredStageCompile& deferred = program.Stages.emplace_back();
        deferred.Stage = ToLowerAscii(stage.stage);
        std::string diagnostics;
        if (!BuildBrowserStageRequest(stage, req, out.includeClosurePaths, deferred.RequestJson, diagnostics))
        {
            SetCompileError(outError, "Compile failed (" + deferred.Stage + "):\n" + diagnostics);
            return;
        }
    }
    std::string error;
    if (compiler(program, error) == DeferredCompileStart::Failed)
    {
        SetCompileError(outError, "ShaderCompileService: '" + req.debugName + "' (" + key + ") failed to compile:\n" + error);
        return;
    }
    out.pending = true;
    SetCompileError(outError, "ShaderCompileService: '" + req.debugName + "' (" + key + ") is still compiling.");
}

// One compiled stage of a program: its stage key ("vs", "fs", "cs"), its SPIR-V and, from the
// browser compiler, its WGSL.
struct CompiledStage
{
    std::string Key;
    ShaderStageKind Kind{};
    std::vector<uint32_t> Words;
    std::vector<uint8_t> Wgsl;
};

// The tail every compile shares: reflects each stage, merges and validates the meta, and saves the
// program at out.shaderPkgPath with out.cacheInfoJson unless `store` is false. Fills out.meta, and
// out.stageBytes in `kind` (SPIR-V when a stage has no WGSL). `requiredDefines`, when set, records the
// defines a stock mask compiled with.
bool FinishCompiledProgram(std::vector<CompiledStage>& stages, const std::vector<std::string>* requiredDefines,
                           bool store, ShaderSourceKind kind, ShaderProgramCompileResult& out, std::string* outError)
{
    std::unordered_map<std::string, std::vector<uint8_t>> spvBytes;
    std::unordered_map<std::string, std::vector<uint8_t>> wgslBytes;
    std::vector<StageReflectionResult> reflectedStages;
    reflectedStages.reserve(stages.size());
    for (CompiledStage& stage : stages)
    {
        StageReflectionResult reflected{};
        std::string reflectionError;
        if (!ReflectSpirv(stage.Kind, stage.Words.data(), stage.Words.size(), ReflectionOptions{}, reflected,
                          &reflectionError))
        {
            SetCompileError(outError, "Reflection failed (" + stage.Key + "): " + reflectionError);
            return false;
        }
        reflectedStages.push_back(std::move(reflected));

        std::vector<uint8_t> bytes(stage.Words.size() * sizeof(uint32_t));
        if (!bytes.empty())
            std::memcpy(bytes.data(), stage.Words.data(), bytes.size());
        spvBytes[stage.Key] = std::move(bytes);
        if (!stage.Wgsl.empty())
            wgslBytes[stage.Key] = std::move(stage.Wgsl);
    }

    ShaderMeta meta = MergeStages(reflectedStages);
    if (requiredDefines)
        meta.RequiredDefines = *requiredDefines;
    const auto report = ValidateShaderMeta(meta, 128);
    if (report.HasErrors())
    {
        std::string message = "ShaderMeta validation failed: ";
        for (const auto& issue : report.Issues)
            if (issue.Severity == IssueSeverity::Error)
                message += issue.Code + ": " + issue.Message + "; ";
        SetCompileError(outError, message);
        return false;
    }
    out.meta = std::move(meta);

    if (store)
    {
        std::error_code ec;
        std::filesystem::create_directories(out.outputDir, ec);
        std::string saveErr;
        if (!SaveShaderPkg(out.shaderPkgPath, out.meta, spvBytes, out.cacheInfoJson, &saveErr, wgslBytes))
        {
            SetCompileError(outError, saveErr.empty() ? "Failed to save .shaderpkg" : saveErr);
            return false;
        }
    }
    out.stageBytes = kind == ShaderSourceKind::Wgsl && !wgslBytes.empty() ? std::move(wgslBytes) : std::move(spvBytes);
    return true;
}

} // namespace

bool ShaderCompileService::ServeCachedProgram(const std::filesystem::path& shaderPkgPath, ShaderSourceKind kind,
                                              ShaderProgramCompileResult& out)
{
    out = ShaderProgramCompileResult{};
    out.outputDir = shaderPkgPath.parent_path();
    out.shaderPkgPath = shaderPkgPath;
    // No key was computed, so no include is proven by one: every dependency the package's cache
    // info records is revalidated by content.
    return TryServeCachedProgram(shaderPkgPath, kind, IncludeClosure{}, out);
}

bool ShaderCompileService::FinishDeferredCompile(const DeferredProgramCompile& program,
                                                 std::vector<DeferredStageResult> stages, std::string& outError)
{
    std::vector<CompiledStage> compiled;
    compiled.reserve(stages.size());
    for (DeferredStageResult& stage : stages)
    {
        CompiledStage& entry = compiled.emplace_back();
        entry.Key = ToLowerAscii(stage.Stage);
        if (!MapStage(entry.Key, entry.Kind, outError))
            return false;
        entry.Words = std::move(stage.Words);
        entry.Wgsl.assign(stage.Wgsl.begin(), stage.Wgsl.end());
    }
    ShaderProgramCompileResult out{};
    out.shaderPkgPath = program.ShaderPkgPath;
    out.outputDir = program.ShaderPkgPath.parent_path();
    // A browser compile records no include the key could not cover.
    out.cacheInfoJson = BuildShaderCacheInfoJson(ShaderCacheInfo{});
    if (!FinishCompiledProgram(compiled, nullptr, true, ShaderSourceKind::SpirV, out, &outError))
        return false;
    g_TotalCompilations.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool ShaderCompileService::ComputeProgramKey(const ShaderProgramCompileRequest& req, std::string& outKey,
                                            std::string* outError)
{
    IncludeClosure closure{};
    std::string error;
    if (ComputeProgramKeyWithClosure(req, closure, outKey, error))
        return true;
    if (outError)
        *outError = error;
    return false;
}

bool ShaderCompileService::CompileProgramToCache(const ShaderProgramCompileRequest& req,
                                                ShaderSourceKind kind,
                                                ShaderProgramCompileResult& out,
                                                std::string* outError)
{
    auto tCompileStart = std::chrono::high_resolution_clock::now();
    out = ShaderProgramCompileResult{};

    if (req.cacheRoot.empty())
    {
        SetCompileError(outError, "ShaderCompileService: cacheRoot is empty");
        return false;
    }
    if (req.stages.empty())
    {
        SetCompileError(outError, "ShaderCompileService: no stages provided");
        return false;
    }

    // Compute a deterministic, content-derived cache key. Only true compile
    // inputs may enter: folding in anything diagnostic-only (debugName, the
    // source's file NAME) splits identical compilations into distinct entries,
    // so N same-source materials compile N times instead of hitting once.
    //
    // RELOCATABILITY IS A KEY INVARIANT: nothing machine-specific may enter.
    // Absolute paths — include roots, the source's directory, the resolved
    // spelling of each include — are all facts about WHERE the tree sits, not
    // about what gets compiled, so a cache cooked on one machine must address
    // identically on another. What the roots were a proxy for (which files an
    // #include resolves to) is measured directly by folding the closure's
    // CONTENT, so dropping them loses no discrimination.
    //
    // The source cache's generation before the first source is read: a compile
    // finishing under a later one may have read bytes the key never folded.
    const uint64_t sourceGeneration = ShaderSourceCache::Get().Generation();
    IncludeClosure closure{};
    std::string key;
    std::string keyError;
    if (!ComputeProgramKeyWithClosure(req, closure, key, keyError, sourceGeneration))
    {
        SetCompileError(outError, keyError);
        return false;
    }

    std::string stockMaskPath;
    const bool canRecordStockMask = CanRecordStockMask(req, closure, stockMaskPath);
    const auto stockShaderRoot = std::filesystem::path(stockMaskPath).parent_path().parent_path();
    const auto isStockInclude = [&stockShaderRoot](const std::string& include, uint64_t hash) {
        return MatchesStockShaderSource(std::filesystem::path(include).lexically_relative(stockShaderRoot), hash);
    };

    // Expose the scanned closure BEFORE any hit/compile/failure exit: every
    // path below (hit, fresh compile, failed compile) leaves the attempted
    // dependency set on the result for the shader-edit invalidation trigger.
    // The "<unreadable>" marker is key-folding detail only — strip it so the
    // exposed list holds plain paths.
    out.includeClosurePaths.reserve(closure.paths.size());
    for (const std::string& p : closure.paths)
    {
        static constexpr std::string_view kUnreadable = "<unreadable>";
        if (p.ends_with(kUnreadable))
            out.includeClosurePaths.push_back(p.substr(0, p.size() - kUnreadable.size()));
        else
            out.includeClosurePaths.push_back(p);
    }


    // Cache hit: the roots ShaderCacheProbeRoots gives, in order, with the writable root last. Fixed file
    // name inside the key-named directory: the package path is cache addressing, so debugName
    // (diagnostics/log output only) must not decide whether a same-key request hits.
    const std::vector<std::filesystem::path> probedRoots =
        ShaderCacheProbeRoots(req.readOnlyCacheRoots, req.cacheRoot);
    const size_t readOnlyCount = req.readOnlyCacheRoots.size();
    const bool readOnlyTrusted = !IsCompilerAvailable();
    for (size_t rootIdx = 0; rootIdx < probedRoots.size(); ++rootIdx)
    {
        out.outputDir = probedRoots[rootIdx] / key;
        out.shaderPkgPath = out.outputDir / "program.shaderpkg";
        if (TryServeCachedProgram(out.shaderPkgPath, kind, closure, out,
                                  readOnlyTrusted && rootIdx < readOnlyCount))
        {
            const auto ms = std::chrono::duration<double, std::milli>(
                std::chrono::high_resolution_clock::now() - tCompileStart).count();
            if (ms > 5.0)
                Logger::Log::Info("[ShaderCache] HIT '{}': {:.1f}ms", req.debugName, ms);
            return true;
        }
    }

    const bool cookedProgramIndexed = req.programIndex && req.programIndex->ContainsProgramKey(key);
    if (cookedProgramIndexed && RequestCookedProgram(out.shaderPkgPath))
    {
        out.pending = true;
        SetCompileError(outError, "ShaderCompileService: the cooked program for '" + req.debugName + "' (" + key
                                      + ") is still being fetched.");
        return false;
    }

    // Genuine miss, compiled into the writable root (out.outputDir, the last root
    // probed). Only now does a compiler become a requirement: a runtime built
    // without one (wasm) serves cooked entries perfectly well, and gating on the
    // compiler before the probe would make every cooked cache unusable there.
    // Name the key so the miss is actionable: it is the exact directory the
    // offline cook must have produced.
    if (!IsCompilerAvailable())
    {
        if (const DeferredShaderCompiler deferred = g_DeferredCompiler.load(std::memory_order_acquire))
        {
            StartDeferredCompile(deferred, req, key, out, outError);
            return false;
        }
        if (!cookedProgramIndexed && RequestCookedProgram(out.shaderPkgPath))
        {
            out.pending = true;
            SetCompileError(outError, "ShaderCompileService: the cooked program for '" + req.debugName + "' (" + key
                                          + ") is still being fetched.");
            return false;
        }
        // The key folds the per-stage defines and source bytes, so a miss that
        // "should" have been cooked is almost always a define or source-text
        // skew between the cook and this runtime — list the defines so the two
        // sides can be diffed from this one message.
        if (g_CookedProgramFetcher.load(std::memory_order_acquire))
        {
            // A web page: the fetcher logged the file it could not get, and the cache path is in memory only.
            SetCompileError(outError,
                            "ShaderCompileService: no cooked program for '" + req.debugName + "' (" + DescribeStages(req) +
                                "): the page could not fetch program " + key +
                                ", and a web build has no shader compiler. The error before this one names the file. "
                                "Cook the variant with the web build (Tools/Web/engine_pack.py for the web library, "
                                "Tools/Web/export_web_player.py for a game) and serve its programs folder with the module.");
            return false;
        }
        SetCompileError(outError,
                        "ShaderCompileService: no cooked program for '" + req.debugName + "' (" + DescribeStages(req) +
                            ") and this runtime has no shader compiler. Expected " +
                            (probedRoots.front() / key / "program.shaderpkg").string() +
                            ". Cook this variant offline (Tools/MaterialVariantCook) and ship the cache root"
                            " with the content, or run on a build that has shaderc.");
        return false;
    }

#if defined(__EMSCRIPTEN__) || (defined(RENDERING_HAS_SHADERC) && RENDERING_HAS_SHADERC) || (defined(RENDERING_HAS_SLANG) && RENDERING_HAS_SLANG)
    std::vector<CompiledStage> compiledStages;
    compiledStages.reserve(req.stages.size());
    FlatMap<std::string, uint64_t> includeHashes;
    FlatMap<std::string, uint64_t> stockMaskFragmentIncludes;
    const ShaderStageCompileSpec* stockMaskFragment = nullptr;

    for (const auto& stageSpec : req.stages)
    {
        const std::string stageKey = ToLowerAscii(stageSpec.stage);
        ShaderStageKind stageKind{};
        std::string stageErr;
        if (!MapStage(stageKey, stageKind, stageErr))
        {
            SetCompileError(outError, stageErr);
            return false;
        }

        CompiledStage& compiled = compiledStages.emplace_back();
        compiled.Key = stageKey;
        compiled.Kind = stageKind;
        std::string diag;
#if defined(__EMSCRIPTEN__)
        if (!CompileBrowserStage(stageSpec, req, out.includeClosurePaths, compiled.Words, compiled.Wgsl, diag))
#else
        const bool checkMask = canRecordStockMask && stageKey == "fs";
        if (checkMask)
            stockMaskFragment = &stageSpec;
        auto& trace = checkMask ? stockMaskFragmentIncludes : includeHashes;
        if (!CompileOneStage(stageSpec, req, stageKind, compiled.Words, diag, &trace))
#endif
        {
            SetCompileError(outError, "Compile failed (" + stageKey + "):\n" + diag);
            return false;
        }
    }

    {
        auto ms = std::chrono::duration<double, std::milli>(
            std::chrono::high_resolution_clock::now() - tCompileStart).count();
        // A runtime that ships a cooked cache compiles only what the cook missed; the stages and
        // their defines name the missed key so it can be added to the cook.
        Logger::Log::Info("[ShaderCache] COMPILE '{}': {:.1f}ms ({} stages: {})", req.debugName, ms,
                          req.stages.size(), DescribeStages(req));
    }

    const auto* stockSurfaceHash = stockMaskFragmentIncludes.Find(stockMaskPath);
    const bool stockMaskMatched =
        stockMaskFragment && stockSurfaceHash && *stockSurfaceHash == req.stockMaskSurfaceHash &&
        std::all_of(stockMaskFragmentIncludes.begin(), stockMaskFragmentIncludes.end(),
                    [&](const auto& include) { return isStockInclude(include.first, include.second); }) &&
        std::all_of(includeHashes.begin(), includeHashes.end(),
                    [&](const auto& include) { return isStockInclude(include.first, include.second); }) &&
        ShaderSourceCache::Get().Generation() == sourceGeneration;
    for (const auto& [path, hash] : stockMaskFragmentIncludes)
    {
        if (!includeHashes.Contains(path))
            includeHashes.InsertOrAssign(path, hash);
    }

    // Merge compiler-recorded dependencies the textual scan cannot resolve
    // (Slang module imports, macro-form includes) into the exposed closure.
    for (const auto& kv : includeHashes)
    {
        if (!closure.covered.contains(kv.first))
            out.includeClosurePaths.push_back(kv.first);
    }

    // Record ONLY the dependencies the key could not cover — Slang module
    // imports and macro-form directives, which no textual scan resolves. A
    // covered include is proven by the key match itself, and recording its
    // absolute path here would put a machine-specific fact into the package and
    // make a relocated cache fail revalidation on a file that has not changed.
    {
        ShaderCacheInfo ci{};
        for (const auto& kv : includeHashes)
        {
            if (closure.covered.contains(kv.first))
                continue;
            ShaderCacheInfo::Include inc{};
            inc.path = kv.first;
            inc.hash64 = kv.second;
            ci.includes.push_back(std::move(inc));
        }
        const std::string ciJson = BuildShaderCacheInfoJson(ci);
        if (!ciJson.empty())
            out.cacheInfoJson = ciJson;
        else
            out.cacheInfoJson.reset();
    }

    // An edit announced between the key and the end of the compile may have
    // reached the compile but not the key: both read the source cache, which the
    // announcement emptied. The program is still this request's result, but
    // stored, it would be served to whoever keys the pre-edit bytes later (an
    // undo, a revert) as SPIR-V built from the edit.
    const bool store = ShaderSourceCache::Get().Generation() == sourceGeneration;
    if (!store)
        Logger::Log::Info("[ShaderCache] NOT STORED '{}': a shader source edit was announced during its compile",
                          req.debugName);
    if (!FinishCompiledProgram(compiledStages, stockMaskMatched ? &stockMaskFragment->defines : nullptr, store, kind,
                               out, outError))
        return false;

    g_TotalCompilations.fetch_add(1, std::memory_order_relaxed);
    return true;
#else
    // Never reached: IsCompilerAvailable() is false in a build with no compiler,
    // so a miss already returned above.
    return false;
#endif
}

}} // namespace GameEngine::Rendering
