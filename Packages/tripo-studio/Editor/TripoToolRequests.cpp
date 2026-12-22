#include "TripoToolRequests.h"

#include "Connection/TripoConnection.h"
#include "Import/TripoImageUpload.h"
#include "Import/TripoModelImport.h"

#include "DebugServer/DebugServerReply.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <atomic>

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

constexpr std::string_view kLinkScheme = "https://";
constexpr std::string_view kKeptLink = "(signed link kept in the editor: import the model with tripo_import_model)";

// The end of the link that starts at `start` in `text`: the first space, quote or angle bracket.
size_t LinkEnd(std::string_view text, size_t start)
{
    const size_t end = text.find_first_of(" \t\r\n\"'<>", start);
    return end == std::string_view::npos ? text.size() : end;
}

// `text` with each https link that carries a query replaced by kKeptLink. A signed link
// authorizes a download by its query alone, so it must not reach the model's provider.
std::string WithoutSignedLinks(std::string_view text)
{
    std::string kept;
    size_t position = 0;
    for (size_t start = text.find(kLinkScheme); start != std::string_view::npos;
         start = text.find(kLinkScheme, position))
    {
        const size_t end = LinkEnd(text, start);
        const std::string_view link = text.substr(start, end - start);
        kept.append(text.substr(position, start - position));
        kept.append(link.find('?') == std::string_view::npos ? link : kKeptLink);
        position = end;
    }
    kept.append(text.substr(position));
    return kept;
}

void RemoveSignedLinks(nlohmann::json& value)
{
    if (value.is_string())
        value = WithoutSignedLinks(value.get_ref<const std::string&>());
    else if (value.is_structured())
        for (nlohmann::json& child : value)
            RemoveSignedLinks(child);
}

// A Tripo tool result without its signed links, also inside a text block that holds JSON.
nlohmann::json Call(TripoConnection& connection, const nlohmann::json& call)
{
    McpAnswer answer = connection.Call("tools/call", call);
    if (!answer.Ok())
        return Editor::RefuseRequest(answer.Error);
    RemoveSignedLinks(answer.Result);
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

nlohmann::json TripoToolRequests::UploadImage(TripoConnection& connection, const nlohmann::json& params,
                                              const std::filesystem::path& assetRoot)
{
    if (assetRoot.empty())
        return Editor::RefuseRequest("Open a project before uploading an image to Tripo Studio.");
    const std::string relative = params.is_object() ? params.value("path", std::string()) : std::string();
    if (relative.empty())
        return Editor::RefuseRequest("Give path: a PNG, JPEG, or WebP file inside Assets/.");
    std::error_code error;
    const std::filesystem::path canonicalRoot = std::filesystem::weakly_canonical(assetRoot, error);
    const std::filesystem::path requested = PathFromUtf8(relative);
    const std::filesystem::path full =
        requested.is_absolute() ? std::filesystem::weakly_canonical(requested, error)
                                : std::filesystem::weakly_canonical(canonicalRoot / requested, error);
    if (error || RelativePathUnderRoot(full, canonicalRoot).empty())
        return Editor::RefuseRequest("path must point to an image inside the project's Assets folder.");

    const nlohmann::json listed = ListTools(connection);
    if (Editor::IsRefusal(listed))
        return listed;
    std::atomic<bool> cancel{false};
    const ImageUploadResult uploaded = TripoImageUpload::Run(connection, full, listed["tools"], cancel);
    if (!uploaded.Error.empty())
        return Editor::RefuseRequest(uploaded.Error);
    return {{"key", uploaded.ReferenceKey}, {"value", uploaded.ReferenceValue}};
}
} // namespace GameEngine::TripoStudio
