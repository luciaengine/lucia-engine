// Cache-key correctness for ShaderCompileService::CompileProgramToCache.
//
// The on-disk cache key must be derived ONLY from true compile inputs, and none
// of them may be machine-specific — a cache cooked on one machine has to
// address identically wherever the content tree lands:
//  - debugName and the source FILE NAME are diagnostics-only — never in the
//    key. (Over-keying on them made every material of a 100-material model
//    compile its own ~105ms shader instead of hitting after the first.)
//  - The source DIRECTORY and req.includeDirs are LOCATION, not content, and
//    stay out. What they were a proxy for — which file each #include resolves
//    to — is folded directly as the closure's content hashes.
//  - stage / entryPoint / defines / source bytes are compile inputs.
//
// Observables: ShaderProgramCompileResult::outputDir is cacheRoot/<hex key>,
// and ShaderCompileService::GetTotalCompilations() counts real compiles
// (cache hits do not increment it).

#include <gtest/gtest.h>

#include "Rendering/Core/Device.h"
#include "Rendering/Core/HotReloadIntegration.h"
#include "Rendering/Materials/MaterialBuildContext.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Rendering/ShaderCache/ShaderProgramIndex.h"
#include "Rendering/ShaderGraph/SgGraphFileIO.h"
#include "Logger/CallbackSink.h"
#include "Logger/Logger.h"
#include "TestTempDir.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace GameEngine::Rendering;

namespace
{
namespace fs = std::filesystem;

// Self-cleaning unique temp tree; a fresh cacheRoot per test keeps every
// test's first compile cold regardless of run order.
struct TempTree
{
    fs::path Root;

    explicit TempTree(const char* prefix)
    {
        Root = GameEngine::TestUtils::MakeUniqueTempDirectory(prefix);
        fs::create_directories(Root);
    }
    ~TempTree()
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }
};

void WriteTextFile(const fs::path& p, const char* text)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << text;
}

// Valid as both a vertex and a fragment stage (no stage-specific builtins).
constexpr const char* kMinimalGlsl = "#version 450\nvoid main() { }\n";

ShaderProgramCompileRequest MakeInlineRequest(const fs::path& cacheRoot,
                                              const fs::path& sourcePath,
                                              const std::string& debugName,
                                              const char* source = kMinimalGlsl,
                                              const char* stage = "vs")
{
    ShaderProgramCompileRequest req{};
    req.debugName = debugName;
    req.baseDirectory = sourcePath.parent_path();
    req.cacheRoot = cacheRoot;
    ShaderStageCompileSpec s{};
    s.stage = stage;
    s.sourcePath = sourcePath;
    s.inlineSource = source;
    req.stages.push_back(std::move(s));
    return req;
}

// First compile of a test: skip the whole test when shaderc isn't built in.
#define COMPILE_OR_SKIP(req, result)                                                        \
    do                                                                                      \
    {                                                                                       \
        std::string firstErr;                                                               \
        const bool firstOk = ShaderCompileService::CompileProgramToCache((req), ShaderSourceKind::SpirV, (result),   \
                                                                         &firstErr);        \
        if (!firstOk && firstErr.find("shaderc is not available") != std::string::npos)     \
            GTEST_SKIP() << "shaderc not built into this target";                           \
        ASSERT_TRUE(firstOk) << firstErr;                                                   \
    } while (0)

} // namespace

TEST(ShaderCompileCacheKey, MeshStageCompilesAndCachesAtSpirv16)
{
    constexpr char kMesh[] = R"(
#version 460
#extension GL_EXT_mesh_shader : require
layout(local_size_x = 1) in;
layout(triangles, max_vertices = 3, max_primitives = 1) out;
void main()
{
    SetMeshOutputsEXT(0, 0);
}
)";
    TempTree tree("ge_cachekey_mesh");
    auto req = MakeInlineRequest(tree.Root / "Cache", tree.Root / "probe.mesh.glsl", "MeshStage", kMesh, "ms");
    req.Target.Spirv = SpirvTarget::Spirv_1_5;
    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(req, first);
    const auto& bytes = first.stageBytes.at("ms");
    ASSERT_GE(bytes.size(), 2 * sizeof(uint32_t));
    uint32_t version = 0;
    std::memcpy(&version, bytes.data() + sizeof(uint32_t), sizeof(version));
    EXPECT_EQ(version, 0x00010600u);
    EXPECT_TRUE(first.meta.Stages.contains("ms"));

    const auto compiles = ShaderCompileService::GetTotalCompilations();
    ShaderProgramCompileResult second{};
    std::string error;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, second, &error)) << error;
    EXPECT_EQ(second.stageBytes.at("ms"), bytes);
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), compiles);
}

TEST(ShaderCompileCacheKey, DebugNameStaysOutOfKey)
{
    TempTree tree("ge_cachekey_debugname");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.vert";

    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, src, "material_041_69"), resA);

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, src, "material_041_70"), ShaderSourceKind::SpirV, resB, &err))
        << err;

    EXPECT_EQ(resA.outputDir, resB.outputDir)
        << "requests differing only in debugName must share a cache entry";
    EXPECT_EQ(resA.shaderPkgPath, resB.shaderPkgPath);
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst)
        << "second request must be a cache HIT, not a recompile";
    EXPECT_FALSE(resB.stageBytes.at("vs").empty());
}

// The far form's bake keys its shader with ComputeProgramKey, and a compile names its cache folder with
// the same key: the two never part ways.
TEST(ShaderCompileCacheKey, ComputeProgramKeyIsTheCacheFolderName)
{
    TempTree tree("ge_cachekey_folder");
    const fs::path cache = tree.Root / "Cache";
    const fs::path include = tree.Root / "Includes" / "probe_include.glsl";
    WriteTextFile(include, "float ProbeValue() { return 1.0; }\n");
    ShaderProgramCompileRequest req = MakeInlineRequest(
        cache, tree.Root / "probe.frag", "probe",
        "#version 450\n#include \"Includes/probe_include.glsl\"\nlayout(location = 0) out vec4 o;\n"
        "void main() { o = vec4(ProbeValue()); }\n",
        "fs");
    req.stages[0].defines = {"GE_PROBE_DEFINE"};

    ShaderProgramCompileResult result{};
    COMPILE_OR_SKIP(req, result);
    std::string key;
    std::string err;
    ASSERT_TRUE(ShaderCompileService::ComputeProgramKey(req, key, &err)) << err;
    EXPECT_EQ(result.outputDir.filename().string(), key);
    EXPECT_EQ(key.size(), 16u) << key;
    EXPECT_EQ(key.find_first_not_of("0123456789abcdef"), std::string::npos) << "the key is lower-case hex: " << key;

    req.stages[0].defines = {"GE_OTHER_DEFINE"};
    std::string otherKey;
    ASSERT_TRUE(ShaderCompileService::ComputeProgramKey(req, otherKey, &err)) << err;
    EXPECT_NE(otherKey, key) << "a define is a compile input";
}

TEST(ShaderCompileCacheKey, SourceFileNameStaysOutOfKey)
{
    // The per-material composed-adapter scheme emits per-material FILE NAMES in
    // one shared directory; identical composed bytes must dedupe across them.
    TempTree tree("ge_cachekey_srcname");
    const fs::path cache = tree.Root / "Cache";

    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, tree.Root / "matA_composed.vert", "probe"), resA);

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, tree.Root / "matB_composed.vert", "probe"), ShaderSourceKind::SpirV, resB, &err))
        << err;

    EXPECT_EQ(resA.outputDir, resB.outputDir)
        << "same directory + same source bytes: the file name must not split the key";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst);
}

TEST(ShaderCompileCacheKey, SourceDirectoryStaysOutOfKey)
{
    // A source's directory is WHERE it sits, not what it compiles to. Keying it
    // would give every relocated content tree a cold cache — the cooked-cache
    // ship path depends on this staying out.
    TempTree tree("ge_cachekey_srcdir");
    const fs::path cache = tree.Root / "Cache";

    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, tree.Root / "DirA" / "probe.vert", "probe"), resA);

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, tree.Root / "DirB" / "probe.vert", "probe"), ShaderSourceKind::SpirV, resB, &err))
        << err;

    EXPECT_EQ(resA.outputDir, resB.outputDir)
        << "identical source under a different directory must address the same cache entry";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst)
        << "the relocated request must HIT, not recompile";
}

TEST(ShaderCompileCacheKey, IncludeDirsStayOutOfKey)
{
    // Include roots were only ever a proxy for "which files the #includes
    // resolve to"; the key folds that closure's CONTENT directly, so the roots
    // themselves are machine-specific noise.
    TempTree tree("ge_cachekey_incdirs");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.vert";

    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, src, "probe"), resA);

    auto reqB = MakeInlineRequest(cache, src, "probe");
    reqB.includeDirs = {tree.Root / "ExtraIncludes"};
    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(reqB, ShaderSourceKind::SpirV, resB, &err)) << err;

    EXPECT_EQ(resA.outputDir, resB.outputDir)
        << "an include root that changes no resolved content changes no key";
}

