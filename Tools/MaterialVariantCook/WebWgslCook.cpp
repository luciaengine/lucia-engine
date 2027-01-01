#include "WebWgslCook.h"

#include "CookWorkers.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "Rendering/Core/Device.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>

namespace GameEngine::Tools
{
namespace
{
namespace fs = std::filesystem;

constexpr const char* kPythonFix = "install Python 3 or set GE_PYTHON to its path";

bool WriteTextFile(const fs::path& path, const std::string& text, std::string& outError)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out)
    {
        outError = "cannot write " + PathToUtf8(path);
        return false;
    }
    return true;
}

bool ReadBytes(const fs::path& path, std::vector<uint8_t>& out, std::string& outError)
{
    // A material rebuild can read several GiB of validated stage data.
    // Allocate once per stage and fail the package on a partial read.
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = in.tellg();
    if (length <= 0 || !in.seekg(0))
    {
        outError = "cannot read " + PathToUtf8(path);
        return false;
    }
    out.resize(static_cast<size_t>(length));
    if (!in.read(reinterpret_cast<char*>(out.data()), length))
    {
        outError = "incomplete read of " + PathToUtf8(path);
        return false;
    }
    return true;
}

// One stage through shadercook.py, started by `interpreter`. The stage is inferred from the
// extension, so the scratch file must carry .vert / .frag.
bool CookStage(const WebWgslCookRequest& request, const fs::path& interpreter, const std::string& stageKey,
               const std::string& source, const char* extension,
               std::vector<uint8_t>& outWgsl, std::string& outError)
{
    const std::string stem = request.DebugName + "_" + stageKey;
    const fs::path sourcePath = request.ScratchDir / (stem + extension);
    if (!WriteTextFile(sourcePath, source, outError))
        return false;

    std::vector<std::string> arguments;
    arguments.push_back(PathToUtf8(request.ShaderCookScript));
    arguments.emplace_back("--out-dir");
    arguments.push_back(PathToUtf8(request.ScratchDir));
    for (const std::string& define : request.Defines)
    {
        arguments.emplace_back("-D");
        arguments.push_back(define);
    }
    for (const fs::path& root : request.IncludeRoots)
    {
        arguments.emplace_back("-I");
        arguments.push_back(PathToUtf8(root));
    }
    arguments.push_back(PathToUtf8(sourcePath));

    // RunProcessCaptured spawns the interpreter directly and merges its stderr
    // into the captured output: no shell parses this line, and the chain's
    // rejections (glslc, naga, tint) all arrive on stderr, where a cook failure
    // is only actionable with that text attached.
    const ShellProcessResult run = RunProcessCaptured(PathToUtf8(interpreter), arguments);
    if (run.exitCode != 0)
    {
        // Name the composed source: the chain's diagnostics carry line numbers
        // into a file that only exists in the scratch dir. Name the interpreter
        // too: no output can mean that it did not start, and then the message gives the fix.
        const std::string details =
            run.output.empty() ? std::string("No output. If the interpreter did not start, ") + kPythonFix + "."
                               : run.output;
        outError = "WGSL cook failed for stage '" + stageKey + "' (" + PathToUtf8(sourcePath)
                   + "), interpreter '" + PathToUtf8(interpreter) + "' exit "
                   + std::to_string(run.exitCode) + ":\n" + details;
        return false;
    }
    return ReadBytes(request.ScratchDir / (stem + ".wgsl"), outWgsl, outError);
}

bool SaveStages(const WebWgslCookRequest& request, std::vector<uint8_t> vertexWgsl,
                std::vector<uint8_t> fragmentWgsl, std::string& outError)
{
    if (vertexWgsl.empty() || fragmentWgsl.empty())
    {
        outError = "Missing translated shader stage";
        return false;
    }
    // SPIR-V: the package is rewritten with its own SPIR-V chunks intact and
    // the freshly cooked WGSL added beside them.
    Rendering::ShaderPackage pkg{};
    if (!Rendering::LoadShaderPkg(request.PackagePath.string(), Rendering::ShaderSourceKind::SpirV,
                                  pkg, &outError))
        return false;

    std::unordered_map<std::string, std::vector<uint8_t>> wgslBytes;
    wgslBytes["vs"] = std::move(vertexWgsl);
    wgslBytes["fs"] = std::move(fragmentWgsl);
    return Rendering::SaveShaderPkg(request.PackagePath, pkg.meta, pkg.stageBytes,
                                    pkg.cacheInfoJson, &outError, wgslBytes);
}

