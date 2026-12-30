#include "TripoStudioPlugin.h"

#include "Connection/TripoConnection.h"
#include "TripoToolRequests.h"
#include "Workflow/TripoCanvasModelProvider.h"

#include "Assets/AssetManager.h"
#include "Assets/MeshUVUnwrap.h"
#include "Assets/ModelAssetSettings.h"
#include "Assets/RuntimeAssetMetadata.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/Registries/EditorModelGeneratorRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Logger/Logger.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
// A request's answer, written once by its job and read by the debug server's poll.
struct Outcome
{
    std::atomic<bool> Done{false};
    nlohmann::json Result;
};

// The work of a tripo_* method, run on the connection's job channel.
std::function<nlohmann::json()> RequestWork(std::string_view method, const nlohmann::json& parameters)
{
    TripoConnection& connection = TripoConnection::Get();
    if (method == "tripo_list_tools")
        return [&connection] { return TripoToolRequests::ListTools(connection); };
    if (method == "tripo_query_tool")
        return [&connection, parameters] { return TripoToolRequests::QueryTool(connection, parameters); };
    if (method == "tripo_run_tool")
        return [&connection, parameters] { return TripoToolRequests::RunTool(connection, parameters); };
    if (method == "tripo_import_model")
        return [&connection, parameters, assetRoot = EngineCore::GetInstance().GetResolvedAssetRoot()] {
            return TripoToolRequests::ImportModel(connection, parameters, assetRoot);
        };
    if (method == "tripo_upload_image")
        return [&connection, parameters, assetRoot = EngineCore::GetInstance().GetResolvedAssetRoot()] {
            return TripoToolRequests::UploadImage(connection, parameters, assetRoot);
        };
    return {};
}

// Registers the model file in the asset database and enables automatic UV unwrapping when available.
void RegisterModelAsset(const std::filesystem::path& path)
{
    EngineCore& engine = EngineCore::GetInstance();
    AssetRegistry& registry = engine.GetAssetManager().GetRegistry();
    if (!registry.RegisterAsset(path))
    {
        Logger::Log::Warning("Tripo Studio: the asset database did not register {}.", path.generic_string());
        return;
    }
    if (HasMeshUVUnwrapProvider())
        registry.SetMetaValue(path, kModelUnwrapUVsMetaKey, ModelAssetSettings::UnwrapModeToMeta(ModelUVUnwrapMode::Auto));
}

std::string ComputeContentDigest(const std::filesystem::path& filePath)
{
    uint64_t h1 = 14695981039346656037ull;
    uint64_t h2 = 1099511628211ull ^ 0x9e3779b97f4a7c15ull;
    std::ifstream in(filePath, std::ios::binary);
    if (in.is_open())
    {
        char buffer[16384];
        while (in.read(buffer, sizeof(buffer)) || in.gcount() > 0)
        {
            const std::streamsize count = in.gcount();
            for (std::streamsize i = 0; i < count; ++i)
            {
                const auto b = static_cast<unsigned char>(buffer[i]);
                h1 ^= b;
                h1 *= 1099511628211ull;
                h2 ^= static_cast<uint64_t>(b) + 0x517cc1b727220a95ull + (h2 << 6) + (h2 >> 2);
                h2 *= 1099511628211ull;
            }
        }
    }
    else
    {
        const std::string fallback = filePath.generic_string();
        for (unsigned char b : fallback)
        {
            h1 ^= b;
            h1 *= 1099511628211ull;
            h2 ^= static_cast<uint64_t>(b) + 0x517cc1b727220a95ull + (h2 << 6) + (h2 >> 2);
            h2 *= 1099511628211ull;
        }
    }
    char hex[33];
    std::snprintf(hex, sizeof(hex), "%016llx%016llx",
                  static_cast<unsigned long long>(h1),
                  static_cast<unsigned long long>(h2));
    return std::string(hex);
}