TEST(ShaderCompileCacheKey, SameIncludeSpellingDifferentRootContentIsADifferentKey)
{
    // The discrimination the absolute include literal used to provide, now
    // carried by content: byte-identical source, the same relative #include
    // spelling, two roots holding different files under that spelling.
    TempTree tree("ge_cachekey_rootcontent");
    const fs::path cache = tree.Root / "Cache";
    const fs::path rootA = tree.Root / "RootA";
    const fs::path rootB = tree.Root / "RootB";
    WriteTextFile(rootA / "Surfaces" / "dup.glsl", "// origin A\n");
    WriteTextFile(rootB / "Surfaces" / "dup.glsl", "// origin B\n");

    const char* src = "#version 450\n#include \"Surfaces/dup.glsl\"\nvoid main() { }\n";

    auto reqA = MakeInlineRequest(cache, tree.Root / "probe.vert", "probe", src);
    reqA.includeDirs = {rootA};
    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(reqA, resA);

    auto reqB = MakeInlineRequest(cache, tree.Root / "probe.vert", "probe", src);
    reqB.includeDirs = {rootB};
    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(reqB, ShaderSourceKind::SpirV, resB, &err)) << err;

    EXPECT_NE(resA.outputDir, resB.outputDir)
        << "same-named shaders from different origins must never collide in .Cache/Shaders";
}

TEST(ShaderCompileCacheKey, CookedTreeRelocatesAndStillHitsWithoutACompiler)
{
    // The ship path end to end: cook a program whose source pulls an #include
    // through a search root, move the WHOLE tree (sources, include root and
    // cache) to a second directory, then resolve it there with no compiler.
    TempTree treeA("ge_cachekey_relocate_a");
    TempTree treeB("ge_cachekey_relocate_b");

    const char* src = "#version 450\n#include \"Includes/probe_shared.glsl\"\nvoid main() { }\n";
    WriteTextFile(treeA.Root / "Shaders" / "Includes" / "probe_shared.glsl", "// shared\n");

    auto reqA = MakeInlineRequest(treeA.Root / "Cache", treeA.Root / "Shaders" / "probe.vert",
                                  "relocatable", src);
    reqA.includeDirs = {treeA.Root / "Shaders"};
    ShaderProgramCompileResult cooked{};
    COMPILE_OR_SKIP(reqA, cooked);

    std::error_code ec;
    fs::copy(treeA.Root, treeB.Root, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    ASSERT_FALSE(ec) << ec.message();
    fs::remove_all(treeA.Root, ec);

    struct CompilerOff
    {
        CompilerOff() { ShaderCompileService::SetCompilerAvailable(false); }
        ~CompilerOff() { ShaderCompileService::SetCompilerAvailable(true); }
    } compilerOff;

    auto reqB = MakeInlineRequest(treeB.Root / "Cache", treeB.Root / "Shaders" / "probe.vert",
                                  "relocatable", src);
    reqB.includeDirs = {treeB.Root / "Shaders"};
    ShaderProgramCompileResult hit{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(reqB, ShaderSourceKind::SpirV, hit, &err))
        << "a cooked cache must hit after the content tree moves: " << err;
    EXPECT_EQ(hit.outputDir.filename(), cooked.outputDir.filename())
        << "the key must be identical either side of the move";
    EXPECT_FALSE(hit.stageBytes.empty());
}

TEST(ShaderCompileCacheKey, CookedEntryServesARuntimeWithNoCompiler)
{
    // The shaderc-less runtime contract: a cooked entry must be served without
    // a compiler, and a genuine miss must name the key that was expected.
    TempTree tree("ge_cachekey_cookonly");
    const fs::path cache = tree.Root / "Cache";

    ShaderProgramCompileResult cooked{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, tree.Root / "probe.vert", "cooked"), cooked);

    struct CompilerOff
    {
        CompilerOff() { ShaderCompileService::SetCompilerAvailable(false); }
        ~CompilerOff() { ShaderCompileService::SetCompilerAvailable(true); }
    } compilerOff;
    ASSERT_FALSE(ShaderCompileService::IsCompilerAvailable());

    ShaderProgramCompileResult hit{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, tree.Root / "probe.vert", "cooked"), ShaderSourceKind::SpirV, hit, &err))
        << err;
    EXPECT_EQ(hit.outputDir, cooked.outputDir);
    EXPECT_FALSE(hit.stageBytes.empty()) << "a cook-only hit must carry the SPIR-V";

    ShaderProgramCompileResult miss{};
    std::string missErr;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, tree.Root / "probe.vert", "uncooked",
                          "#version 450\nvoid main() { gl_Position = vec4(1.0); }\n"), ShaderSourceKind::SpirV,
        miss, &missErr));
    EXPECT_NE(missErr.find(miss.shaderPkgPath.string()), std::string::npos)
        << "a cook-only miss must name the cache entry it expected: " << missErr;
    EXPECT_NE(missErr.find("Cook"), std::string::npos)
        << "a cook-only miss must say how to fix it: " << missErr;
}

// A cook-only miss lists each stage with its file name and its defines, so that it can be compared with a cook.
TEST(ShaderCompileCacheKey, ACookOnlyMissListsEachStageWithItsDefines)
{
    TempTree tree("ge_cachekey_miss_stages");
    ShaderProgramCompileRequest request =
        MakeInlineRequest(tree.Root / "Cache", tree.Root / "probe.vert", "uncooked", kMinimalGlsl, "vs");
    request.stages[0].defines = {"A", "B"};
    ShaderStageCompileSpec fragment{};
    fragment.stage = "fs";
    fragment.sourcePath = tree.Root / "probe.frag";
    fragment.inlineSource = kMinimalGlsl;
    request.stages.push_back(std::move(fragment));

    struct CompilerOff
    {
        CompilerOff() { ShaderCompileService::SetCompilerAvailable(false); }
        ~CompilerOff() { ShaderCompileService::SetCompilerAvailable(true); }
    } compilerOff;
    ShaderProgramCompileResult miss{};
    std::string missErr;
    ASSERT_FALSE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, miss, &missErr));
    EXPECT_NE(missErr.find("'uncooked' (vs:probe.vert [defines: A B], fs:probe.frag [defines:])"), std::string::npos)
        << missErr;
}

TEST(ShaderCompileCacheKey, StageStaysInKey)
{
    TempTree tree("ge_cachekey_stage");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.glsl";

    ShaderProgramCompileResult resVs{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, src, "probe", kMinimalGlsl, "vs"), resVs);

    ShaderProgramCompileResult resFs{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, src, "probe", kMinimalGlsl, "fs"), ShaderSourceKind::SpirV, resFs, &err))
        << err;

    EXPECT_NE(resVs.outputDir, resFs.outputDir);
}

TEST(ShaderCompileCacheKey, DefinesStayInKey)
{
    TempTree tree("ge_cachekey_defines");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.vert";

    auto reqA = MakeInlineRequest(cache, src, "probe");
    reqA.stages[0].defines = {"FOO=1"};
    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(reqA, resA);

    auto reqB = MakeInlineRequest(cache, src, "probe");
    reqB.stages[0].defines = {"FOO=2"};
    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(reqB, ShaderSourceKind::SpirV, resB, &err)) << err;

    EXPECT_NE(resA.outputDir, resB.outputDir);
}

// A define written NAME=VALUE defines NAME with that value, as on a compiler command line.
TEST(ShaderCompileDefines, NameEqualsValueDefinesTheNameWithTheValue)
{
    TempTree tree("ge_define_value");
    auto req = MakeInlineRequest(tree.Root / "Cache", tree.Root / "probe.vert", "probe",
                                 "#version 450\n"
                                 "#if !defined(FOO) || FOO != 3\n"
                                 "#error FOO is not defined as 3\n"
                                 "#endif\n"
                                 "void main() { }\n");
    req.stages[0].defines = {"FOO=3"};
    ShaderProgramCompileResult result{};
    COMPILE_OR_SKIP(req, result);
}

TEST(ShaderCompileCacheKey, EntryPointStaysInKey)
{
    // HLSL is the only language where the entry point is caller-chosen (GLSL
    // is always 'main'); same source, two entries -> two cache entries.
    TempTree tree("ge_cachekey_entry");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.hlsl";
    const char* hlsl =
        "float4 EntryA() : SV_Position { return float4(0, 0, 0, 1); }\n"
        "float4 EntryB() : SV_Position { return float4(0, 0, 0, 1); }\n";

    auto reqA = MakeInlineRequest(cache, src, "probe", hlsl);
    reqA.stages[0].entryPoint = "EntryA";
    ShaderProgramCompileResult resA{};
    COMPILE_OR_SKIP(reqA, resA);

    auto reqB = MakeInlineRequest(cache, src, "probe", hlsl);
    reqB.stages[0].entryPoint = "EntryB";
    ShaderProgramCompileResult resB{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(reqB, ShaderSourceKind::SpirV, resB, &err)) << err;

    EXPECT_NE(resA.outputDir, resB.outputDir);
}

namespace
{
// Save/set/restore an environment variable so lane-flag tests can't leak into
// each other (or inherit ambient state from the invoking shell).
class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, const char* value) : m_Name(name)
    {
        if (const char* old = std::getenv(name))
        {
            m_Old = old;
            m_HadOld = true;
        }
        Set(value);
    }
    ~ScopedEnvVar() { Set(m_HadOld ? m_Old.c_str() : ""); }

private:
    void Set(const char* value)
    {
#ifdef _WIN32
        _putenv_s(m_Name, value); // empty value deletes; updates CRT + Win32 env
#else
        if (value && value[0])
            setenv(m_Name, value, 1);
        else
            unsetenv(m_Name);
#endif
    }
    const char* m_Name;
    std::string m_Old;
    bool m_HadOld = false;
};

