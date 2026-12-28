// Shipped Metal pipelines: a development run records each pipeline it builds once; an export compiles the
// recorded pipelines offline for every Apple GPU; an exported run loads each recorded pipeline from that
// archive and compiles any other pipeline.

#include <gtest/gtest.h>

#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/SpecializationConstants.h"
#include "Rendering/ShaderCache/MetalLibraryArchive.h"
#include "Rendering/ShaderCache/MetalLibraryBake.h"
#include "Rendering/ShaderCache/MetalPipelineArchive.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include "../Source/Metal/MetalDevice.h"
#include "../Source/Metal/MetalPipeline/MetalPipelineRecord.h"
#include "../Source/Metal/MetalShaderTranslator.h"
#include "MetalShippedTestSupport.h"
#include "TestGlslCompile.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace GameEngine::Rendering;

#if RENDERING_HAS_SHADERC
namespace
{

using Tests::CompileGlsl;
using Tests::CompileWithToolchain;
using Tests::CreateMetalDevice;
using Tests::ScopedPrecompiledShaderFiles;

constexpr const char* kKernel = R"(#version 450
layout(local_size_x = 8, local_size_y = 1, local_size_z = 1) in;
layout(constant_id = 0) const uint kValue = 0u;
layout(set = 0, binding = 0) buffer Out { uint values[]; };
void main() { values[gl_GlobalInvocationID.x] = kValue + 7u; }
)";

constexpr const char* kVertex = R"(#version 450
void main() { gl_Position = vec4(0.0, 0.0, 0.0, 1.0); }
)";

constexpr const char* kFragment = R"(#version 450
layout(location = 0) out vec4 color;
void main() { color = vec4(1.0); }
)";

constexpr const char* kTask = R"(#version 450
#extension GL_EXT_mesh_shader : require
layout(local_size_x = 1) in;
void main() { EmitMeshTasksEXT(1, 1, 1); }
)";

constexpr const char* kMesh = R"(#version 450
#extension GL_EXT_mesh_shader : require
layout(local_size_x = 1) in;
layout(triangles, max_vertices = 3, max_primitives = 1) out;
void main()
{
    SetMeshOutputsEXT(3, 1);
    gl_MeshVerticesEXT[0].gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_MeshVerticesEXT[1].gl_Position = vec4(1.0, 0.0, 0.0, 1.0);
    gl_MeshVerticesEXT[2].gl_Position = vec4(0.0, 1.0, 0.0, 1.0);
    gl_PrimitiveTriangleIndicesEXT[0] = uvec3(0, 1, 2);
}
)";

using Spirv = std::shared_ptr<const std::vector<uint8_t>>;

// The stages of every pipeline kind the tests build.
struct Stages
{
    Spirv Kernel;
    DescriptorSetLayoutDesc KernelLayout;
    Spirv Vertex;
    Spirv Fragment;
    Spirv Mesh;
    Spirv Task;
};

Spirv CompileStage(const char* source, shaderc_shader_kind kind, const char* name)
{
    return std::make_shared<const std::vector<uint8_t>>(CompileGlsl(source, kind, name));
}

Stages MakeStages()
{
    Stages stages;
    stages.Kernel = CompileStage(kKernel, shaderc_compute_shader, "pipeline.comp");
    DescriptorBinding storage{};
    storage.binding = 0;
    storage.type = DescriptorType::StorageBuffer;
    storage.shaderStages = kShaderStageCompute;
    stages.KernelLayout.bindings.push_back(storage);
    stages.Vertex = CompileStage(kVertex, shaderc_vertex_shader, "pipeline.vert");
    stages.Fragment = CompileStage(kFragment, shaderc_fragment_shader, "pipeline.frag");
    stages.Mesh = CompileStage(kMesh, shaderc_mesh_shader, "pipeline.mesh");
    stages.Task = CompileStage(kTask, shaderc_task_shader, "pipeline.task");
    return stages;
}

std::filesystem::path TestDirectory(const char* name)
{
    return Tests::MetalTestDirectory("ge_metal_shipped_pipelines", name);
}

SpecializationConstants ValueConstant(uint32_t value)
{
    SpecializationConstants constants;
    constants.AddConstant(0u, value);
    return constants;
}

PipelineHandle BuildKernel(IDevice& device, const Stages& stages, uint32_t value)
{
    ComputePipelineDesc desc{};
    desc.DebugName = "ShippedPipelineKernel";
    desc.ComputeShader = stages.Kernel;
    desc.Specialization = ValueConstant(value);
    desc.DescriptorSetLayouts = {device.InternDescriptorSetLayout(stages.KernelLayout)};
    return device.GetOrCreateComputePipeline(device.InternComputePipeline(desc));
}

