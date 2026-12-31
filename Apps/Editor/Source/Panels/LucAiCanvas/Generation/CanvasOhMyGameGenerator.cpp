#include "Panels/LucAiCanvas/Generation/CanvasOhMyGameGenerator.h"

#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Types/PathUtils.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>

namespace GameEngine::Editor::LucAi
{
namespace
{
using Json = nlohmann::json;

constexpr char kOhMyGameOutputFolder[] = "Assets/AIBoard/OhMyGame";
constexpr std::chrono::milliseconds kMediaGenerationTimeout = std::chrono::minutes(10);

std::string MakeUniqueStem(const std::string& prefix)
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    std::random_device rd;
    return prefix + "_" + std::to_string(ms) + "_" + std::to_string(rd() % 10000);
}

std::string DefaultExtensionForTask(const GenerationTask& task)
{
    if (task.Model)
        return task.ModelFormat == "FBX" ? ".fbx" : ".glb";
    if (task.Video)
        return ".mp4";
    return ".png";
}

std::filesystem::path FindOutputFile(const Editor::OhMyGame::CallResult& call,
                                     const std::filesystem::path& projectRoot)
{
    for (const std::string& entry : call.Files)
    {
        if (entry.empty())
            continue;
        std::filesystem::path candidate = PathFromUtf8(entry);
        if (candidate.is_relative() && !projectRoot.empty())
            candidate = projectRoot / candidate;
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec))
            return candidate;
    }

    if (!call.DataJson.empty())
    {
        const Json data = Json::parse(call.DataJson, nullptr, false);
        if (data.is_object())
        {
            for (const char* key : {"file", "path", "output"})
            {
                if (auto it = data.find(key); it != data.end() && it->is_string())
                {
                    std::filesystem::path candidate = PathFromUtf8(it->get<std::string>());
                    if (candidate.is_relative() && !projectRoot.empty())
                        candidate = projectRoot / candidate;
                    std::error_code ec;
                    if (std::filesystem::is_regular_file(candidate, ec))
                        return candidate;
                }
            }
        }
    }
    return {};
}
} // namespace

GenerationResult GenerateOhMyGameCanvasMedia(const GenerationTask& task,
                                             const std::filesystem::path& projectRoot,
                                             const std::atomic<bool>& cancel,
                                             const Editor::OhMyGame::Endpoint* endpointOverride)
{
    GenerationResult result;
    if (cancel.load(std::memory_order_relaxed))
    {
        result.Error = "Cancelled.";
        return result;
    }

    std::optional<Editor::OhMyGame::Endpoint> resolved;
    if (endpointOverride)
        resolved = *endpointOverride;
    else
        resolved = Editor::OhMyGame::ResolveRunningEndpoint({}, &cancel);

    if (!resolved)
    {
        result.Error = "OhMyGame is not running. Start OhMyGame (`omg open`) before generating with the OhMyGame backend.";
        return result;
    }

    const char* entryName = task.Model ? "gen_3d" : (task.Video ? "gen_video" : "gen_image");
    Json input = Json::object();
    if (!task.Prompt.empty())
        input["prompt"] = task.Prompt;
    if (!task.Video && !task.Model && !task.AspectRatio.empty())
        input["aspectRatio"] = task.AspectRatio;
    else if (task.Video && !task.AspectRatio.empty())
        input["aspectRatio"] = task.AspectRatio;
    if (!task.Reference.empty())
    {
        const std::filesystem::path refPath = task.Reference.is_relative() && !projectRoot.empty()
                                                  ? projectRoot / task.Reference
                                                  : task.Reference;
        input["image"] = PathToUtf8(refPath);
    }

    const Editor::OhMyGame::CallResult call = Editor::OhMyGame::CallAndWait(
        *resolved, entryName, input.dump(), projectRoot,
        /*approveYes=*/true, kMediaGenerationTimeout, &cancel);

    if (call.Cancelled || cancel.load(std::memory_order_relaxed))
    {
        result.Error = "Cancelled.";
        return result;
    }

    if (!call.Ok)
    {
        result.Error = !call.ErrorMessage.empty() ? call.ErrorMessage
                                                  : "OhMyGame generation failed.";
        return result;
    }

    const std::filesystem::path sourceFile = FindOutputFile(call, projectRoot);
    if (sourceFile.empty())
    {
        result.Error = "OhMyGame completed without returning a readable output file.";
        return result;
    }

    std::error_code ec;
    const std::filesystem::path targetDir = projectRoot / kOhMyGameOutputFolder;
    std::filesystem::create_directories(targetDir, ec);
    if (ec)
    {
        result.Error = "Could not create output folder " + std::string(kOhMyGameOutputFolder) + ".";
        return result;
    }

    const std::string ext = sourceFile.extension().empty() ? DefaultExtensionForTask(task)
                                                           : sourceFile.extension().string();
    const std::string prefix = task.Model ? "model" : (task.Video ? "video" : "image");
    const std::string fileName = MakeUniqueStem(prefix) + ext;
    const std::filesystem::path relative = std::filesystem::path(kOhMyGameOutputFolder) / fileName;
    const std::filesystem::path absolute = projectRoot / relative;
    std::filesystem::copy_file(sourceFile, absolute, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        result.Error = "Could not copy OhMyGame output into " + relative.generic_string() + ".";
        return result;
    }

    if (task.Model)
        RegisterImportedCanvasModel(absolute);

    result.File = relative;
    return result;
}
} // namespace GameEngine::Editor::LucAi