bool SlangcConfigured()
{
    const char* p = std::getenv("GE_SLANGC");
    return p && p[0];
}

// Valid Slang compute source importing a module — exercises the depfile ->
// include-hash revalidation path.
constexpr const char* kProbeModuleV1 =
    "module ge_probe_mod;\n"
    "public float GE_ProbeValue() { return 1.0; }\n";
constexpr const char* kProbeModuleV2 =
    "module ge_probe_mod;\n"
    "public float GE_ProbeValue() { return 2.0; }\n";
constexpr const char* kProbeMainSlang =
    "import ge_probe_mod;\n"
    "struct PC { uint count; }\n"
    "[[vk::push_constant]] PC pc;\n"
    "[[vk::binding(0, 0)]] RWStructuredBuffer<float> outBuf;\n"
    "[shader(\"compute\")]\n"
    "[numthreads(64, 1, 1)]\n"
    "void main(uint3 tid : SV_DispatchThreadID)\n"
    "{\n"
    "    if (tid.x >= pc.count) return;\n"
    "    outBuf[tid.x] = GE_ProbeValue();\n"
    "}\n";

} // namespace

TEST(SlangCompileLane, LaneOffRejectsSlangStageBeforeAnyCacheProbe)
{
    ScopedEnvVar lane("GE_SHADER_SLANG_LANE", "0");
    TempTree tree("ge_slang_off");
    const fs::path cache = tree.Root / "Cache";

    const uint64_t before = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult res{};
    std::string err;
    const bool ok = ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, tree.Root / "probe.slang", "probe", kProbeMainSlang, "cs"), ShaderSourceKind::SpirV, res,
        &err);

    EXPECT_FALSE(ok) << ".slang stages must hard-error when the lane flag is off";
    EXPECT_NE(err.find("GE_SHADER_SLANG_LANE"), std::string::npos)
        << "the rejection must tell the author how to enable the lane, got: " << err;
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), before);
}

TEST(SlangCompileLane, GlslKeyIndependentOfLaneFlag)
{
    // Turning the lane ON must not perturb GLSL cache keys: the same .vert
    // request must HIT the entry a flag-off compile wrote.
    TempTree tree("ge_slang_glsl_inert");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.vert";

    ShaderProgramCompileResult resOff{};
    {
        ScopedEnvVar lane("GE_SHADER_SLANG_LANE", "0");
        COMPILE_OR_SKIP(MakeInlineRequest(cache, src, "probe"), resOff);
    }
    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult resOn{};
    {
        ScopedEnvVar lane("GE_SHADER_SLANG_LANE", "1");
        std::string err;
        ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
            MakeInlineRequest(cache, src, "probe"), ShaderSourceKind::SpirV, resOn, &err))
            << err;
    }

    EXPECT_EQ(resOff.outputDir, resOn.outputDir)
        << "the lane flag must not enter glsl/hlsl cache keys";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst)
        << "flag-on GLSL request must HIT the flag-off cache entry";
}

TEST(SlangCompileLane, SlangKeyNeverAliasesGlslKey)
{
    // The no-alias guarantee behind the lane discriminator: byte-identical
    // source under identical dirs/stage must key differently per language.
    if (!ShaderCompileService::IsSlangLaneEnabled() && !SlangcConfigured())
        GTEST_SKIP() << "Slang compiler unavailable in this build";

    TempTree tree("ge_slang_noalias");
    const fs::path cache = tree.Root / "Cache";

    ShaderProgramCompileResult resGlsl{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, tree.Root / "probe.vert", "probe"), resGlsl);

    const uint64_t afterGlsl = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult resSlang{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, tree.Root / "probe.slang", "probe", kMinimalGlsl, "vs"), ShaderSourceKind::SpirV,
        resSlang, &err))
        << err;

    EXPECT_NE(resGlsl.outputDir, resSlang.outputDir)
        << "identical bytes must never share a cache entry across compiler lanes";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterGlsl + 1)
        << "the .slang request must be a real Slang compile, not a cross-lane cache HIT";
    EXPECT_FALSE(resSlang.stageBytes.at("vs").empty());
}

TEST(SlangCompileLane, CompilesEndToEndAndRevalidatesModuleImports)
{
    if (!ShaderCompileService::IsSlangLaneEnabled() && !SlangcConfigured())
        GTEST_SKIP() << "Slang compiler unavailable in this build";

    TempTree tree("ge_slang_e2e");
    const fs::path cache = tree.Root / "Cache";
    const fs::path modPath = tree.Root / "ge_probe_mod.slang";
    const fs::path mainPath = tree.Root / "probe_main.slang";
    WriteTextFile(modPath, kProbeModuleV1);
    WriteTextFile(mainPath, kProbeMainSlang);

    ShaderProgramCompileRequest req{};
    req.debugName = "slang_e2e";
    req.baseDirectory = tree.Root;
    req.cacheRoot = cache;
    ShaderStageCompileSpec spec{};
    spec.stage = "cs";
    spec.sourcePath = mainPath;
    req.stages.push_back(std::move(spec));

    ShaderProgramCompileResult res{};
    COMPILE_OR_SKIP(req, res);
    ASSERT_FALSE(res.stageBytes.at("cs").empty());
    EXPECT_FALSE(res.meta.Sets.empty()) << "reflection must see the storage buffer";
    ASSERT_TRUE(res.cacheInfoJson.has_value());
    EXPECT_NE(res.cacheInfoJson->find("ge_probe_mod"), std::string::npos)
        << "imported module must be recorded for revalidation, got: " << *res.cacheInfoJson;

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult resHit{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, resHit, &err)) << err;
    EXPECT_EQ(resHit.outputDir, res.outputDir);
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst);

    WriteTextFile(modPath, kProbeModuleV2);
    std::error_code ec;
    fs::last_write_time(modPath, fs::file_time_type::clock::now() + std::chrono::seconds(2), ec);
    NotifyShaderSourcesChanged();

    ShaderProgramCompileResult resStale{};
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, resStale, &err)) << err;
    EXPECT_EQ(resStale.outputDir, res.outputDir) << "module edits must not change the key";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst + 1)
        << "an imported-module edit must force a recompile, not serve stale SPIR-V";
}

TEST(SlangCompileLane, EmbeddedCompilesWithoutEnvVars)
{
    ScopedEnvVar lane("GE_SHADER_SLANG_LANE", "");
    ScopedEnvVar cli("GE_SLANGC", "");
    if (!ShaderCompileService::IsSlangLaneEnabled())
        GTEST_SKIP() << "Embedded libslang not linked in this build";

    constexpr const char* kCompute =
        "struct PC { uint count; };\n"
        "[[vk::push_constant]] PC pc;\n"
        "[[vk::binding(0, 0)]] RWStructuredBuffer<float> buf;\n"
        "[shader(\"compute\")]\n"
        "[numthreads(8, 1, 1)]\n"
        "void main(uint3 tid : SV_DispatchThreadID) {\n"
        "    if (tid.x < pc.count) buf[tid.x] = float(tid.x);\n"
        "}\n";

    TempTree tree("ge_slang_embedded");
    ShaderProgramCompileResult res{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(tree.Root / "Cache", tree.Root / "emb.slang", "emb", kCompute, "cs"),
        ShaderSourceKind::SpirV, res, &err))
        << err;
    EXPECT_FALSE(res.stageBytes.at("cs").empty());
    EXPECT_FALSE(res.meta.Sets.empty());
    EXPECT_FALSE(res.meta.PushConstants.empty());
}

TEST(SlangCompileLane, MultiEntryPointSingleFileCompilesVertexAndFragment)
{
    if (!ShaderCompileService::IsSlangLaneEnabled())
        GTEST_SKIP() << "Slang compiler unavailable in this build";

    constexpr const char* kMulti =
        "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
        "[shader(\"vertex\")]\n"
        "VSOut vertMain(uint vid : SV_VertexID) {\n"
        "    VSOut o;\n"
        "    float2 p = float2((vid << 1) & 2, vid & 2);\n"
        "    o.uv = p;\n"
        "    o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0);\n"
        "    return o;\n"
        "}\n"
        "[shader(\"fragment\")]\n"
        "float4 fragMain(VSOut i) : SV_Target0 {\n"
        "    return float4(i.uv, 0.0, 1.0);\n"
        "}\n";

    TempTree tree("ge_slang_multi");
    const fs::path src = tree.Root / "quad.slang";
    WriteTextFile(src, kMulti);

    ShaderProgramCompileRequest req{};
    req.debugName = "slang_multi";
    req.baseDirectory = tree.Root;
    req.cacheRoot = tree.Root / "Cache";

    ShaderStageCompileSpec vs{};
    vs.stage = "vs";
    vs.sourcePath = src;
    vs.entryPoint = "vertMain";
    req.stages.push_back(vs);

    ShaderStageCompileSpec fs{};
    fs.stage = "fs";
    fs.sourcePath = src;
    fs.entryPoint = "fragMain";
    req.stages.push_back(fs);

    ShaderProgramCompileResult res{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, res, &err))
        << err;
    EXPECT_FALSE(res.stageBytes.at("vs").empty());
    EXPECT_FALSE(res.stageBytes.at("fs").empty());
}