// Registers the model an import wrote, so the Assets panel and the importers see it at once.
// Runs on the main thread, as the asset registry's other editor writers do.
void RegisterImportedModel(const nlohmann::json& result)
{
    if (Editor::IsRefusal(result) || !result.contains("path"))
    {
        Editor::AssetJobEvent ev;
        ev.EventKind = Editor::AssetJobEvent::Kind::Failed;
        ev.Provider = "tripo-studio";
        ev.Error = result.value("error", std::string("Tripo import refused or missing path."));
        Editor::EditorSceneCommands::Get().PublishAssetJobEvent(ev);
        return;
    }
    const std::string relPath = result["path"].get<std::string>();
    const std::filesystem::path absPath = EngineCore::GetInstance().GetResolvedAssetRoot() / relPath;
    RegisterModelAsset(absPath);

    const std::string digest = ComputeContentDigest(absPath);
    const std::string jobId = result.value("taskId", result.value("modelId", "tripo-" + digest.substr(0, 12)));

    Editor::AssetJobEvent enq;
    enq.EventKind = Editor::AssetJobEvent::Kind::Enqueued;
    enq.JobId = jobId;
    enq.Provider = "tripo-studio";
    enq.TargetSlot = "meshAsset";
    Editor::EditorSceneCommands::Get().PublishAssetJobEvent(enq);

    Editor::AssetJobEvent done;
    done.EventKind = Editor::AssetJobEvent::Kind::Completed;
    done.JobId = jobId;
    done.Provider = "tripo-studio";
    done.TargetSlot = "meshAsset";
    done.CandidateId = "tripo-" + digest.substr(0, 16);
    done.ContentDigest = digest;
    done.AssetPath = relPath;
    done.SlotKind = "mesh";
    done.License = "tripo-studio";
    Editor::EditorSceneCommands::Get().PublishAssetJobEvent(done);
}

void PublishTripoRunEvent(const nlohmann::json& result)
{
    if (Editor::IsRefusal(result) || !result.is_object())
        return;
    std::string taskId;
    if (result.contains("task_id") && result["task_id"].is_string())
        taskId = result["task_id"].get<std::string>();
    else if (result.contains("taskId") && result["taskId"].is_string())
        taskId = result["taskId"].get<std::string>();
    if (taskId.empty())
        return;

    Editor::AssetJobEvent ev;
    ev.EventKind = Editor::AssetJobEvent::Kind::Enqueued;
    ev.JobId = taskId;
    ev.Provider = "tripo-studio";
    ev.TargetSlot = "meshAsset";
    Editor::EditorSceneCommands::Get().PublishAssetJobEvent(ev);
}
} // namespace

const Plugins::PluginDescriptor& TripoStudioPlugin::GetDescriptor() const
{
    static const Plugins::PluginDescriptor descriptor{"tripo-studio", "Tripo Studio", "1.0.0", true};
    return descriptor;
}

void TripoStudioPlugin::OnEditorAttach(const Editor::EditorHostServices&)
{
    TripoConnection::Get().Attach();
    m_ModelProvider = std::make_shared<TripoCanvasModelProvider>(TripoConnection::Get(), RegisterModelAsset);
    Editor::EditorModelGeneratorRegistry::Get().RegisterProvider(m_ModelProvider);
}

void TripoStudioPlugin::OnEditorShutdown()
{
    if (m_ModelProvider)
    {
        Editor::EditorModelGeneratorRegistry::Get().UnregisterProvider(m_ModelProvider.get());
        m_ModelProvider.reset();
    }
    TripoConnection::Get().Detach();
}

bool TripoStudioPlugin::TryStartDeferredCommand(std::string_view method, const nlohmann::json& parameters,
                                                Editor::DeferredCommandPoll& poll)
{
    std::function<nlohmann::json()> work = RequestWork(method, parameters);
    if (!work)
        return false;
    auto outcome = std::make_shared<Outcome>();
    TripoConnection::Get().Enqueue([outcome, work = std::move(work)] {
        outcome->Result = work();
        outcome->Done = true;
    });
    const bool import = method == "tripo_import_model";
    const bool runTool = method == "tripo_run_tool";
    poll = [outcome, import, runTool](nlohmann::json& result) {
        if (!outcome->Done)
            return false;
        result = std::move(outcome->Result);
        if (import)
            RegisterImportedModel(result);
        else if (runTool)
            PublishTripoRunEvent(result);
        return true;
    };
    return true;
}
} // namespace GameEngine::TripoStudio
