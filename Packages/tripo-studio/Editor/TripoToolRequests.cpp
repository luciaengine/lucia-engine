#include "TripoToolRequests.h"

#include "Connection/TripoConnection.h"
#include "Import/TripoModelImport.h"

#include "DebugServer/DebugServerReply.h"

#include <algorithm>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
bool IsReadOnly(const nlohmann::json& tool)
{
    const auto annotations = tool.find("annotations");
    return annotations != tool.end() && annotations->is_object() && annotations->value("readOnlyHint", false);
}

// The name and arguments of a tool call request; a refusal when they are not given.
nlohmann::json CallParams(const nlohmann::json& params)
{
    const std::string name = params.is_object() ? params.value("name", std::string()) : std::string();
    if (name.empty())
        return Editor::RefuseRequest("Give the Tripo tool's name: tripo_list_tools lists them.");
    nlohmann::json arguments = params.value("arguments", nlohmann::json::object());
    if (!arguments.is_object())
        return Editor::RefuseRequest("arguments must be an object that matches the tool's input schema.");
    return {{"name", name}, {"arguments", std::move(arguments)}};
}

nlohmann::json Call(TripoConnection& connection, const nlohmann::json& call)
{
    McpAnswer answer = connection.Call("tools/call", call);
    if (!answer.Ok())
        return Editor::RefuseRequest(answer.Error);
    return std::move(answer.Result);
}
} // namespace

nlohmann::json TripoToolRequests::ListTools(TripoConnection& connection)
{
    nlohmann::json tools = nlohmann::json::array();
    nlohmann::json cursor;
    do
    {
        const nlohmann::json params = cursor.is_string() ? nlohmann::json{{"cursor", cursor}} : nlohmann::json::object();
        const McpAnswer answer = connection.Call("tools/list", params);
        if (!answer.Ok())
            return Editor::RefuseRequest(answer.Error);
        for (const nlohmann::json& tool : answer.Result.value("tools", nlohmann::json::array()))
            tools.push_back({{"name", tool.value("name", std::string())},
                             {"description", tool.value("description", std::string())},
                             {"inputSchema", tool.value("inputSchema", nlohmann::json::object())},
                             {"readOnly", IsReadOnly(tool)}});
        cursor = answer.Result.value("nextCursor", nlohmann::json());
    } while (cursor.is_string() && !cursor.get_ref<const std::string&>().empty());
    return {{"instructions", connection.Instructions()}, {"tools", std::move(tools)}};
}

nlohmann::json TripoToolRequests::QueryTool(TripoConnection& connection, const nlohmann::json& params)
{
    const nlohmann::json call = CallParams(params);
    if (Editor::IsRefusal(call))
        return call;
    const nlohmann::json listed = ListTools(connection);
    if (Editor::IsRefusal(listed))
        return listed;
    const std::string name = call["name"].get<std::string>();
    const nlohmann::json& tools = listed["tools"];
    const auto tool = std::find_if(tools.begin(), tools.end(),
                                   [&name](const nlohmann::json& entry) { return entry["name"] == name; });
    if (tool == tools.end())
        return Editor::RefuseRequest("Tripo has no tool named " + name + ": tripo_list_tools lists them.");
    if (!(*tool)["readOnly"].get<bool>())
        return Editor::RefuseRequest(name + " is not read-only, so it can spend credits or change the account: "
                                            "call it with tripo_run_tool.");
    return Call(connection, call);
}

nlohmann::json TripoToolRequests::RunTool(TripoConnection& connection, const nlohmann::json& params)
{
    const nlohmann::json call = CallParams(params);
    return Editor::IsRefusal(call) ? call : Call(connection, call);
}

nlohmann::json TripoToolRequests::ImportModel(TripoConnection& connection, const nlohmann::json& params,
                                              const std::filesystem::path& assetRoot)
{
    const ModelImportResult imported = TripoModelImport::Run(
        connection, params.is_object() ? params : nlohmann::json::object(), assetRoot);
    if (!imported.Error.empty())
        return Editor::RefuseRequest(imported.Error);
    return {{"path", imported.Path}, {"format", imported.Format}};
}
} // namespace GameEngine::TripoStudio