TEST(SlangCompileLane, MeshStageCompilesAtSpirv16)
{
    if (!ShaderCompileService::IsSlangLaneEnabled())
        GTEST_SKIP() << "Slang compiler unavailable in this build";

    constexpr const char* kSlangMesh =
        "struct VOut { float4 pos : SV_Position; };\n"
        "[shader(\"mesh\")]\n"
        "[outputtopology(\"triangle\")]\n"
        "[numthreads(1, 1, 1)]\n"
        "void meshMain(out vertices VOut verts[3], out indices uint3 tris[1]) {\n"
        "    SetMeshOutputCounts(3, 1);\n"
        "    verts[0].pos = float4(0.0, 0.5, 0.0, 1.0);\n"
        "    verts[1].pos = float4(-0.5, -0.5, 0.0, 1.0);\n"
        "    verts[2].pos = float4(0.5, -0.5, 0.0, 1.0);\n"
        "    tris[0] = uint3(0, 1, 2);\n"
        "}\n";

    TempTree tree("ge_slang_mesh");
    ShaderProgramCompileRequest req =
        MakeInlineRequest(tree.Root / "Cache", tree.Root / "tri.slang", "slang_mesh", kSlangMesh, "ms");
    req.stages[0].entryPoint = "meshMain";
    req.Target.Spirv = SpirvTarget::Spirv_1_6;

    ShaderProgramCompileResult res{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, res, &err))
        << err;
    EXPECT_FALSE(res.stageBytes.at("ms").empty());
}

TEST(SlangCompileLane, ConcurrentCompilesAreThreadSafe)
{
    if (!ShaderCompileService::IsSlangLaneEnabled())
        GTEST_SKIP() << "Slang compiler unavailable in this build";

    TempTree tree("ge_slang_threads");
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
    {
        threads.emplace_back([&, t]() {
            const std::string src =
                "[[vk::binding(0, 0)]] RWStructuredBuffer<uint> outBuf;\n"
                "[shader(\"compute\")]\n"
                "[numthreads(8, 1, 1)]\n"
                "void main(uint3 tid : SV_DispatchThreadID) { outBuf[tid.x] = tid.x + " +
                std::to_string(t) + "u; }\n";
            ShaderProgramCompileResult res{};
            std::string err;
            auto req = MakeInlineRequest(
                tree.Root / ("Cache_" + std::to_string(t)),
                tree.Root / ("t" + std::to_string(t) + ".slang"),
                "t" + std::to_string(t), src.c_str(), "cs");
            if (!ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, res, &err) ||
                res.stageBytes.at("cs").empty())
            {
                failures.fetch_add(1);
            }
        });
    }
    for (auto& th : threads)
        th.join();
    EXPECT_EQ(failures.load(), 0);
}

TEST(SlangCompileLane, InvalidSourceReportsDiagnostics)
{
    if (!ShaderCompileService::IsSlangLaneEnabled())
        GTEST_SKIP() << "Slang compiler unavailable in this build";

    TempTree tree("ge_slang_bad");
    ShaderProgramCompileResult res{};
    std::string err;
    const bool ok = ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(tree.Root / "Cache", tree.Root / "bad.slang", "bad",
                          "[shader(\"compute\")] void main( { broken", "cs"),
        ShaderSourceKind::SpirV, res, &err);
    EXPECT_FALSE(ok);
    EXPECT_FALSE(err.empty());
}

TEST(ShaderCompileCacheKey, HundredIdenticalMaterialsCompileOnce)
{
    // The motivating regression: 100 materials with byte-identical composed
    // source, differing only in debugName and composed file name (shared
    // directory — the MakeGeneratedAdapterPath shape), must cost ONE compile.
    TempTree tree("ge_cachekey_hundred");
    const fs::path cache = tree.Root / "Cache";
    const fs::path composedDir = tree.Root / "Generated" / "Materials";

    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(
        MakeInlineRequest(cache, composedDir / "material_000_composed.vert", "material_000"),
        first);

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    for (int i = 1; i < 100; ++i)
    {
        const std::string name = "material_" + std::to_string(i);
        ShaderProgramCompileResult res{};
        std::string err;
        ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
            MakeInlineRequest(cache, composedDir / (name + "_composed.vert"), name), ShaderSourceKind::SpirV, res, &err))
            << err;
        ASSERT_EQ(res.outputDir, first.outputDir) << "request " << i;
        ASSERT_FALSE(res.stageBytes.at("vs").empty()) << "request " << i;
    }

    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst)
        << "99 identical follow-up requests must all be cache HITs";
}

// --- Include CONTENT in the key -------------------------------------------
//
// A shader's #include closure is as much a compile input as its top-level bytes:
// a material reaches its surface shader through a substituted-literal
// `#include "<surface>"`, and every engine adapter reaches
// standard_pbr/clustered_lighting/... the same way. Keying only the top-level
// bytes left those edits to a staleness check whose `includeMtime <=
// packageMtime` shortcut mtime-preserving tooling defeats — "save, nothing
// changes on screen", and the hand-wipe-.Cache/Shaders-after-adapter-edits
// discipline that grew around it.
//
// These tests deliberately INVERT the mtime-push discipline the rest of the
// suite uses: they restore the original mtime and keep the byte LENGTH identical,
// so nothing but content differs. Anything that passes is keying on content.

namespace
{
// Two same-length surface bodies whose SPIR-V differs, so a stale serve shows up
// in the compiled BYTES and not merely in a counter.
constexpr const char* kProbeSurfaceV1 = "float GE_Probe() { return 1.0; }\n";
constexpr const char* kProbeSurfaceV2 = "float GE_Probe() { return 2.0; }\n";
static_assert(sizeof(kProbeSurfaceV1) == sizeof(kProbeSurfaceV2),
              "the point of these tests is a SAME-LENGTH rewrite");

constexpr const char* kProbeFragUsingSurface =
    "#version 450\n"
    "#include \"probe_surface.glsl\"\n"
    "layout(location = 0) out vec4 oColor;\n"
    "void main() { oColor = vec4(GE_Probe()); }\n";

// Same-length bodies for the transitively-included helper.
constexpr const char* kProbeBrdfV1 = "float GE_ProbeBrdf() { return 1.0; }\n";
constexpr const char* kProbeBrdfV2 = "float GE_ProbeBrdf() { return 2.0; }\n";
static_assert(sizeof(kProbeBrdfV1) == sizeof(kProbeBrdfV2), "same-length rewrite");

// Overwrite with identical byte length and restore the original mtime — the
// shape mtime-preserving tooling produces (robocopy /COPY:DAT, timestamp-
// restoring syncs) and the shape a same-tick save produces. After the rewrite the
// file is INDISTINGUISHABLE from the original by size or timestamp; only its
// content differs. The edit is then announced, as the editor's file watcher
// announces it: the compile path re-reads no held source until it is.
void RewritePreservingMtimeAndLength(const fs::path& p, const char* newText)
{
    std::error_code ec;
    const auto originalMtime = fs::last_write_time(p, ec);
    ASSERT_FALSE(ec) << "could not read mtime of " << p.string();
    const auto originalSize = fs::file_size(p, ec);
    ASSERT_FALSE(ec) << "could not read size of " << p.string();

    WriteTextFile(p, newText);

    ASSERT_EQ(fs::file_size(p, ec), originalSize)
        << "the rewrite must not change the byte length — that is the whole point";
    fs::last_write_time(p, originalMtime, ec);
    ASSERT_FALSE(ec) << "could not restore mtime of " << p.string();
    ASSERT_EQ(fs::last_write_time(p, ec), originalMtime) << "mtime restore did not stick";
    NotifyShaderSourcesChanged();
}
} // namespace

TEST(ShaderCompileCacheKey, IncludedSurfaceContentEntersKeyDespitePreservedMtime)
{
    TempTree tree("ge_cachekey_surface_content");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.frag";
    const fs::path surface = tree.Root / "probe_surface.glsl";
    WriteTextFile(surface, kProbeSurfaceV1);

    ShaderProgramCompileResult resV1{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, src, "probe", kProbeFragUsingSurface, "fs"), resV1);
    ASSERT_FALSE(resV1.stageBytes.at("fs").empty());

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    RewritePreservingMtimeAndLength(surface, kProbeSurfaceV2);

    ShaderProgramCompileResult resV2{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, src, "probe", kProbeFragUsingSurface, "fs"), ShaderSourceKind::SpirV, resV2, &err))
        << err;

    EXPECT_NE(resV2.outputDir, resV1.outputDir)
        << "the surface's CONTENT is a compile input: an edit must move the key";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst + 1)
        << "an unchanged mtime is not evidence about content — this must recompile";
    EXPECT_NE(resV2.stageBytes.at("fs"), resV1.stageBytes.at("fs"))
        << "the POST-edit surface must be what got compiled, not the pre-edit bytes";
    EXPECT_TRUE(fs::exists(resV1.shaderPkgPath))
        << "the superseded entry is orphaned at its own key, not deleted or overwritten";
}

