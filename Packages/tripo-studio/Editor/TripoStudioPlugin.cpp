#include "TripoStudioPlugin.h"

#include "Connection/TripoConnection.h"
#include "TripoToolRequests.h"

#include "Core/Engine.h"

#include <atomic>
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
    return {};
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
}

void TripoStudioPlugin::OnEditorShutdown()
{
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
    poll = [outcome](nlohmann::json& result) {
        if (!outcome->Done)
            return false;
        result = std::move(outcome->Result);
        return true;
    };
    return true;
}
} // namespace GameEngine::TripoStudio