PipelineFormatKey OneColorTarget()
{
    PipelineFormatKey formats{};
    formats.ColorFormats[0] = TextureFormat::RGBA8_UNORM;
    formats.ColorCount = 1;
    return formats;
}

PipelineHandle BuildTriangle(IDevice& device, const Stages& stages)
{
    GraphicsPipelineDesc desc{};
    desc.Kind = GraphicsPipelineKind::VertexFragment;
    desc.DebugName = "ShippedPipelineTriangle";
    desc.VertexShader = stages.Vertex;
    desc.PixelShader = stages.Fragment;
    desc.ColorBlend.attachments.push_back({});
    return device.GetOrCreateGraphicsPipeline(device.InternGraphicsPipeline(desc), OneColorTarget());
}

PipelineHandle BuildMeshTriangle(IDevice& device, const Stages& stages)
{
    GraphicsPipelineDesc desc{};
    desc.Kind = GraphicsPipelineKind::MeshFragment;
    desc.DebugName = "ShippedPipelineMesh";
    desc.MeshShader = stages.Mesh;
    desc.AmplificationShader = stages.Task;
    desc.PixelShader = stages.Fragment;
    desc.ColorBlend.attachments.push_back({});
    return device.GetOrCreateGraphicsPipeline(device.InternGraphicsPipeline(desc), OneColorTarget());
}

std::vector<MetalPipelineRecord> ReadRecords(const std::filesystem::path& file)
{
    std::vector<MetalPipelineRecord> records;
    std::ifstream in(file);
    MetalPipelineRecord parsed;
    for (std::string line; std::getline(in, line);)
    {
        EXPECT_TRUE(ParseMetalPipelineRecord(line, parsed)) << line;
        records.push_back(parsed);
    }
    return records;
}

