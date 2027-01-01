#pragma once

// Slang source compilation backend for ShaderCompileService.
// Uses embedded libslang (shader-slang) by default when RENDERING_HAS_SLANG=1.
// Environment overrides: GE_SHADER_SLANG_LANE=0 disables; GE_SLANGC=<path> overrides with external CLI.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine { namespace Rendering { namespace SlangLane {

/// True when the embedded Slang compiler is linked into this build.
bool HasEmbeddedCompiler();

/// Read fresh on each call so tests can toggle GE_SHADER_SLANG_LANE in-process.
/// Defaults to true when embedded libslang is linked, false otherwise.
bool Enabled();

/// Validates that Slang compilation is enabled and either GE_SLANGC or embedded libslang is ready.
bool EnsureAvailable(std::string* outError);

/// Cache-key lane discriminator ("slang-embedded:<tag>" or "slang-cli:<version>").
std::string KeyDiscriminator();

struct StageInput
{
    std::filesystem::path sourcePath;   // absolute; logical name when inlineSource is set
    std::string inlineSource;           // when non-empty, compiled directly from memory
    std::string stageKey;               // "vs","fs","cs","gs","ms","ts","as","tcs","hs","tes","ds","rgen",...
    std::string entryPoint = "main";    // entry point function name inside the module
    std::vector<std::string> defines;
    std::vector<std::filesystem::path> includeDirs; // import/include search roots, in order
    bool targetSpirv16 = false;         // else SPIR-V 1.5
    bool optimize = false;              // false keeps -O0 reflection-safe output
    std::filesystem::path scratchDir;   // scratch dir for optional external GE_SLANGC mode
};

/// Compiles one Slang stage to SPIR-V words and reports canonical imported-module dependency paths.
bool CompileStage(const StageInput& in,
                  std::vector<uint32_t>& outWords,
                  std::string& outDiagnostics,
                  std::vector<std::string>& outModuleDeps);

}}} // namespace GameEngine::Rendering::SlangLane