TEST(ShaderCompileCacheKey, TransitiveAdapterIncludeContentEntersKey)
{
    // The composed-adapter shape the material pipeline actually uses: the
    // top-level source is IN-MEMORY (its logical path names a Generated/ dir that
    // never exists on disk) and reaches engine helpers through `../Includes/...`
    // resolved out of includeDirs — exactly how adapter_forward.glsl reaches
    // clustered_lighting.glsl, which reaches standard_pbr.glsl. An edit two
    // levels down is what used to require hand-wiping .Cache/Shaders.
    TempTree tree("ge_cachekey_transitive_include");
    const fs::path cache = tree.Root / "Cache";
    const fs::path shaderRoot = tree.Root / "Shaders";
    const fs::path adaptersDir = shaderRoot / "Adapters";
    const fs::path includesDir = shaderRoot / "Includes";
    const fs::path brdf = includesDir / "probe_pbr.glsl";

    fs::create_directories(adaptersDir);
    WriteTextFile(includesDir / "probe_lighting.glsl",
                  "#include \"probe_pbr.glsl\"\n"
                  "float GE_ProbeLight() { return GE_ProbeBrdf(); }\n");
    WriteTextFile(brdf, kProbeBrdfV1);

    constexpr const char* kComposedFrag =
        "#version 450\n"
        "#include \"../Includes/probe_lighting.glsl\"\n"
        "layout(location = 0) out vec4 oColor;\n"
        "void main() { oColor = vec4(GE_ProbeLight()); }\n";

    // MaterialBuildService's include-dir order: the shader root, then Adapters,
    // then Includes. `../Includes/probe_lighting.glsl` only resolves against the
    // Adapters root, so this also pins the scan to the includer's real search
    // order rather than a normalized guess.
    auto makeRequest = [&]() {
        auto req = MakeInlineRequest(cache, cache / "Generated" / "Materials" / "probe_composed.frag",
                                     "probe", kComposedFrag, "fs");
        req.includeDirs = {shaderRoot, adaptersDir, includesDir};
        return req;
    };

    ShaderProgramCompileResult resV1{};
    COMPILE_OR_SKIP(makeRequest(), resV1);
    ASSERT_FALSE(resV1.stageBytes.at("fs").empty());

    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    RewritePreservingMtimeAndLength(brdf, kProbeBrdfV2);

    ShaderProgramCompileResult resV2{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(makeRequest(), ShaderSourceKind::SpirV, resV2, &err)) << err;

    EXPECT_NE(resV2.outputDir, resV1.outputDir)
        << "a transitively-included engine helper is a compile input at any depth";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst + 1)
        << "editing an adapter's nested include must recompile without a cache wipe";
    EXPECT_NE(resV2.stageBytes.at("fs"), resV1.stageBytes.at("fs"))
        << "the POST-edit helper must be what got compiled";
}

TEST(ShaderCompileCacheKey, UnchangedIncludeClosureStaysACacheHit)
{
    // No always-recompile regression. Every key build folds the whole closure's
    // content, so the guarantee that matters is that an UNCHANGED closure still
    // hits. Sized like the real adapter_forward chain (~18 files, ~130KB
    // total) and looped so the printed figure is the per-hit key-build cost this
    // scheme adds to every cache hit.
    TempTree tree("ge_cachekey_closure_hit");
    const fs::path cache = tree.Root / "Cache";
    const fs::path includesDir = tree.Root / "Includes";

    constexpr int kChainLength = 18;
    constexpr int kPadLines = 120; // ~7KB/file at ~58 bytes/line, like the real includes
    for (int i = 0; i < kChainLength; ++i)
    {
        std::string text;
        if (i + 1 < kChainLength)
            text += "#include \"probe_chain_" + std::to_string(i + 1) + ".glsl\"\n";
        for (int k = 0; k < kPadLines; ++k)
            text += "// realistic comment padding so the hashed byte count matches\n";
        text += "float GE_Chain" + std::to_string(i) + "(float x) { return x + 1.0; }\n";
        WriteTextFile(includesDir / ("probe_chain_" + std::to_string(i) + ".glsl"), text.c_str());
    }

    const std::string composed =
        "#version 450\n"
        "#include \"probe_chain_0.glsl\"\n"
        "layout(location = 0) out vec4 oColor;\n"
        "void main() { oColor = vec4(GE_Chain0(0.0)); }\n";

    auto makeRequest = [&]() {
        auto req = MakeInlineRequest(cache, tree.Root / "probe.frag", "probe", composed.c_str(), "fs");
        req.includeDirs = {includesDir};
        return req;
    };

    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(makeRequest(), first);
    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    constexpr int kHits = 100;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kHits; ++i)
    {
        ShaderProgramCompileResult hit{};
        std::string err;
        ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(makeRequest(), ShaderSourceKind::SpirV, hit, &err)) << err;
        ASSERT_EQ(hit.outputDir, first.outputDir) << "hit " << i;
        ASSERT_FALSE(hit.stageBytes.at("fs").empty()) << "hit " << i;
    }
    const double totalMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst)
        << "an unchanged include closure must stay a cache HIT, not recompile";

    std::cout << "[warm-path] " << kHits << " cache hits over a " << kChainLength
              << "-file include closure: " << totalMs << " ms total, " << (totalMs / kHits)
              << " ms/hit" << std::endl;
}

// An include that the textual scan does not see stays out of the key. The compile records it, and a hit lists
// it and reads it again, so a same-length edit of it recompiles under the same key.
TEST(ShaderCompileCacheKey, AnIncludeTheScanDoesNotSeeIsListedAndRevalidatedOnAHit)
{
    TempTree tree("ge_cachekey_unscanned_include");
    const fs::path cache = tree.Root / "Cache";
    const fs::path unscanned = tree.Root / "probe_unscanned.glsl";
    WriteTextFile(tree.Root / "probe_surface.glsl", kProbeSurfaceV1);
    WriteTextFile(unscanned, kProbeBrdfV1);

    // The compiler's preprocessor reads the comment as a blank. The scan accepts only a space, a tab or a
    // carriage return between `#` and `include`.
    constexpr const char* kFrag = "#version 450\n"
                                  "#include \"probe_surface.glsl\"\n"
                                  "#/**/include \"probe_unscanned.glsl\"\n"
                                  "layout(location = 0) out vec4 oColor;\n"
                                  "void main() { oColor = vec4(GE_Probe() + GE_ProbeBrdf()); }\n";
    const ShaderProgramCompileRequest request = MakeInlineRequest(cache, tree.Root / "probe.frag", "probe", kFrag, "fs");

    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(request, first);
    ASSERT_EQ(first.includeClosurePaths.size(), 2u);
    EXPECT_EQ(fs::path(first.includeClosurePaths[1]).filename().string(), "probe_unscanned.glsl");
    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult hit{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, hit, &err)) << err;
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst) << "an unchanged program must hit";
    EXPECT_EQ(hit.includeClosurePaths, first.includeClosurePaths) << "the hit did not list the unscanned include";

    RewritePreservingMtimeAndLength(unscanned, kProbeBrdfV2);
    ShaderProgramCompileResult edited{};
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, edited, &err)) << err;
    EXPECT_EQ(edited.outputDir, first.outputDir) << "the unscanned include entered the key";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst + 1)
        << "the hit served a program built from the unscanned include before its edit";
}

// A failed compile names its defines in order, joined by ", ", so that they can be compared with a cook's.
TEST(ShaderCompileCacheKey, AFailedCompileNamesItsDefines)
{
    if (!ShaderCompileService::IsCompilerAvailable())
        GTEST_SKIP() << "no shader compiler in this target";
    TempTree tree("ge_cachekey_failed_defines");
    ShaderProgramCompileRequest request = MakeInlineRequest(tree.Root / "Cache", tree.Root / "probe.vert", "probe",
                                                            "#version 450\nvoid main() { GE_Undefined(); }\n");
    request.stages[0].defines = {"GE_FIRST=1", "", "GE_THIRD"};

    ShaderProgramCompileResult result{};
    std::string err;
    ASSERT_FALSE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, result, &err));
    EXPECT_NE(err.find("\nDefines: GE_FIRST=1, , GE_THIRD\n"), std::string::npos) << err;
}

namespace
{
// The error lines that a log sink receives while it is registered.
struct CapturedErrors
{
    std::mutex Mutex;
    std::vector<std::string> Lines;
};
} // namespace

// An include that resolves nowhere is logged with every path that the compiler searched, in search order.
TEST(ShaderCompileCacheKey, AnUnresolvedIncludeLogsEverySearchedPath)
{
    TempTree tree("ge_cachekey_unresolved_include");
    const fs::path rootA = tree.Root / "RootA";
    const fs::path rootB = tree.Root / "RootB";
    auto request = MakeInlineRequest(tree.Root / "Cache", tree.Root / "probe.vert", "probe",
                                     "#version 450\n#include \"probe_missing.glsl\"\nvoid main() { }\n");
    request.includeDirs = {rootA, rootB};

    Logger::Log::Initialize({});
    auto sink = std::make_unique<Logger::CallbackSink>();
    Logger::CallbackSink* sinkPointer = sink.get();
    auto captured = std::make_shared<CapturedErrors>();
    const std::uint64_t callbackId = sinkPointer->RegisterCallback(
        [captured](const Logger::LogMessage& message)
        {
            std::lock_guard lock(captured->Mutex);
            captured->Lines.emplace_back(message.Message.c_str());
        });
    Logger::Log::AddSink(std::move(sink));

    ShaderProgramCompileResult result{};
    COMPILE_OR_SKIP(request, result);
    Logger::Log::Flush();
    sinkPointer->UnregisterCallback(callbackId);

    const std::string operand = "probe_missing.glsl";
    const std::string searched = "Searched: [" + GameEngine::PathToUtf8(tree.Root / operand) + ", " +
                                 GameEngine::PathToUtf8(rootA / operand) + ", " +
                                 GameEngine::PathToUtf8(rootB / operand) + ", " +
                                 GameEngine::PathToUtf8(tree.Root / operand) + "]";
    std::lock_guard lock(captured->Mutex);
    const bool logged = std::any_of(captured->Lines.begin(), captured->Lines.end(),
                                    [&searched](const std::string& line) { return line.find(searched) != std::string::npos; });
    EXPECT_TRUE(logged) << "no error line holds " << searched;
}