// Keep all source and translated files in the invocation's private scratch
// directories. The persistent cache is never enumerated for packaging.
bool TranslatePreview(const std::vector<WebWgslCookRequest>& requests, size_t jobs,
                      const fs::path& cache, std::string& error)
{
    const auto python = FindPythonExecutable();
    if (python.Executable.empty())
    {
        error = python.Error + " " + kPythonFix;
        return false;
    }
    auto rows = nlohmann::json::array();
    for (const auto& r : requests)
    {
        if (!WriteTextFile(r.ScratchDir / "stage.vert", r.VertexSource, error) ||
            !WriteTextFile(r.ScratchDir / "stage.frag", r.FragmentSource, error))
            return false;
        auto roots = nlohmann::json::array();
        for (const auto& root : r.IncludeRoots)
            roots.push_back(PathToUtf8(root));
        rows.push_back({{"dir", PathToUtf8(r.ScratchDir)}, {"name", r.DebugName},
                        {"defines", r.Defines}, {"roots", std::move(roots)}});
    }
    const auto& first = requests.front();
    const auto manifest = first.ScratchDir / "batch.json";
    if (!WriteTextFile(manifest, rows.dump(), error))
        return false;
    const auto helper = first.ShaderCookScript.parent_path() / "preview_material_stages.py";
    const auto result = RunProcessCaptured(PathToUtf8(python.Executable),
        {PathToUtf8(helper), PathToUtf8(manifest), PathToUtf8(cache), std::to_string(jobs)});
    if (result.exitCode != 0)
    {
        error = "Preview stage translation failed: " + result.output;
        return false;
    }
    std::cout << result.output;
    return true;
}

} // namespace

bool CookWebWgslIntoPackage(const WebWgslCookRequest& request, std::string& outError)
{
    const PythonExecutableSearch python = FindPythonExecutable();
    if (python.Executable.empty())
    {
        outError = "Cannot run " + PathToUtf8(request.ShaderCookScript.filename()) + ": " + python.Error;
        return false;
    }

    std::vector<uint8_t> vertexWgsl;
    std::vector<uint8_t> fragmentWgsl;
    if (!CookStage(request, python.Executable, "vs", request.VertexSource, ".vert", vertexWgsl, outError))
        return false;
    if (!CookStage(request, python.Executable, "fs", request.FragmentSource, ".frag", fragmentWgsl, outError))
        return false;

    return SaveStages(request, std::move(vertexWgsl), std::move(fragmentWgsl), outError);
}

namespace
{
// One request of a batch: its error, empty when it cooked. A cooked request's scratch is removed.
std::string CookBatchRequest(const WebWgslCookRequest& request, bool preview)
{
    std::string error;
    if (preview)
    {
        std::vector<uint8_t> vertex, fragment;
        if (!ReadBytes(request.ScratchDir / "vert.wgsl", vertex, error) ||
            !ReadBytes(request.ScratchDir / "frag.wgsl", fragment, error) ||
            !SaveStages(request, std::move(vertex), std::move(fragment), error))
            return error;
    }
    else if (!CookWebWgslIntoPackage(request, error))
        return error.empty() ? std::string("WGSL cook failed") : error;
    std::error_code ec;
    fs::remove_all(request.ScratchDir, ec);
    return {};
}
} // namespace

std::vector<std::string> CookWebWgslBatch(const std::vector<WebWgslCookRequest>& requests, size_t jobs,
                                          const fs::path& stageCache)
{
    std::vector<std::string> errors(requests.size());
    if (!stageCache.empty() && !requests.empty())
    {
        std::string error;
        if (!TranslatePreview(requests, jobs, stageCache, error))
        {
            std::fill(errors.begin(), errors.end(), "Preview batch aborted");
            errors.front() = std::move(error);
            return errors;
        }
    }
    RunOnCookWorkers(requests.size(), jobs,
                     [&](size_t index) { errors[index] = CookBatchRequest(requests[index], !stageCache.empty()); });
    return errors;
}

} // namespace GameEngine::Tools
