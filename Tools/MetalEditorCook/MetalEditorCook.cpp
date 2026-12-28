// Precompile the editor's expensive compute pipelines with the same keys and archives as an export.
#include "Engine/Build/CancellableShellProcess.h"
#include "Engine/Rendering/TextureService.h"
#include "PathTracingSpecialization.h"
#include "Rendering/Core/SpecializationConstants.h"
#include "Rendering/Materials/MaterialBuilder.h"
#include "Rendering/ShaderCache/MetalLibraryArchive.h"
#include "Rendering/ShaderCache/MetalPipelineArchive.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/ShaderCache/ShaderStageRecord.h"

#include <Metal/Metal.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
namespace fs = std::filesystem;
using namespace GameEngine;
using namespace GameEngine::Rendering;

int RunTool(std::span<const std::string> arguments, std::string& output)
{
    std::vector<std::string> command{"-sdk", "macosx"};
    command.insert(command.end(), arguments.begin(), arguments.end());
    auto result = RunProcessCaptured("/usr/bin/xcrun", command);
    output = std::move(result.output);
    return result.exitCode;
}

void CompileLibraries(std::span<const MetalLibraryCompileJob> jobs, std::span<const std::string> flags)
{
    for (const auto& job : jobs)
    {
        const std::string air = job.Library.string() + ".air";
        std::vector<std::string> compile{"metal", "-c", job.Source.string(), "-o", air};
        compile.insert(compile.end(), flags.begin(), flags.end());
        const std::vector<std::string> link{"metallib", air, "-o", job.Library.string()};
        std::string output;
        if (RunTool(compile, output) || RunTool(link, output))
            throw std::runtime_error(job.Source.string() + " failed to compile\n" + output);
    }
}

void WriteFile(const fs::path& path, std::span<const uint8_t> bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file || bytes.empty())
        throw std::runtime_error("Failed to write " + path.string());
}

std::string ResolveArchitecture(std::string_view target)
{
    if (target == "all")
        return {};
    if (target != "native")
        return std::string(target);
    auto device = NS::TransferPtr(MTL::CreateSystemDefaultDevice());
    // A headless host can still produce the distribution archive.
    if (!device || !device->architecture() || !device->architecture()->name())
        return {};
    return device->architecture()->name()->utf8String();
}

void Cook(const fs::path& work, const fs::path& destination, std::string_view target, std::span<char*> packages)
{
    const auto architecture = ResolveArchitecture(target);
    const fs::path inputs = work / "Inputs";
    fs::create_directories(inputs);
    const fs::path stages = work / "Stages.txt";
    std::ofstream stageList(stages);
    SpecializationConstants standard;
    standard.AddConstant(Engine::Renderer::kPathTracingMaterialMaskId, Engine::Renderer::kTransmissionFlag);
    auto meshOnly = standard;
    meshOnly.AddConstant(Engine::Renderer::kPathTracingMeshOnlyId, 1u);
    size_t expected = 0;
    for (const char* path : packages)
    {
        ShaderPackage pkg;
        std::string error;
        if (!LoadShaderPkg(path, ShaderSourceKind::SpirV, pkg, &error))
            throw std::runtime_error(std::string(path) + " " + error);
        const auto& code = pkg.stageBytes.at("cs");
        WriteFile(inputs / fs::path(path).filename().replace_extension(".spv"), code);
        auto layouts = MaterialBuilder::BuildSetLayouts(pkg.meta);
        // PathTracingService replaces the reflected sampler table with the device's texture table.
        if (layouts.size() > 1)
            layouts[1] = Engine::Renderer::TextureService::GetBindlessTextureSetLayout(kMetalBindlessTextureCount);
        const auto record = [&](const SpecializationConstants* specialization) {
            stageList << FormatShaderStageRecord(MakeShaderStageRecord(code, "comp", layouts, specialization)) << '\n';
            ++expected;
        };
        const auto name = fs::path(path).stem().string();
        if (name.starts_with("path_trace_wf_raygen") || name.starts_with("path_trace_wf_diffuse") ||
            name.starts_with("path_trace_wf_glossy") || name == "path_trace_wf_delta")
        {
            record(&standard);
            // Before water is added the default scene also requests the mesh primary.
            if (name == "path_trace_wf_raygen_direct_opaque")
                record(&meshOnly);
        }
        else
            record(nullptr);
    }
    stageList.close();
    const fs::path roots[]{inputs};
    const auto libraries = BakeMetalLibraries(stages, roots, work / "Stages", CompileLibraries);
    if (!stageList || libraries.CompiledStages != expected)
        throw std::runtime_error("Incomplete Metal library bake in " + work.string());

    const fs::path pipelines = work / "Pipelines.txt";
    std::ofstream pipelineList(pipelines);
    for (const auto& library : libraries.Libraries)
        pipelineList << DefaultMetalComputePipelineRecord(library.Key) << '\n';
    pipelineList.close();
    const auto result = BakeMetalPipelineArchive(pipelines, libraries.Libraries, work / "Pipelines", RunTool, architecture);
    if (!pipelineList || !result.Error.empty() || result.ScriptedPipelines != expected || result.Archive.empty())
        throw std::runtime_error("Incomplete Metal pipeline bake in " + work.string() + "\n" + result.Error);

    fs::create_directories(destination);
    WriteFile(destination / kMetalLibraryArchiveFileName, libraries.Archive);
    WriteFile(destination / kMetalPipelineArchiveFileName, result.Archive);
    std::cout << "Compute pipelines: " << result.ScriptedPipelines << ", architectures: " << result.Architectures.size()
              << '\n';
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 5)
        return 1;
    try
    {
        Cook(argv[1], argv[2], argv[3], {argv + 4, static_cast<size_t>(argc - 4)});
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "MetalEditorCook failed: " << error.what() << '\n';
        return 1;
    }
}