// --- Shared includes are read once ------------------------------------------
//
// A prewarm builds thousands of programs whose closures share the same engine
// headers. Each header is read from disk once per process and served from
// memory to every later key build and compile, until an edit is announced.

namespace
{
// A shared header set and a fragment that needs every one of them: a header the
// compile cannot see leaves its function undefined and fails the compile.
constexpr int kSharedHeaderCount = 4;

void WriteSharedHeaders(const fs::path& dir)
{
    for (int h = 0; h < kSharedHeaderCount; ++h)
    {
        const std::string text = "float GE_Shared" + std::to_string(h) + "() { return " + std::to_string(h) + ".0; }\n";
        WriteTextFile(dir / ("shared_" + std::to_string(h) + ".glsl"), text.c_str());
    }
}

std::string FragUsingSharedHeaders(int variant)
{
    std::string text = "#version 450\n";
    for (int h = 0; h < kSharedHeaderCount; ++h)
        text += "#include \"shared_" + std::to_string(h) + ".glsl\"\n";
    text += "layout(location = 0) out vec4 oColor;\nvoid main() { oColor = vec4(";
    for (int h = 0; h < kSharedHeaderCount; ++h)
        text += "GE_Shared" + std::to_string(h) + "() + ";
    text += std::to_string(variant) + ".0); }\n";
    return text;
}

// A fragment program named `name` at tree/Generated/`name`.frag whose source is `text`, searching
// `includes` for its #include directives.
ShaderProgramCompileRequest SharedHeaderRequest(const fs::path& cache, const fs::path& tree, const fs::path& includes,
                                                const std::string& name, const std::string& text)
{
    auto request = MakeInlineRequest(cache, tree / "Generated" / (name + ".frag"), name, text.c_str(), "fs");
    request.includeDirs = {includes};
    return request;
}
} // namespace

TEST(ShaderCompileCacheKey, ProgramsSharingIncludesReadEachIncludeOnce)
{
    TempTree tree("ge_cachekey_shared_once");
    const fs::path cache = tree.Root / "Cache";
    const fs::path includes = tree.Root / "Includes";
    WriteSharedHeaders(includes);

    const std::string firstText = FragUsingSharedHeaders(0);
    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(SharedHeaderRequest(cache, tree.Root, includes, "shared_0", firstText), first);
    ASSERT_EQ(first.includeClosurePaths.size(), static_cast<size_t>(kSharedHeaderCount));
    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    // With nothing announced, no later program may read a header from disk: once
    // they are gone, only the held bytes can still key and compile the programs.
    std::error_code ec;
    fs::remove_all(includes, ec);
    ASSERT_FALSE(ec) << ec.message();

    constexpr int kPrograms = 8;
    for (int variant = 1; variant < kPrograms; ++variant)
    {
        const std::string text = FragUsingSharedHeaders(variant);
        ShaderProgramCompileResult result{};
        std::string err;
        ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
            SharedHeaderRequest(cache, tree.Root, includes, "shared_" + std::to_string(variant), text),
            ShaderSourceKind::SpirV, result, &err))
            << "program " << variant << " read a shared include from disk again: " << err;
        EXPECT_EQ(result.includeClosurePaths, first.includeClosurePaths) << "program " << variant;
        EXPECT_NE(result.outputDir, first.outputDir) << "each variant is its own program";
    }
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst + kPrograms - 1)
        << "every variant compiled, each from the held includes";
}

TEST(ShaderCompileCacheKey, ConcurrentBuildsSharingIncludesKeyAndCompileAsSequentialOnes)
{
    // The prewarm compiles on every job worker at once, all reaching the same
    // headers through the one source cache. Every concurrent build must succeed
    // and land at the key a sequential build of the same program computes.
    TempTree tree("ge_cachekey_concurrent");
    const fs::path cache = tree.Root / "Cache";
    const fs::path includes = tree.Root / "Includes";
    WriteSharedHeaders(includes);
    NotifyShaderSourcesChanged();

    constexpr int kThreads = 8;
    constexpr int kProgramsPerThread = 4;
    std::vector<std::string> texts;
    for (int i = 0; i < kThreads * kProgramsPerThread; ++i)
        texts.push_back(FragUsingSharedHeaders(i));

    // Shaderc availability, checked once so the threads below need no skip path.
    ShaderProgramCompileResult probe{};
    COMPILE_OR_SKIP(SharedHeaderRequest(cache, tree.Root, includes, "concurrent_0", texts[0]), probe);
    NotifyShaderSourcesChanged();

    std::vector<fs::path> concurrentDirs(texts.size());
    std::vector<std::string> errors(texts.size());
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t)
    {
        threads.emplace_back([&, t]() {
            for (int k = 0; k < kProgramsPerThread; ++k)
            {
                const int i = t * kProgramsPerThread + k;
                ShaderProgramCompileResult result{};
                const ShaderProgramCompileRequest request =
                    SharedHeaderRequest(cache, tree.Root, includes, "concurrent_" + std::to_string(i), texts[i]);
                if (ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, result, &errors[i]))
                    concurrentDirs[i] = result.outputDir;
            }
        });
    }
    for (std::thread& thread : threads)
        thread.join();

    NotifyShaderSourcesChanged();
    for (size_t i = 0; i < texts.size(); ++i)
    {
        ASSERT_FALSE(concurrentDirs[i].empty()) << "concurrent build " << i << " failed: " << errors[i];
        ShaderProgramCompileResult sequential{};
        std::string err;
        const ShaderProgramCompileRequest request =
            SharedHeaderRequest(cache, tree.Root, includes, "concurrent_" + std::to_string(i), texts[i]);
        ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, sequential, &err))
            << err;
        EXPECT_EQ(sequential.outputDir, concurrentDirs[i]) << "build " << i << " keyed differently under concurrency";
        EXPECT_FALSE(sequential.stageBytes.at("fs").empty());
    }
}

TEST(ShaderCompileCacheKey, ACompileOverlappingAnAnnouncementIsReturnedButNotStored)
{
    // The key and the compile both read the held sources, and an edit announced
    // between them can reach the compile but not the key. Such a program is the
    // request's result, but stored, it would later be served to whoever keys the
    // pre-edit bytes. An announcer runs for the whole compile, so announcements
    // land between the key and the end of the compile.
    TempTree tree("ge_cachekey_announced_midcompile");
    const fs::path cache = tree.Root / "Cache";
    const fs::path includes = tree.Root / "Includes";
    WriteSharedHeaders(includes);
    const std::string text = FragUsingSharedHeaders(0);
    auto request = MakeInlineRequest(cache, tree.Root / "Generated" / "announced.frag", "announced", text.c_str(), "fs");
    request.includeDirs = {includes};

    // Shaderc availability, checked on another program so the one below is cold.
    const std::string probeText = FragUsingSharedHeaders(1);
    auto probeRequest =
        MakeInlineRequest(cache, tree.Root / "Generated" / "probe.frag", "probe", probeText.c_str(), "fs");
    probeRequest.includeDirs = {includes};
    ShaderProgramCompileResult probe{};
    COMPILE_OR_SKIP(probeRequest, probe);

    std::atomic<bool> stop{false};
    std::atomic<uint64_t> announcements{0};
    std::thread announcer([&]() {
        while (!stop.load(std::memory_order_acquire))
        {
            NotifyShaderSourcesChanged();
            announcements.fetch_add(1, std::memory_order_acq_rel);
            std::this_thread::yield();
        }
    });
    while (announcements.load(std::memory_order_acquire) == 0)
        std::this_thread::yield();
    const uint64_t announcedBefore = announcements.load(std::memory_order_acquire);
    ShaderProgramCompileResult overlapped{};
    std::string err;
    const bool compiled = ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, overlapped, &err);
    const uint64_t announcedDuring = announcements.load(std::memory_order_acquire) - announcedBefore;
    stop.store(true, std::memory_order_release);
    announcer.join();

    ASSERT_TRUE(compiled) << err;
    ASSERT_GT(announcedDuring, 1u) << "no announcement landed during the compile: this run proves nothing";
    EXPECT_FALSE(overlapped.stageBytes.at("fs").empty()) << "the compiled program was not returned";
    EXPECT_FALSE(fs::exists(overlapped.shaderPkgPath))
        << "a program compiled across an announcement was stored under the key built before it";

    // With nothing announced, the same program is stored under the same key.
    ShaderProgramCompileResult quiet{};
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, quiet, &err)) << err;
    EXPECT_EQ(quiet.outputDir, overlapped.outputDir);
    EXPECT_TRUE(fs::exists(quiet.shaderPkgPath));
}

