#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Rendering
{

/// One stage for the Metal compiler: the MSL file to compile and the .metallib to write.
struct MetalLibraryCompileJob
{
    std::filesystem::path Source;
    std::filesystem::path Library;
};

/// Runs the Metal compiler with @p flags (the `metal` flags that give the device's compile) for each
/// job. The bake can call the compiler once per set of flags. A missing library marks a failed job.
using MetalLibraryCompiler =
    std::function<void(std::span<const MetalLibraryCompileJob> jobs, std::span<const std::string> flags)>;

/// A stage library that a bake compiled: its translation key and its .metallib file.
struct MetalBakedLibrary
{
    uint64_t Key = 0;
    std::filesystem::path Library;
};

/// What a bake did: the stages the record lists, the stages whose SPIR-V the bake found, the stages
/// the archive holds with their library files, and one line for each stage that did not translate or compile.
struct MetalLibraryBake
{
    uint32_t RecordedStages = 0;
    uint32_t ResolvedStages = 0;
    uint32_t CompiledStages = 0;
    /// The stage name and the key of each stage that has no library, with the translation error or the MSL file.
    std::vector<std::string> FailedStages;
    std::vector<uint8_t> Archive;
    std::vector<MetalBakedLibrary> Libraries;
};

/// Compiles offline each stage of @p recordFile whose SPIR-V is in a package or .spv file under @p shaderRoots:
/// the runtime translator writes MSL under @p workDir, and @p compile makes each .metallib. The archive holds
/// every library that compiled, and is empty when none did. Defined on Apple platforms only.
MetalLibraryBake BakeMetalLibraries(const std::filesystem::path& recordFile,
                                    std::span<const std::filesystem::path> shaderRoots,
                                    const std::filesystem::path& workDir, const MetalLibraryCompiler& compile);

} // namespace GameEngine::Rendering
