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
#include "Logger/Logger.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>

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

// Registers the model an import wrote, so the Assets panel and the importers see it at once.
// Runs on the main thread, as the asset registry's other editor writers do.
void RegisterImportedModel(const nlohmann::json& result)
{
    if (Editor::IsRefusal(result) || !result.contains("path"))
        return;
    RegisterModelAsset(EngineCore::GetInstance().GetResolvedAssetRoot() / result["path"].get<std::string>());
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
    poll = [outcome, import](nlohmann::json& result) {
        if (!outcome->Done)
            return false;
        result = std::move(outcome->Result);
        if (import)
            RegisterImportedModel(result);
        return true;
    };
    return true;
}
} // namespace GameEngine::TripoStudio