TEST(ShaderCompileCacheKey, ARewrittenGeneratedSurfaceChangesTheNextKey)
{
    // Generated shader-graph surfaces live under the shader cache root, which no
    // file watcher reports: the writer's own announcement is the only way a
    // rewrite reaches the next key.
    TempTree tree("ge_cachekey_generated_surface");
    const fs::path cache = tree.Root / "Cache";
    const fs::path surface = tree.Root / "Generated" / "graph_surface.glsl";
    fs::create_directories(surface.parent_path());
    ASSERT_TRUE(GameEngine::ShaderGraph::WriteGraphFileTextIfChanged(surface, "float GE_Graph() { return 1.0; }\n"));

    const char* text = "#version 450\n#include \"graph_surface.glsl\"\nlayout(location = 0) out vec4 oColor;\n"
                       "void main() { oColor = vec4(GE_Graph()); }\n";
    auto request = MakeInlineRequest(cache, tree.Root / "Program" / "graph.frag", "graph", text, "fs");
    request.includeDirs = {surface.parent_path()};
    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(request, first);

    ASSERT_TRUE(GameEngine::ShaderGraph::WriteGraphFileTextIfChanged(surface, "float GE_Graph() { return 2.0; }\n"));
    ShaderProgramCompileResult second{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, second, &err)) << err;
    EXPECT_NE(second.outputDir, first.outputDir) << "the rewritten surface was not read: its write was not announced";
}

TEST(ShaderCompileCacheKey, ForeignKeyedEntryIsIgnoredNotServed)
{
    // The key-format bump orphans every pre-change entry rather than migrating
    // it: an entry the current key does not name must be neither served nor a
    // source of error, and must be left alone on disk.
    TempTree tree("ge_cachekey_foreign_entry");
    const fs::path cache = tree.Root / "Cache";
    const fs::path foreign = cache / "0123456789abcdef";
    fs::create_directories(foreign);
    WriteTextFile(foreign / "program.shaderpkg", "not a shader package at all");

    const uint64_t before = ShaderCompileService::GetTotalCompilations();

    ShaderProgramCompileResult res{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, tree.Root / "probe.vert", "probe"), res);

    EXPECT_NE(res.outputDir, foreign) << "a foreign-keyed entry must never be addressed";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), before + 1)
        << "the request must compile its own entry";
    EXPECT_FALSE(res.stageBytes.at("vs").empty());
    EXPECT_TRUE(fs::exists(foreign / "program.shaderpkg"))
        << "orphaned entries are ignored, not swept — no migration or deletion code";
}

TEST(ShaderCompileCacheKey, UnparseablePackageAtCurrentKeyRecompilesCleanly)
{
    // A package that cannot be loaded (truncated write, format change) must fall
    // through to a recompile rather than failing the request.
    TempTree tree("ge_cachekey_corrupt_pkg");
    const fs::path cache = tree.Root / "Cache";
    const fs::path src = tree.Root / "probe.vert";

    ShaderProgramCompileResult first{};
    COMPILE_OR_SKIP(MakeInlineRequest(cache, src, "probe"), first);
    const uint64_t afterFirst = ShaderCompileService::GetTotalCompilations();

    WriteTextFile(first.shaderPkgPath, "truncated garbage");

    ShaderProgramCompileResult again{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(
        MakeInlineRequest(cache, src, "probe"), ShaderSourceKind::SpirV, again, &err))
        << err;

    EXPECT_EQ(again.outputDir, first.outputDir) << "the key is unchanged; only the artifact was";
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), afterFirst + 1)
        << "an unloadable package must recompile, not fail the request";
    EXPECT_FALSE(again.stageBytes.at("vs").empty());
}

namespace
{
std::size_t PackageCount(const fs::path& root)
{
    std::size_t count = 0;
    std::error_code ec;
    if (fs::is_directory(root, ec))
        for (const auto& entry : fs::recursive_directory_iterator(root))
            count += entry.path().filename() == "program.shaderpkg";
    return count;
}
} // namespace

TEST(ShaderCompileCacheKey, ReadOnlyRootServesAHitWithoutWritingAnywhere)
{
    // A packaged game's cooked cache: probed before the writable root, served without a compile,
    // and the writable root stays untouched.
    TempTree tree("ge_cachekey_readonly_hit");
    const fs::path bundle = tree.Root / "Bundle";
    const fs::path user = tree.Root / "User";
    ShaderProgramCompileResult cooked{};
    COMPILE_OR_SKIP(MakeInlineRequest(bundle, tree.Root / "probe.vert", "cooked"), cooked);

    auto request = MakeInlineRequest(user, tree.Root / "probe.vert", "cooked");
    request.readOnlyCacheRoots = {tree.Root / "EmptyBundle", bundle};
    const uint64_t compilesBefore = ShaderCompileService::GetTotalCompilations();
    ShaderProgramCompileResult hit{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, hit, &err)) << err;
    EXPECT_EQ(ShaderCompileService::GetTotalCompilations(), compilesBefore) << "a read-only hit compiled";
    EXPECT_EQ(hit.shaderPkgPath, cooked.shaderPkgPath) << "the hit names the root that served it";
    EXPECT_FALSE(hit.stageBytes.empty());
    EXPECT_FALSE(fs::exists(user)) << "a read-only hit wrote to the writable root";
    EXPECT_FALSE(fs::exists(tree.Root / "EmptyBundle"));
    EXPECT_EQ(PackageCount(bundle), 1u);
}

TEST(ShaderCompileCacheKey, AMissCompilesIntoTheWritableRootAndNeverTheReadOnlyOne)
{
    TempTree tree("ge_cachekey_readonly_miss");
    const fs::path bundle = tree.Root / "Bundle";
    const fs::path user = tree.Root / "User";
    ShaderProgramCompileResult cooked{};
    COMPILE_OR_SKIP(MakeInlineRequest(bundle, tree.Root / "probe.vert", "cooked"), cooked);

    auto request = MakeInlineRequest(user, tree.Root / "probe.vert", "uncooked",
                                     "#version 450\nvoid main() { gl_Position = vec4(1.0); }\n");
    request.readOnlyCacheRoots = {bundle};
    ShaderProgramCompileResult compiled{};
    std::string err;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, compiled, &err)) << err;
    EXPECT_EQ(compiled.outputDir.parent_path(), user);
    EXPECT_TRUE(fs::is_regular_file(compiled.shaderPkgPath));
    EXPECT_EQ(PackageCount(bundle), 1u) << "a miss wrote into the read-only root";
    EXPECT_EQ(PackageCount(user), 1u);

    // Without a compiler the same miss names where the cook should have put it: the first read-only root.
    struct CompilerOff
    {
        CompilerOff() { ShaderCompileService::SetCompilerAvailable(false); }
        ~CompilerOff() { ShaderCompileService::SetCompilerAvailable(true); }
    } compilerOff;
    auto uncooked = MakeInlineRequest(tree.Root / "OtherUser", tree.Root / "probe.vert", "uncooked",
                                      "#version 450\nvoid main() { gl_Position = vec4(2.0); }\n");
    uncooked.readOnlyCacheRoots = {bundle};
    ShaderProgramCompileResult miss{};
    std::string missErr;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(uncooked, ShaderSourceKind::SpirV, miss, &missErr));
    EXPECT_NE(missErr.find((bundle / miss.outputDir.filename() / "program.shaderpkg").string()), std::string::npos)
        << missErr;
}

namespace
{
struct FetchProbe
{
    int Requests = 0;
    std::string Key;
    fs::path Destination;
    CookedProgramFetch Answer = CookedProgramFetch::Pending;
};
FetchProbe g_FetchProbe;

CookedProgramFetch RecordFetch(std::string_view key, const fs::path& destination)
{
    ++g_FetchProbe.Requests;
    g_FetchProbe.Key = std::string(key);
    g_FetchProbe.Destination = destination;
    return g_FetchProbe.Answer;
}

struct CompilerOffWithFetcher
{
    CompilerOffWithFetcher()
    {
        g_FetchProbe = {};
        ShaderCompileService::SetCompilerAvailable(false);
        ShaderCompileService::SetCookedProgramFetcher(&RecordFetch);
    }
    ~CompilerOffWithFetcher()
    {
        ShaderCompileService::SetCookedProgramFetcher(nullptr);
        ShaderCompileService::SetCompilerAvailable(true);
    }
};
} // namespace

TEST(ShaderCompileCacheKey, AMissWithoutACompilerAsksTheFetcherForTheProgramAndReportsItPending)
{
    TempTree tree("ge_cachekey_fetch");
    const fs::path cooked = tree.Root / "Cooked";
    const fs::path user = tree.Root / "User";
    ShaderProgramCompileResult cookedResult{};
    COMPILE_OR_SKIP(MakeInlineRequest(cooked, tree.Root / "probe.vert", "fetched"), cookedResult);

    CompilerOffWithFetcher fetcher;
    const auto request = MakeInlineRequest(user, tree.Root / "probe.vert", "fetched");
    ShaderProgramCompileResult pending{};
    std::string err;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, pending, &err));
    EXPECT_TRUE(pending.pending) << err;
    EXPECT_EQ(g_FetchProbe.Requests, 1);
    EXPECT_EQ(g_FetchProbe.Key, cookedResult.outputDir.filename().string()) << "the fetcher gets the cache key";
    EXPECT_EQ(g_FetchProbe.Destination, user / g_FetchProbe.Key / "program.shaderpkg")
        << "the program lands under the writable root, where the next probe looks";

    // The program lands: the next request is served from it without a compile.
    fs::create_directories(g_FetchProbe.Destination.parent_path());
    fs::copy_file(cookedResult.shaderPkgPath, g_FetchProbe.Destination);
    ShaderProgramCompileResult served{};
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::SpirV, served, &err)) << err;
    EXPECT_FALSE(served.pending);
    EXPECT_FALSE(served.stageBytes.empty());
    EXPECT_EQ(g_FetchProbe.Requests, 1) << "a hit asks the fetcher for nothing";

    // A program the server does not have is the miss error, not pending.
    g_FetchProbe.Answer = CookedProgramFetch::Unavailable;
    auto unknown = MakeInlineRequest(tree.Root / "Other", tree.Root / "probe.vert", "unknown",
                                     "#version 450\nvoid main() { gl_Position = vec4(3.0); }\n");
    ShaderProgramCompileResult missing{};
    std::string missingErr;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(unknown, ShaderSourceKind::SpirV, missing, &missingErr));
    EXPECT_FALSE(missing.pending);
    EXPECT_NE(missingErr.find("no cooked program"), std::string::npos) << missingErr;
}