void WriteBytes(const std::filesystem::path& file, std::span<const uint8_t> bytes)
{
    std::ofstream(file, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// Runs xcrun as an export does.
int RunXcrun(std::span<const std::string> arguments, std::string& output)
{
    std::string command = "xcrun -sdk macosx";
    for (const std::string& argument : arguments)
        command += " '" + argument + "'";
    FILE* pipe = popen((command + " 2>&1").c_str(), "r");
    if (pipe == nullptr)
        return -1;
    char buffer[4096];
    while (fgets(buffer, sizeof(buffer), pipe) != nullptr)
        output += buffer;
    const int status = pclose(pipe);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool MetalPipelineToolchainInstalled()
{
    return std::system("xcrun -sdk macosx metal --version > /dev/null 2>&1") == 0 &&
           std::system("xcrun -sdk macosx metal-tt -version > /dev/null 2>&1") == 0;
}

// A Metal Toolchain stand-in. Its GPUs: two since the deployment target, one since macOS 26 and one since 27.
// It keeps each build and merge command and writes the file each one names.
struct FakeToolchain
{
    std::vector<std::vector<std::string>> Builds;

    int Run(std::span<const std::string> arguments, std::string& output)
    {
        const std::vector<std::string> command(arguments.begin(), arguments.end());
        if (command.front() == "--show-sdk-version")
        {
            output = "27.2\n";
            return 0;
        }
        const std::string tier = Option(command, "-macos-version-min");
        if (std::ranges::find(command, "-verbose") != command.end())
        {
            std::vector<std::string> architectures{"applegpu_g13g", "applegpu_g14g"};
            if (tier.starts_with("26") || tier.starts_with("27"))
                architectures.push_back("applegpu_g17g");
            if (tier.starts_with("27"))
                architectures.push_back("applegpu_g18g");
            for (const std::string& architecture : architectures)
                output += "+ /toolchain/applegpu-nt -arch " + architecture + " -platform_version macos " + tier + "\n";
            return 0;
        }
        Builds.push_back(command);
        const std::string written = command.front() == "metal-lipo" ? Option(command, "-output") : Option(command, "-o");
        std::ofstream(written) << command.front() << ' ' << tier;
        return 0;
    }

    static std::string Option(const std::vector<std::string>& command, const char* name)
    {
        const auto at = std::ranges::find(command, name);
        return at == command.end() || at + 1 == command.end() ? std::string() : *(at + 1);
    }
};

// The GPU architectures a metal-tt command builds.
std::vector<std::string> ArchitecturesOf(const std::vector<std::string>& command)
{
    std::vector<std::string> architectures;
    for (size_t index = 0; index + 1 < command.size(); ++index)
    {
        if (command[index] == "-arch")
            architectures.push_back(command[index + 1]);
    }
    return architectures;
}

} // namespace

// The offline pipeline compiler refuses a function constant without a value, so no stage has one.
TEST(MetalShippedPipelines, SpecializationConstantsTranslateToPlainConstants)
{
    const Stages stages = MakeStages();
    const SpecializationConstants constants = ValueConstant(11);
    for (const SpecializationConstants* specialization : {static_cast<const SpecializationConstants*>(nullptr), &constants})
    {
        const MetalShaderTranslation translation =
            TranslateSpirvToMsl(*stages.Kernel, MetalShaderStage::Compute, {&stages.KernelLayout}, specialization);
        ASSERT_TRUE(translation.Success) << translation.Error;
        EXPECT_EQ(translation.Msl.find("function_constant"), std::string::npos) << translation.Msl;
    }
}

TEST(MetalShippedPipelines, RecordLineRoundTripsAndOtherTextIsNotARecord)
{
    const MetalPipelineRecord record{MetalPipelineKind::Render, {0x0123456789abcdefull, 0xfedcba9876543210ull},
                                     R"({"vertex_function":"alias:0123456789abcdef#main0"})"};
    MetalPipelineRecord parsed;
    ASSERT_TRUE(ParseMetalPipelineRecord(FormatMetalPipelineRecord(record), parsed));
    EXPECT_EQ(parsed.Kind, record.Kind);
    EXPECT_EQ(parsed.LibraryKeys, record.LibraryKeys);
    EXPECT_EQ(parsed.Descriptor, record.Descriptor);
    for (const char* line : {"", "stage=comp spirv=1:4", "pipeline=render libraries= descriptor={}",
                             "pipeline=tile libraries=0123456789abcdef descriptor={}",
                             "pipeline=compute libraries=0123456789abcdef descriptor={unended"})
        EXPECT_FALSE(IsMetalPipelineRecordLine(line)) << line;
}

TEST(MetalShippedPipelines, DevelopmentRunRecordsEachPipelineOnce)
{
    const Stages stages = MakeStages();
    const std::filesystem::path record = TestDirectory("record") / "MetalPipelines.txt";
    ScopedPrecompiledShaderFiles files({{}, {}, {}, record});
    auto device = CreateMetalDevice();
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(BuildKernel(*device, stages, 11).IsValid());
    ASSERT_TRUE(BuildKernel(*device, stages, 11).IsValid());
    ASSERT_TRUE(BuildKernel(*device, stages, 12).IsValid());
    ASSERT_TRUE(BuildTriangle(*device, stages).IsValid());

    const std::vector<MetalPipelineRecord> records = ReadRecords(record);
    ASSERT_EQ(records.size(), 3u);
    const bool bindless = device->GetCapabilities().supportsBindlessResources;
    for (uint32_t i = 0; i < 2; ++i)
    {
        const SpecializationConstants constants = ValueConstant(11 + i);
        EXPECT_EQ(records[i].Kind, MetalPipelineKind::Compute);
        ASSERT_EQ(records[i].LibraryKeys.size(), 1u);
        EXPECT_EQ(FormatMetalPipelineRecord(records[i]), DefaultMetalComputePipelineRecord(records[i].LibraryKeys[0]));
        EXPECT_EQ(records[i].LibraryKeys,
                  std::vector<uint64_t>{ComputeTranslationHash(*stages.Kernel, MetalShaderStage::Compute,
                                                               {&stages.KernelLayout}, &constants, bindless)});
    }
    EXPECT_EQ(records[2].Kind, MetalPipelineKind::Render);
    EXPECT_EQ(records[2].LibraryKeys.size(), 2u);
}

// The bake builds each GPU at the first macOS version that supports it, then merges the builds.
TEST(MetalShippedPipelines, BakeBuildsEachGpuAtTheFirstMacOSVersionThatSupportsIt)
{
    const std::filesystem::path dir = TestDirectory("tiers");
    const uint64_t key = 0x0123456789abcdefull;
    std::ofstream(dir / "MetalPipelines.txt")
        << FormatMetalPipelineRecord({MetalPipelineKind::Compute, {key}, R"({"compute_function":"alias:0123456789abcdef#main0"})"})
        << '\n';
    const MetalBakedLibrary library{key, dir / "stage.metallib"};
    FakeToolchain toolchain;
    const MetalPipelineArchiveBake bake =
        BakeMetalPipelineArchive(dir / "MetalPipelines.txt", std::span(&library, 1), dir / "Work",
                                 [&toolchain](std::span<const std::string> arguments, std::string& output) {
                                     return toolchain.Run(arguments, output);
                                 });
    const std::vector<std::vector<std::string>>& builds = toolchain.Builds;
    EXPECT_EQ(bake.RecordedPipelines, 1u);
    EXPECT_EQ(bake.ScriptedPipelines, 1u);
    EXPECT_TRUE(bake.Error.empty()) << bake.Error;
    EXPECT_EQ(bake.Architectures,
              (std::vector<std::string>{"applegpu_g13g", "applegpu_g14g", "applegpu_g17g", "applegpu_g18g"}));
    ASSERT_EQ(builds.size(), 4u);
    EXPECT_EQ(ArchitecturesOf(builds[0]), (std::vector<std::string>{"applegpu_g13g", "applegpu_g14g"}));
    EXPECT_EQ(ArchitecturesOf(builds[1]), std::vector<std::string>{"applegpu_g17g"});
    EXPECT_EQ(ArchitecturesOf(builds[2]), std::vector<std::string>{"applegpu_g18g"});
    EXPECT_EQ(builds[1][2], "26.0");
    EXPECT_EQ(builds[2][2], "27.0");
    EXPECT_EQ(builds[3][0], "metal-lipo");
    EXPECT_EQ(std::string(bake.Archive.begin(), bake.Archive.end()), "metal-lipo ");

    FakeToolchain local;
    auto run = [&local](std::span<const std::string> arguments, std::string& output) {
        return local.Run(arguments, output);
    };
    const auto single = BakeMetalPipelineArchive(dir / "MetalPipelines.txt", std::span(&library, 1),
                                                 dir / "Local", run, "applegpu_g17g");
    ASSERT_TRUE(single.Error.empty()) << single.Error;
    ASSERT_EQ(local.Builds.size(), 1u);
    EXPECT_EQ(ArchitecturesOf(local.Builds.front()), std::vector<std::string>{"applegpu_g17g"});
    EXPECT_EQ(local.Builds.front()[2], "26.0");
    EXPECT_FALSE(single.Archive.empty());
    const auto absent = BakeMetalPipelineArchive(dir / "MetalPipelines.txt", std::span(&library, 1),
                                                 dir / "Absent", run, "unknown");
    EXPECT_FALSE(absent.Error.empty());
    EXPECT_TRUE(absent.Archive.empty());
    EXPECT_EQ(local.Builds.size(), 1u);
}

// A pipeline whose stage libraries did not compile is not in the script.
TEST(MetalShippedPipelines, PipelineWithAStageThatDidNotCompileIsLeftOut)
{
    const std::filesystem::path dir = TestDirectory("left-out");
    std::ofstream(dir / "MetalPipelines.txt")
        << FormatMetalPipelineRecord({MetalPipelineKind::Compute, {1}, R"({"compute_function":"alias:0000000000000001#main0"})"})
        << '\n';
    const MetalBakedLibrary library{2, dir / "stage.metallib"};
    bool ran = false;
    const MetalPipelineArchiveBake bake = BakeMetalPipelineArchive(
        dir / "MetalPipelines.txt", std::span(&library, 1), dir / "Work",
        [&ran](std::span<const std::string>, std::string&) { return ran = true, 0; });
    EXPECT_EQ(bake.RecordedPipelines, 1u);
    EXPECT_EQ(bake.ScriptedPipelines, 0u);
    EXPECT_TRUE(bake.Archive.empty());
    EXPECT_FALSE(ran);
}

// The whole path on this Mac: a development run records, the export bakes with the Metal Toolchain, and
// an exported run loads every recorded pipeline from the archive.
TEST(MetalShippedPipelines, ExportedRunLoadsEveryRecordedPipelineFromTheArchive)
{
    if (!MetalPipelineToolchainInstalled())
        GTEST_SKIP() << "the Metal Toolchain is not installed (xcodebuild -downloadComponent MetalToolchain)";
    if (MetalFastMathEnabled() != kShippedFastMath)
        GTEST_SKIP() << "GE_METAL_PRECISE_MATH=1: a run with other compile options does not use a shipped library";
    const Stages stages = MakeStages();
    const std::filesystem::path dir = TestDirectory("export");
    {
        ScopedPrecompiledShaderFiles files({{}, dir / "ShaderStages.txt", {}, dir / "MetalPipelines.txt"});
        auto device = CreateMetalDevice();
        ASSERT_NE(device, nullptr);
        ASSERT_TRUE(BuildKernel(*device, stages, 11).IsValid());
        ASSERT_TRUE(BuildTriangle(*device, stages).IsValid());
        ASSERT_TRUE(BuildMeshTriangle(*device, stages).IsValid());
    }
    std::filesystem::create_directories(dir / "Shaders");
    const std::pair<const char*, const Spirv*> spirvFiles[] = {{"k.comp.spv", &stages.Kernel}, {"t.vert.spv", &stages.Vertex},
                                                          {"t.frag.spv", &stages.Fragment}, {"t.mesh.spv", &stages.Mesh},
                                                          {"t.task.spv", &stages.Task}};
    for (const auto& [name, spirv] : spirvFiles)
        WriteBytes(dir / "Shaders" / name, **spirv);

    const std::filesystem::path roots[] = {dir / "Shaders"};
    const MetalLibraryBake libraries = BakeMetalLibraries(
        dir / "ShaderStages.txt", roots, dir / "LibraryWork",
        [](std::span<const MetalLibraryCompileJob> jobs, std::span<const std::string> flags) {
            for (const MetalLibraryCompileJob& job : jobs)
                CompileWithToolchain(job, flags);
        });
    ASSERT_EQ(libraries.CompiledStages, 5u);
    const MetalPipelineArchiveBake pipelines =
        BakeMetalPipelineArchive(dir / "MetalPipelines.txt", libraries.Libraries, dir / "PipelineWork", RunXcrun);
    EXPECT_TRUE(pipelines.Error.empty()) << pipelines.Error;
    EXPECT_EQ(pipelines.RecordedPipelines, 3u);
    EXPECT_EQ(pipelines.ScriptedPipelines, 3u);
    ASSERT_FALSE(pipelines.Archive.empty());

    WriteBytes(dir / std::string(kMetalLibraryArchiveFileName), libraries.Archive);
    WriteBytes(dir / std::string(kMetalPipelineArchiveFileName), pipelines.Archive);
    ScopedPrecompiledShaderFiles exported({dir / std::string(kMetalLibraryArchiveFileName), {},
                                        dir / std::string(kMetalPipelineArchiveFileName), {}});
    auto device = CreateMetalDevice();
    ASSERT_NE(device, nullptr);
    auto& metal = static_cast<MetalDevice&>(*device);
    const std::string architecture = metal.GetMTLDevice()->architecture()->name()->utf8String();
    EXPECT_NE(std::ranges::find(pipelines.Architectures, architecture), pipelines.Architectures.end())
        << "the archive has no code for this GPU (" << architecture << ")";
    EXPECT_TRUE(BuildKernel(*device, stages, 11).IsValid());
    EXPECT_TRUE(BuildTriangle(*device, stages).IsValid());
    EXPECT_TRUE(BuildMeshTriangle(*device, stages).IsValid());
    EXPECT_EQ(metal.GetPipelineArchiveCounts().Archived, 3u);
    EXPECT_EQ(metal.GetPipelineArchiveCounts().Compiled, 0u);

    // A pipeline the development run did not build compiles here.
    EXPECT_TRUE(BuildKernel(*device, stages, 12).IsValid());
    EXPECT_EQ(metal.GetPipelineArchiveCounts().Archived, 3u);
    EXPECT_EQ(metal.GetPipelineArchiveCounts().Compiled, 1u);
}

// Pipelines sharing a SPIR-V stage (e.g. fullscreen vertex or format/blend twins) reuse the
// compiled MTLFunction from the in-memory stage cache even under concurrent builds.
TEST(MetalShippedPipelines, SharedStageFunctionsCompileOnceAndServeConcurrentPipelines)
{
    const Stages stages = MakeStages();
    auto device = CreateMetalDevice();
    ASSERT_NE(device, nullptr);
    auto& metal = static_cast<MetalDevice&>(*device);

    const std::array<TextureFormat, 4> colorFormats = {
        TextureFormat::RGBA8_UNORM,
        TextureFormat::BGRA8_UNORM,
        TextureFormat::R16G16B16A16_FLOAT,
        TextureFormat::R11G11B10_FLOAT,
    };

    GraphicsPipelineDesc desc{};
    desc.Kind = GraphicsPipelineKind::VertexFragment;
    desc.DebugName = "SharedStageTriangle";
    desc.VertexShader = stages.Vertex;
    desc.PixelShader = stages.Fragment;
    desc.ColorBlend.attachments.push_back({});
    const GraphicsPipelineId id = device->InternGraphicsPipeline(desc);
    ASSERT_TRUE(id.IsValid());

    std::vector<PipelineHandle> handles(colorFormats.size());
    std::vector<std::thread> threads;
    threads.reserve(colorFormats.size());
    for (size_t i = 0; i < colorFormats.size(); ++i)
    {
        threads.emplace_back([&, i]() {
            PipelineFormatKey fk{};
            fk.ColorFormats[0] = colorFormats[i];
            fk.ColorCount = 1;
            handles[i] = device->GetOrCreateGraphicsPipeline(id, fk);
        });
    }
    for (auto& t : threads)
        t.join();

    for (const PipelineHandle& handle : handles)
        EXPECT_TRUE(handle.IsValid());

    const auto counts = metal.GetStageLibraryCounts();
    EXPECT_EQ(counts.Compiled, 2u) << "vertex + fragment should each compile once across 4 format variants";
    EXPECT_EQ(counts.Cached, 6u) << "remaining 3 pipelines x 2 stages should hit the in-memory stage cache";
}

// A persistent dev binary archive under pipelineCacheDirectory skips Metal PSO recompilation
// across Editor/Player restarts, flushes on settle, and recovers cleanly from a corrupt file.
TEST(MetalShippedPipelines, PersistentDevBinaryArchiveServesPipelinesAcrossDeviceRestarts)
{
    const Stages stages = MakeStages();
    const std::filesystem::path cacheDir = TestDirectory("dev-binary-archive");

    auto makeCachedMetalDevice = [&cacheDir]() -> std::unique_ptr<IDevice> {
        DeviceDesc desc{};
        desc.preferredAPI = GraphicsAPI::Metal;
        desc.enableSwapchain = false;
        desc.pipelineCacheDirectory = cacheDir;
        auto dev = DeviceFactory::CreateDevice(desc);
        if (dev && dev->Initialize(desc) && dev->GetAPI() == GraphicsAPI::Metal)
            return dev;
        return nullptr;
    };

    std::filesystem::path archivePath;
    {
        auto device = makeCachedMetalDevice();
        ASSERT_NE(device, nullptr);
        auto& metal = static_cast<MetalDevice&>(*device);
        archivePath = metal.GetDevPipelineCachePath();
        ASSERT_FALSE(archivePath.empty());
        EXPECT_EQ(archivePath.parent_path(), cacheDir);

        ASSERT_TRUE(BuildKernel(*device, stages, 11).IsValid());
        ASSERT_TRUE(BuildTriangle(*device, stages).IsValid());
        ASSERT_TRUE(BuildMeshTriangle(*device, stages).IsValid());

        const auto counts = metal.GetPipelineArchiveCounts();
        EXPECT_EQ(counts.Archived, 0u);
        EXPECT_EQ(counts.DevArchived, 0u);
        EXPECT_EQ(counts.Compiled, 3u);
        EXPECT_GE(metal.GetDevPipelineCacheDirtyCount(), 1u);

        // Before settle delay, MaybeFlushDevPipelineCache waits; once settled, it persists atomically.
        const auto now = std::chrono::steady_clock::now();
        EXPECT_FALSE(metal.MaybeFlushDevPipelineCache(now, std::chrono::seconds(5), std::chrono::seconds(60)));
        EXPECT_TRUE(metal.MaybeFlushDevPipelineCache(now + std::chrono::seconds(10),
                                                     std::chrono::seconds(5), std::chrono::seconds(60)));
        EXPECT_EQ(metal.GetDevPipelineCacheDirtyCount(), 0u);
        EXPECT_EQ(metal.GetDevPipelineCacheFlushCount(), 1u);
        ASSERT_TRUE(std::filesystem::exists(archivePath));
        EXPECT_GT(std::filesystem::file_size(archivePath), 0u);
    }

    // Second device instance loads the persisted archive and hits all 3 pipelines without compiling.
    {
        auto device = makeCachedMetalDevice();
        ASSERT_NE(device, nullptr);
        auto& metal = static_cast<MetalDevice&>(*device);
        EXPECT_EQ(metal.GetDevPipelineCachePath(), archivePath);

        ASSERT_TRUE(BuildKernel(*device, stages, 11).IsValid());
        ASSERT_TRUE(BuildTriangle(*device, stages).IsValid());
        ASSERT_TRUE(BuildMeshTriangle(*device, stages).IsValid());

        const auto counts = metal.GetPipelineArchiveCounts();
        EXPECT_EQ(counts.Archived, 0u);
        EXPECT_EQ(counts.DevArchived, 2u);
        EXPECT_EQ(counts.Compiled, 1u);

        // A new unseen pipeline compiles and marks the dev cache dirty.
        ASSERT_TRUE(BuildKernel(*device, stages, 12).IsValid());
        EXPECT_EQ(metal.GetPipelineArchiveCounts().Compiled, 2u);
        EXPECT_GE(metal.GetDevPipelineCacheDirtyCount(), 1u);
    }

    // Corrupting the on-disk archive degrades safely to a fresh archive without failing builds.
    {
        std::ofstream corrupt(archivePath, std::ios::binary | std::ios::trunc);
        corrupt << "not a valid metal binary archive";
    }
    {
        auto device = makeCachedMetalDevice();
        ASSERT_NE(device, nullptr);
        auto& metal = static_cast<MetalDevice&>(*device);
        ASSERT_TRUE(BuildKernel(*device, stages, 11).IsValid());
        EXPECT_EQ(metal.GetPipelineArchiveCounts().Compiled, 1u);
    }
}

TEST(MetalShippedPipelines, FrameQueuesOneDevArchiveWriteAndShutdownDrainsIt)
{
    const Stages stages = MakeStages();
    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Metal;
    desc.enableSwapchain = false;
    desc.pipelineCacheDirectory = TestDirectory("dev-binary-archive-queued");
    auto device = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(device->Initialize(desc));
    ASSERT_EQ(device->GetAPI(), GraphicsAPI::Metal);
    auto& metal = static_cast<MetalDevice&>(*device);
    const auto path = metal.GetDevPipelineCachePath();
    ASSERT_FALSE(path.empty());
    ASSERT_TRUE(BuildKernel(*device, stages, 21).IsValid());
    ASSERT_GT(metal.GetDevPipelineCacheDirtyCount(), 0u);

    // Keep the worker queued across two frame checks. An inline save would already have
    // published the archive. Never leave the queue suspended on an assertion failure.
    dispatch_queue_t queue = dispatch_queue_create("Lucia.Metal.CacheTest", DISPATCH_QUEUE_SERIAL);
    ASSERT_NE(queue, nullptr);
    const auto now = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    auto request = [&metal, now, queue] {
        return metal.MaybeFlushDevPipelineCache(now, std::chrono::seconds(5), std::chrono::seconds(60), queue);
    };
    dispatch_suspend(queue);
    const bool first = request();
    const bool second = request();
    const auto dirty = metal.GetDevPipelineCacheDirtyCount();
    const auto written = metal.GetDevPipelineCacheFlushCount();
    dispatch_resume(queue);
    dispatch_release(queue);
    EXPECT_TRUE(first);
    EXPECT_FALSE(second);
    EXPECT_GT(dirty, 0u);
    EXPECT_EQ(written, 0u);

    device->Shutdown();
    EXPECT_EQ(metal.GetDevPipelineCacheFlushCount(), 1u);
    ASSERT_TRUE(std::filesystem::exists(path));
    device.reset();
    auto next = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(next, nullptr);
    ASSERT_TRUE(next->Initialize(desc));
    ASSERT_EQ(next->GetAPI(), GraphicsAPI::Metal);
    ASSERT_TRUE(BuildKernel(*next, stages, 21).IsValid());
    EXPECT_EQ(static_cast<MetalDevice&>(*next).GetPipelineArchiveCounts().DevArchived, 1u);
}

TEST(MetalShippedPipelines, IncrementalDevArchiveSavesBothFragmentsWithASharedVertex)
{
    const Stages first = MakeStages();
    Stages second = first;
    second.Fragment = CompileStage(R"(#version 450
layout(location = 0) out vec4 color;
void main() { color = vec4(0.5); }
)", shaderc_fragment_shader, "alternate.frag");

    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Metal;
    desc.enableSwapchain = false;
    desc.pipelineCacheDirectory = TestDirectory("dev-binary-archive-two-fragments");
    {
        auto device = DeviceFactory::CreateDevice(desc);
        ASSERT_NE(device, nullptr);
        ASSERT_TRUE(device->Initialize(desc));
        ASSERT_EQ(device->GetAPI(), GraphicsAPI::Metal);
        auto& metal = static_cast<MetalDevice&>(*device);
        for (const Stages& stages : {first, second})
        {
            ASSERT_TRUE(BuildTriangle(*device, stages).IsValid());
            ASSERT_TRUE(metal.MaybeFlushDevPipelineCache(std::chrono::steady_clock::now() +
                                                         std::chrono::seconds(10)));
        }
        EXPECT_EQ(metal.GetDevPipelineCacheFlushCount(), 2u);
    }

    auto next = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(next, nullptr);
    ASSERT_TRUE(next->Initialize(desc));
    ASSERT_EQ(next->GetAPI(), GraphicsAPI::Metal);
    ASSERT_TRUE(BuildTriangle(*next, first).IsValid());
    ASSERT_TRUE(BuildTriangle(*next, second).IsValid());
    EXPECT_EQ(static_cast<MetalDevice&>(*next).GetPipelineArchiveCounts().DevArchived, 2u);

    // Fill the cache past its limit with new work on the restarted device.
    auto& metal = static_cast<MetalDevice&>(*next);
    for (uint32_t value = 1; value <= 10; ++value)
    {
        ASSERT_TRUE(BuildKernel(*next, first, value).IsValid());
        ASSERT_TRUE(metal.MaybeFlushDevPipelineCache(std::chrono::steady_clock::now() +
                                                     std::chrono::seconds(10)));
    }
    next.reset();
    size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(desc.pipelineCacheDirectory))
        if (entry.path().extension() == ".metallib")
            ++files;
    EXPECT_LE(files, 8u);

    auto restarted = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(restarted, nullptr);
    ASSERT_TRUE(restarted->Initialize(desc));
    ASSERT_EQ(restarted->GetAPI(), GraphicsAPI::Metal);
    ASSERT_TRUE(BuildTriangle(*restarted, first).IsValid());
    ASSERT_TRUE(BuildKernel(*restarted, first, 10).IsValid());
    EXPECT_EQ(static_cast<MetalDevice&>(*restarted).GetPipelineArchiveCounts().DevArchived, 2u);
}

TEST(MetalShippedPipelines, DevArchiveRecoversFromPublishFailureAndFillsHolesBeforeEvicting)
{
    const Stages stages = MakeStages();
    DeviceDesc desc{};
    desc.preferredAPI = GraphicsAPI::Metal;
    desc.enableSwapchain = false;
    desc.pipelineCacheDirectory = TestDirectory("dev-binary-archive-recovery");
    auto device = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(device->Initialize(desc));
    ASSERT_EQ(device->GetAPI(), GraphicsAPI::Metal);
    auto& metal = static_cast<MetalDevice&>(*device);
    auto path = metal.GetDevPipelineCachePath();
    ASSERT_FALSE(path.empty());
    ASSERT_TRUE(std::filesystem::create_directories(path));
    ASSERT_TRUE(BuildKernel(*device, stages, 1).IsValid());
    EXPECT_FALSE(metal.MaybeFlushDevPipelineCache(std::chrono::steady_clock::now() +
                                                 std::chrono::seconds(10)));
    EXPECT_EQ(metal.GetDevPipelineCacheDirtyCount(), 0u);
    ASSERT_TRUE(std::filesystem::is_directory(path));
    ASSERT_TRUE(std::filesystem::remove(path));

    for (uint32_t value = 2; value <= 6; ++value)
    {
        if (value == 5)
        {
            device.reset();
            ASSERT_TRUE(std::filesystem::remove(path.replace_extension("1.metallib")));
            device = DeviceFactory::CreateDevice(desc);
            ASSERT_NE(device, nullptr);
            ASSERT_TRUE(device->Initialize(desc));
            ASSERT_EQ(device->GetAPI(), GraphicsAPI::Metal);
        }
        ASSERT_TRUE(BuildKernel(*device, stages, value).IsValid());
        ASSERT_TRUE(static_cast<MetalDevice&>(*device).MaybeFlushDevPipelineCache(
            std::chrono::steady_clock::now() + std::chrono::seconds(10)));
    }
    device.reset();
    device = DeviceFactory::CreateDevice(desc);
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(device->Initialize(desc));
    ASSERT_EQ(device->GetAPI(), GraphicsAPI::Metal);
    for (uint32_t value : {2u, 4u, 5u, 6u})
        ASSERT_TRUE(BuildKernel(*device, stages, value).IsValid());
    EXPECT_EQ(static_cast<MetalDevice&>(*device).GetPipelineArchiveCounts().DevArchived, 4u);
}

// Depth-only render pipelines (no fragment stage) and mesh render pipelines (no vertex stage)
// are excluded from the dev binary archive so MTLBinaryArchive::serializeToURL does not fail
// with "expecting 'fragment' stage" or "missing 'vertex' stage".
TEST(MetalShippedPipelines, DevBinaryArchiveSkipsFragmentlessDepthOnlyPipelines)
{
    const Stages stages = MakeStages();
    const std::filesystem::path cacheDir = TestDirectory("dev-binary-archive-depth-only");

    DeviceDesc devDesc{};
    devDesc.preferredAPI = GraphicsAPI::Metal;
    devDesc.enableSwapchain = false;
    devDesc.pipelineCacheDirectory = cacheDir;
    auto device = DeviceFactory::CreateDevice(devDesc);
    ASSERT_NE(device, nullptr);
    ASSERT_TRUE(device->Initialize(devDesc));
    ASSERT_EQ(device->GetAPI(), GraphicsAPI::Metal);
    auto& metal = static_cast<MetalDevice&>(*device);

    ASSERT_TRUE(BuildTriangle(*device, stages).IsValid());
    ASSERT_TRUE(BuildMeshTriangle(*device, stages).IsValid());

    GraphicsPipelineDesc depthOnly{};
    depthOnly.Kind = GraphicsPipelineKind::VertexFragment;
    depthOnly.DebugName = "ShippedPipelineDepthOnly";
    depthOnly.VertexShader = stages.Vertex;
    depthOnly.DepthStencil.depthTestEnable = true;
    depthOnly.DepthStencil.depthWriteEnable = true;
    PipelineFormatKey depthFormats{};
    depthFormats.DepthFormat = TextureFormat::D32_FLOAT;
    ASSERT_TRUE(device->GetOrCreateGraphicsPipeline(device->InternGraphicsPipeline(depthOnly), depthFormats).IsValid());

    const auto now = std::chrono::steady_clock::now();
    EXPECT_TRUE(metal.MaybeFlushDevPipelineCache(now + std::chrono::seconds(10),
                                                 std::chrono::seconds(5), std::chrono::seconds(60)));
    EXPECT_EQ(metal.GetDevPipelineCacheDirtyCount(), 0u);
    EXPECT_EQ(metal.GetDevPipelineCacheFlushCount(), 1u);
    EXPECT_TRUE(std::filesystem::exists(metal.GetDevPipelineCachePath()));
}
#endif // RENDERING_HAS_SHADERC
