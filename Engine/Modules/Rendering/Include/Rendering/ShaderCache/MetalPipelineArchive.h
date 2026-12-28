#pragma once

#include "Rendering/ShaderCache/MetalLibraryBake.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Rendering
{

/// The Metal binary archive an export ships beside the library archive. It holds the GPU code of the
/// recorded pipelines for every Apple GPU, so a pipeline it holds is not compiled at run time.
inline constexpr std::string_view kMetalPipelineArchiveFileName = "MetalPipelines.metallib";

/// The file a development run on a Mac records the Metal pipelines it builds to, one line each.
std::filesystem::path MetalPipelineRecordFile(const std::filesystem::path& workspaceRoot);

/// One offline pipeline record for a compute stage that uses default descriptor options.
std::string DefaultMetalComputePipelineRecord(uint64_t computeKey);

/// Runs `xcrun -sdk macosx` with @p arguments, which start with a Metal Toolchain tool ("metal-tt") or an
/// xcrun option ("--show-sdk-version"). Returns the exit code and writes the output and errors to @p output.
using MetalToolRunner = std::function<int(std::span<const std::string> arguments, std::string& output)>;

/// What a pipeline archive bake did: the pipelines the record lists, the pipelines whose stage libraries
/// all compiled, and the GPU architectures the archive holds. A tool failure leaves its output in Error.
struct MetalPipelineArchiveBake
{
    uint32_t RecordedPipelines = 0;
    uint32_t ScriptedPipelines = 0;
    std::vector<std::string> Architectures;
    std::vector<uint8_t> Archive;
    std::string Error;
};

/// Compiles offline the GPU code of each pipeline in @p recordFile whose stage libraries are in
/// @p libraries (BakeMetalLibraries). It writes a pipeline script under @p workDir and runs metal-tt for
/// each macOS version from the deployment target up, with the Apple GPUs that version adds, then merges
/// the results. The archive is empty when no pipeline compiled. Defined on Apple platforms only.
MetalPipelineArchiveBake BakeMetalPipelineArchive(const std::filesystem::path& recordFile,
                                                  std::span<const MetalBakedLibrary> libraries,
                                                  const std::filesystem::path& workDir, const MetalToolRunner& run,
                                                  std::string_view targetArchitecture = {});

} // namespace GameEngine::Rendering