namespace
{
struct DeferredProbe
{
    int Requests = 0;
    DeferredProgramCompile Program;
    DeferredCompileStart Answer = DeferredCompileStart::Pending;
};
DeferredProbe g_DeferredProbe;

DeferredCompileStart RecordDeferredCompile(const DeferredProgramCompile& program, std::string& outError)
{
    ++g_DeferredProbe.Requests;
    g_DeferredProbe.Program = program;
    if (g_DeferredProbe.Answer == DeferredCompileStart::Failed)
        outError = "ERROR: probe.frag:2: 'undeclared' : undeclared identifier";
    return g_DeferredProbe.Answer;
}

// A web page that compiles its own shaders: no compiler in process, a fetcher, and a deferred compiler.
struct CompilerOffWithDeferredCompiler
{
    CompilerOffWithDeferredCompiler()
    {
        g_DeferredProbe = {};
        ShaderCompileService::SetDeferredCompiler(&RecordDeferredCompile);
    }
    ~CompilerOffWithDeferredCompiler() { ShaderCompileService::SetDeferredCompiler(nullptr); }
    CompilerOffWithFetcher Fetcher;
};
} // namespace

// A fragment stage of `tree` that includes Includes/probe_color.glsl, cached under `cacheRoot`.
ShaderProgramCompileRequest MakeIncludingFragmentRequest(const TempTree& tree, const fs::path& cacheRoot)
{
    auto request = MakeInlineRequest(cacheRoot, tree.Root / "probe.frag", "deferred",
                                     "#version 450\n#include \"probe_color.glsl\"\n"
                                     "layout(location = 0) out vec4 color;\nvoid main() { color = ProbeColor(); }\n",
                                     "fs");
    request.includeDirs = {tree.Root / "Includes"};
    return request;
}

TEST(ShaderCompileCacheKey, AMissWithADeferredCompilerCompilesInTheBackgroundAndTheNextProbeServesTheResult)
{
    TempTree tree("ge_cachekey_deferred");
    fs::create_directories(tree.Root / "Includes");
    std::ofstream(tree.Root / "Includes" / "probe_color.glsl") << "vec4 ProbeColor() { return vec4(0.25); }\n";
    // The browser compiler's output for the stage: this process's SPIR-V for it.
    ShaderProgramCompileResult reference{};
    COMPILE_OR_SKIP(MakeIncludingFragmentRequest(tree, tree.Root / "Reference"), reference);
    const std::vector<uint8_t>& spirv = reference.stageBytes.at("fs");

    CompilerOffWithDeferredCompiler deferred;
    const auto request = MakeIncludingFragmentRequest(tree, tree.Root / "User");
    ShaderProgramCompileResult pending{};
    std::string err;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::Wgsl, pending, &err));
    EXPECT_TRUE(pending.pending) << err;
    ASSERT_EQ(g_DeferredProbe.Requests, 1);
    EXPECT_EQ(g_FetchProbe.Requests, 0) << "a program no index names is not fetched";
    const DeferredProgramCompile& program = g_DeferredProbe.Program;
    EXPECT_EQ(program.Key, reference.outputDir.filename().string());
    EXPECT_EQ(program.ShaderPkgPath, tree.Root / "User" / program.Key / "program.shaderpkg");
    ASSERT_EQ(program.Stages.size(), 1u);
    EXPECT_EQ(program.Stages[0].Stage, "fs");
    const std::string& stageRequest = program.Stages[0].RequestJson;
    EXPECT_NE(stageRequest.find("\"stage\":\"frag\""), std::string::npos) << stageRequest;
    EXPECT_NE(stageRequest.find("ProbeColor() { return vec4(0.25); }"), std::string::npos)
        << "the request carries its #include closure";

    // The Worker answers: the program is saved where the next probe looks, and served without a compile.
    std::vector<DeferredStageResult> stages(1);
    stages[0].Stage = "fs";
    stages[0].Words.resize(spirv.size() / sizeof(uint32_t));
    std::memcpy(stages[0].Words.data(), spirv.data(), spirv.size());
    stages[0].Wgsl = "@fragment fn main() {}";
    ASSERT_TRUE(ShaderCompileService::FinishDeferredCompile(program, std::move(stages), err)) << err;
    ShaderCompileService::OnCookedProgramFetchSettled();
    ShaderProgramCompileResult served{};
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::Wgsl, served, &err)) << err;
    EXPECT_EQ(g_DeferredProbe.Requests, 1) << "a hit compiles nothing";
    const std::vector<uint8_t>& wgsl = served.stageBytes.at("fs");
    EXPECT_EQ(std::string(wgsl.begin(), wgsl.end()), "@fragment fn main() {}");
    EXPECT_TRUE(served.meta.Stages.contains("fs")) << "the saved program carries its reflection";

    // A program whose compile failed is the compiler's error, not pending.
    g_DeferredProbe.Answer = DeferredCompileStart::Failed;
    auto broken = MakeInlineRequest(tree.Root / "User", tree.Root / "probe.frag", "broken",
                                    "#version 450\nvoid main() { undeclared = 1; }\n", "fs");
    ShaderProgramCompileResult failed{};
    std::string failedErr;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(broken, ShaderSourceKind::Wgsl, failed, &failedErr));
    EXPECT_FALSE(failed.pending);
    EXPECT_NE(failedErr.find("'undeclared' : undeclared identifier"), std::string::npos) << failedErr;
    EXPECT_EQ(g_FetchProbe.Requests, 0);
}

TEST(ShaderCompileCacheKey, AMissNamedByProgramIndexFetchesBeforeCallingTheDeferredCompiler)
{
    TempTree tree("ge_cachekey_indexed_deferred");
    fs::create_directories(tree.Root / "Includes");
    std::ofstream(tree.Root / "Includes" / "probe_color.glsl") << "vec4 ProbeColor() { return vec4(0.5); }\n";

    ShaderProgramCompileResult reference{};
    COMPILE_OR_SKIP(MakeIncludingFragmentRequest(tree, tree.Root / "Reference"), reference);
    const std::string key = reference.outputDir.filename().string();

    const MaterialBuildContext context{};
    const fs::path indexPath = tree.Root / kShaderProgramIndexFileName;
    std::string error;
    ASSERT_TRUE(ShaderProgramIndex::Write(indexPath, {{999999ull, key + "/program.shaderpkg", 0}}, {}, context, &error))
        << error;
    std::string reason;
    const std::shared_ptr<const ShaderProgramIndex> index = ShaderProgramIndex::Load(indexPath, context, &reason);
    ASSERT_NE(index, nullptr) << reason;

    CompilerOffWithDeferredCompiler deferred;
    auto request = MakeIncludingFragmentRequest(tree, tree.Root / "User");
    request.programIndex = index.get();

    // Indexed key misses cache -> fetches from cooked programs first instead of compiling in Worker.
    ShaderProgramCompileResult pending{};
    std::string err;
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::Wgsl, pending, &err));
    EXPECT_TRUE(pending.pending) << err;
    EXPECT_EQ(g_FetchProbe.Requests, 1);
    EXPECT_EQ(g_FetchProbe.Key, key);
    EXPECT_EQ(g_DeferredProbe.Requests, 0);

    // If the fetcher reports the program unavailable, fall back to the deferred Worker compiler.
    g_FetchProbe.Answer = CookedProgramFetch::Unavailable;
    ShaderProgramCompileResult fallback{};
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(request, ShaderSourceKind::Wgsl, fallback, &err));
    EXPECT_TRUE(fallback.pending) << err;
    EXPECT_EQ(g_FetchProbe.Requests, 2);
    EXPECT_EQ(g_DeferredProbe.Requests, 1);

    // An un-indexed key (e.g. a custom ShaderMaterial) skips the fetcher cleanly and goes straight to Worker.
    auto unindexed = MakeInlineRequest(tree.Root / "User", tree.Root / "custom.frag", "custom",
                                       "#version 450\nlayout(location = 0) out vec4 c; void main() { c = vec4(1.0); }\n",
                                       "fs");
    unindexed.programIndex = index.get();
    ShaderProgramCompileResult customPending{};
    EXPECT_FALSE(ShaderCompileService::CompileProgramToCache(unindexed, ShaderSourceKind::Wgsl, customPending, &err));
    EXPECT_TRUE(customPending.pending) << err;
    EXPECT_EQ(g_DeferredProbe.Requests, 2);
    EXPECT_EQ(g_FetchProbe.Requests, 2);
}
