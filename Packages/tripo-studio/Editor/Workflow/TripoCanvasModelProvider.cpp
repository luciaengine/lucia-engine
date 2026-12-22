#include "Workflow/TripoCanvasModelProvider.h"

#include "Connection/TripoConnection.h"
#include "Connection/TripoOAuth.h"
#include "Import/TripoImageUpload.h"
#include "Import/TripoModelImport.h"

#include "Platform/HttpClient.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <nlohmann/json.hpp>

namespace GameEngine::TripoStudio
{
namespace
{
using namespace std::chrono_literals;

constexpr auto kSignInMessage = "Sign in to Tripo Studio in Settings > Tripo Studio to generate 3D models.";
constexpr auto kMaxTaskDuration = 20min;
constexpr auto kInitialPollDelay = 3s;
constexpr auto kPollInterval = 5s;
constexpr const char* kDefaultModelFamily = "hd";
constexpr const char* kDefaultModelVersion = "v3.1-20260211";
// Keep rigged HD generations comfortably under tripo_rig_model's 300,000-face limit.
constexpr int64_t kRigFriendlyFaceLimit = 100000;

nlohmann::json ListToolsRaw(TripoConnection& connection, std::string& error)
{
    nlohmann::json tools = nlohmann::json::array();
    nlohmann::json cursor;
    do
    {
        const nlohmann::json params = cursor.is_string() ? nlohmann::json{{"cursor", cursor}} : nlohmann::json::object();
        const McpAnswer answer = connection.Call("tools/list", params);
        if (!answer.Ok())
        {
            error = answer.Error;
            return nlohmann::json::array();
        }
        for (const nlohmann::json& tool : answer.Result.value("tools", nlohmann::json::array()))
            tools.push_back(tool);
        cursor = answer.Result.value("nextCursor", nlohmann::json());
    } while (cursor.is_string() && !cursor.get_ref<const std::string&>().empty());
    return tools;
}

const nlohmann::json* FindTool(const nlohmann::json& tools, std::string_view exactName,
                               std::string_view fallbackSubstring)
{
    if (!tools.is_array())
        return nullptr;
    for (const nlohmann::json& tool : tools)
    {
        if (tool.is_object() && tool.value("name", std::string()) == exactName)
            return &tool;
    }
    if (fallbackSubstring.empty())
        return nullptr;
    for (const nlohmann::json& tool : tools)
    {
        if (tool.is_object() && ToLowerAscii(tool.value("name", std::string())).find(fallbackSubstring) != std::string::npos)
            return &tool;
    }
    return nullptr;
}

std::string FindId(const nlohmann::json& payload, std::initializer_list<const char*> keys)
{
    for (const char* key : keys)
    {
        const std::string found = TripoModelImport::FindString(payload, key);
        if (!found.empty())
            return found;
    }
    return {};
}

std::string FindFirstStringInArray(const nlohmann::json& value, std::string_view key)
{
    if (value.is_object())
    {
        if (const auto it = value.find(key); it != value.end() && it->is_array())
        {
            for (const nlohmann::json& elem : *it)
                if (elem.is_string() && !elem.get_ref<const std::string&>().empty())
                    return elem.get<std::string>();
        }
        for (const auto& [name, child] : value.items())
            if (std::string found = FindFirstStringInArray(child, key); !found.empty())
                return found;
    }
    else if (value.is_array())
    {
        for (const nlohmann::json& child : value)
            if (std::string found = FindFirstStringInArray(child, key); !found.empty())
                return found;
    }
    return {};
}

int FindProgress(const nlohmann::json& value)
{
    if (value.is_object())
    {
        if (const auto it = value.find("progress"); it != value.end() && it->is_number())
        {
            const double num = it->get<double>();
            if (std::isfinite(num))
                return std::clamp(static_cast<int>(std::lround(num)), 0, 100);
        }
        for (const auto& [k, child] : value.items())
        {
            const int found = FindProgress(child);
            if (found >= 0)
                return found;
        }
    }
    else if (value.is_array())
    {
        for (const nlohmann::json& child : value)
        {
            const int found = FindProgress(child);
            if (found >= 0)
                return found;
        }
    }
    return -1;
}

std::string StageLabel(std::string_view stage)
{
    if (stage == "LowPoly")
        return "Optimizing low-poly mesh on Tripo Studio";
    if (stage == "Rig")
        return "Auto-rigging model on Tripo Studio";
    if (stage == "Animate")
        return "Animating rigged model on Tripo Studio";
    if (stage == "Export")
        return "Exporting model on Tripo Studio";
    return "Generating 3D model on Tripo Studio";
}

bool HasSchemaProp(const nlohmann::json& tool, const char* key)
{
    const auto schema = tool.find("inputSchema");
    if (schema == tool.end() || !schema->is_object())
        return false;
    const auto props = schema->find("properties");
    return props != schema->end() && props->is_object() && props->contains(key);
}

void AssignSchemaKey(nlohmann::json& args, const nlohmann::json& tool,
                     std::initializer_list<const char*> candidates, const std::string& value)
{
    if (value.empty())
        return;
    const auto schema = tool.find("inputSchema");
    if (schema != tool.end() && schema->is_object())
    {
        const auto props = schema->find("properties");
        if (props != schema->end() && props->is_object())
        {
            for (const char* candidate : candidates)
            {
                if (props->contains(candidate))
                {
                    args[candidate] = value;
                    return;
                }
            }
            return;
        }
    }
    if (candidates.size() > 0)
        args[*candidates.begin()] = value;
}

void AssignSchemaBool(nlohmann::json& args, const nlohmann::json& tool, const char* key, bool value)
{
    if (HasSchemaProp(tool, key))
        args[key] = value;
}

void AssignSchemaInt(nlohmann::json& args, const nlohmann::json& tool, const char* key, int64_t value)
{
    if (HasSchemaProp(tool, key))
        args[key] = value;
}

void AssignSchemaStringArray(nlohmann::json& args,
                             const nlohmann::json& tool,
                             const char* key,
                             const std::vector<std::string>& values)
{
    if (!values.empty() && HasSchemaProp(tool, key))
        args[key] = values;
}

std::string SanitizeOutputName(const std::string& requested)
{
    if (requested.empty())
        return {};
    std::string cleaned;
    cleaned.reserve(requested.size());
    for (char c : requested)
    {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == ' ' || c == '-' || c == '_';
        if (ok)
            cleaned.push_back(c);
    }
    const std::string trimmed = std::string(TrimWhitespaceView(cleaned));
    if (trimmed.size() > 80)
        return std::string(TrimWhitespaceView(std::string_view(trimmed).substr(0, 80)));
    return TripoModelImport::ValidStem(trimmed);
}

Editor::ModelGenerationResult SubmitStage(TripoConnection& connection,
                                          const nlohmann::json& tools,
                                          const char* exactTool,
                                          std::string_view fallbackTool,
                                          const std::string& stage,
                                          const std::string& modelId,
                                          const std::string& format,
                                          Editor::PendingModelGeneration pending,
                                          const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {.Error = "Stopped locally. Tripo Studio may continue generating online."};
    const nlohmann::json* tool = FindTool(tools, exactTool, fallbackTool);
    if (!tool)
        return {};

    nlohmann::json args = nlohmann::json::object();
    AssignSchemaKey(args, *tool, {"idempotency_key"}, TripoOAuth::RandomToken(16));
    AssignSchemaKey(args, *tool, {"source_model_id", "model_id", "asset_id", "id"}, modelId);
    if (stage == "LowPoly")
    {
        AssignSchemaBool(args, *tool, "quad", false);
        AssignSchemaBool(args, *tool, "do_bake", true);
    }
    else if (stage == "Rig")
    {
        AssignSchemaKey(args, *tool, {"topology"}, "biped");
    }
    else if (stage == "Animate")
    {
        const std::string lowerAnim = ToLowerAscii(format);
        if (HasSchemaProp(*tool, "motion_source") || HasSchemaProp(*tool, "motion_id"))
        {
            AssignSchemaKey(args, *tool, {"motion_source"}, "preset");
            AssignSchemaKey(args, *tool, {"motion_id"}, "preset:biped:" + lowerAnim);
        }
        else
        {
            AssignSchemaKey(args, *tool, {"animation", "preset", "motion", "clip"}, lowerAnim);
        }
    }
    else if (stage == "Export")
    {
        const std::string lowerFmt = ToLowerAscii(format);
        AssignSchemaKey(args, *tool, {"format", "file_format", "type"}, lowerFmt);
        if (const std::string stem = SanitizeOutputName(pending.OutputName); !stem.empty())
            AssignSchemaKey(args, *tool, {"name"}, stem);
        if (lowerFmt == "fbx")
            AssignSchemaKey(args, *tool, {"texture_packaging"}, "embedded");
        if (!pending.AnimationTaskIds.empty() && (lowerFmt == "glb" || lowerFmt == "fbx"))
            AssignSchemaStringArray(args, *tool, "animations", pending.AnimationTaskIds);
    }

    const McpAnswer answer =
        connection.Call("tools/call", {{"name", tool->value("name", std::string())}, {"arguments", args}});
    if (cancel.load())
        return {.Error = "Stopped locally. Tripo Studio may continue generating online."};
    if (!answer.Ok())
        return {.Error = answer.Error};
    if (answer.Result.value("isError", false))
        return {.Error = "Tripo Studio refused " + stage + ": " + TripoModelImport::ToolPayload(answer.Result).dump()};

    const nlohmann::json payload = TripoModelImport::ToolPayload(answer.Result);
    if (const std::string exportId = FindId(payload, {"export_id"}); !exportId.empty())
        pending.ExportId = exportId;
    const std::string taskId = FindId(payload, {"task_id", "id"});
    if (taskId.empty())
    {
        if (stage == "Export" && !pending.ExportId.empty())
        {
            pending.Stage = stage;
            pending.TaskId.clear();
            return {.Pending = std::move(pending)};
        }
        return {.Error = "Tripo Studio returned no task id for " + stage + "."};
    }

    const auto now = std::chrono::steady_clock::now();
    pending.TaskId = taskId;
    pending.Stage = stage;
    pending.ModelId = modelId;
    pending.NextQuery = now + kInitialPollDelay;
    pending.StatusDetail = StageLabel(stage) + "…";
    return {.Pending = std::move(pending)};
}

Editor::ModelGenerationResult ImportFinishedModel(TripoConnection& connection,
                                                  const nlohmann::json& tools,
                                                  Editor::PendingModelGeneration pending,
                                                  const std::filesystem::path& projectRoot,
                                                  const std::filesystem::path& assetRoot,
                                                  const std::atomic<bool>& cancel)
{
    nlohmann::json importRequest = nlohmann::json::object();
    if (!pending.ExportId.empty())
        importRequest["exportId"] = pending.ExportId;
    else if (!pending.ModelId.empty())
        importRequest["modelId"] = pending.ModelId;
    else
        return {.Error = "Tripo Studio finished the task without returning a model id."};

    const std::string stem = SanitizeOutputName(pending.OutputName);
    if (!stem.empty())
        importRequest["name"] = stem;

    const ModelImportResult imported = TripoModelImport::Run(connection, importRequest, assetRoot);
    if (cancel.load())
        return {.Error = "Stopped locally. Tripo Studio may continue generating online."};
    if (!imported.Error.empty())
    {
        // If the asset is not directly downloadable as .glb/.fbx, auto-export it as GLB once.
        if (pending.Stage != "Export" && imported.Error.find("tripo_export_model") != std::string::npos)
        {
            const auto exported = SubmitStage(connection, tools, "tripo_export_model", "export_model",
                                              "Export", pending.ModelId, "glb", std::move(pending), cancel);
            if (!exported.Error.empty() || !exported.Pending.TaskId.empty() || !exported.Pending.ExportId.empty())
                return exported;
        }
        return {.Error = imported.Error};
    }

    const std::filesystem::path absPath = assetRoot / PathFromUtf8(imported.Path);
    const std::filesystem::path relative = RelativePathUnderRoot(absPath, projectRoot);
    return {.RelativeFile = relative.empty() ? std::filesystem::path("Assets") / PathFromUtf8(imported.Path) : relative};
}
} // namespace

TripoCanvasModelProvider::TripoCanvasModelProvider(TripoConnection& connection, RegisterAssetFn registerAsset)
    : m_Connection(connection), m_RegisterAsset(std::move(registerAsset))
{
}

std::string TripoCanvasModelProvider::DisplayName() const
{
    return "Tripo Studio";
}

std::string TripoCanvasModelProvider::CheckAvailability() const
{
    if (!HttpClient::IsAvailable())
        return "3D model generation requires HTTP support.";
    const TripoConnection::Status status = m_Connection.CurrentStatus();
    if (status.Current == TripoConnection::State::SignedOut ||
        status.Current == TripoConnection::State::SigningIn)
        return kSignInMessage;
    return {};
}

Editor::ModelGenerationResult TripoCanvasModelProvider::StartGeneration(const Editor::ModelGenerationRequest& request,
                                                                        const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {.Error = "Stopped."};
    if (!HttpClient::IsAvailable())
        return {.Error = "3D model generation requires HTTP support."};

    std::string toolsError;
    const nlohmann::json tools = ListToolsRaw(m_Connection, toolsError);
    if (!toolsError.empty())
        return {.Error = toolsError};
    if (cancel.load())
        return {.Error = "Stopped."};

    const bool hasImage = !request.ReferenceImage.empty();
    nlohmann::json args = nlohmann::json::object();
    const nlohmann::json* tool = nullptr;

    const bool wantsRig = request.Rigging == "Auto-Rig" ||
                          (!request.Animation.empty() && request.Animation != "None");
    if (hasImage)
    {
        const ImageUploadResult uploaded = TripoImageUpload::Run(m_Connection, request.ReferenceImage, tools, cancel);
        if (!uploaded.Error.empty())
            return {.Error = uploaded.Error};

        tool = FindTool(tools, "tripo_image_to_model", "image_to_model");
        if (!tool)
            tool = FindTool(tools, "tripo_image_to_3d", "image_to_3d");
        if (!tool)
            return {.Error = "Tripo Studio did not advertise an image-to-3D tool."};

        // Prefer matching the tool's declared schema property, falling back to the upload key itself.
        bool assigned = false;
        const auto schema = tool->find("inputSchema");
        if (schema != tool->end() && schema->is_object())
        {
            const auto props = schema->find("properties");
            if (props != schema->end() && props->is_object())
            {
                assigned = true;
                if (props->contains(uploaded.ReferenceKey))
                    args[uploaded.ReferenceKey] = uploaded.ReferenceValue;
                else
                    AssignSchemaKey(args, *tool,
                                    {"image_key", "image_token", "file_token", "image_asset_id", "asset_id", "image_id", "upload_id", "file_id"},
                                    uploaded.ReferenceValue);
            }
        }
        if (!assigned)
        {
            args[uploaded.ReferenceKey] = uploaded.ReferenceValue;
        }
        if (!TrimWhitespaceView(request.Prompt).empty())
            AssignSchemaKey(args, *tool, {"prompt_text", "prompt", "text"}, request.Prompt);
    }
    else
    {
        if (TrimWhitespaceView(request.Prompt).empty())
            return {.Error = "Connect a prompt or a reference image to generate a 3D model."};
        tool = FindTool(tools, "tripo_text_to_model", "text_to_model");
        if (!tool)
            tool = FindTool(tools, "tripo_text_to_3d", "text_to_3d");
        if (!tool)
            return {.Error = "Tripo Studio did not advertise a text-to-3D tool."};
        AssignSchemaKey(args, *tool, {"prompt_text", "prompt", "text"}, request.Prompt);
    }

    AssignSchemaKey(args, *tool, {"idempotency_key"}, TripoOAuth::RandomToken(16));
    AssignSchemaKey(args, *tool, {"family"}, kDefaultModelFamily);
    AssignSchemaKey(args, *tool, {"model_version"}, kDefaultModelVersion);
    AssignSchemaBool(args, *tool, "texture", true);
    AssignSchemaBool(args, *tool, "pbr", true);
    if (wantsRig && request.Topology != "Low-Poly")
        AssignSchemaInt(args, *tool, "face_limit", kRigFriendlyFaceLimit);

    const McpAnswer answer =
        m_Connection.Call("tools/call", {{"name", tool->value("name", std::string())}, {"arguments", args}});
    if (cancel.load())
        return {.Error = "Stopped locally. Tripo Studio may continue generating online."};
    if (!answer.Ok())
        return {.Error = answer.Error};
    if (answer.Result.value("isError", false))
        return {.Error = "Tripo Studio refused the generation request: " + TripoModelImport::ToolPayload(answer.Result).dump()};

    const nlohmann::json payload = TripoModelImport::ToolPayload(answer.Result);
    const std::string taskId = FindId(payload, {"task_id", "id"});
    if (taskId.empty())
        return {.Error = "Tripo Studio returned no task ID."};

    const auto now = std::chrono::steady_clock::now();
    Editor::PendingModelGeneration pending;
    pending.TaskId = taskId;
    pending.Stage = "Generate";
    pending.OutputName = request.OutputName;
    pending.Topology = request.Topology.empty() ? "Standard" : request.Topology;
    pending.Rigging = request.Rigging.empty() ? "None" : request.Rigging;
    pending.Animation = request.Animation.empty() ? "None" : request.Animation;
    if (pending.Animation != "None")
        pending.Rigging = "Auto-Rig";
    pending.Format = request.Format.empty() ? "GLB" : request.Format;
    pending.Deadline = now + kMaxTaskDuration;
    pending.NextQuery = now + kInitialPollDelay;
    pending.StatusDetail = StageLabel("Generate") + "…";
    return {.Pending = std::move(pending)};
}

Editor::ModelGenerationResult TripoCanvasModelProvider::PollGeneration(Editor::PendingModelGeneration pending,
                                                                       const std::filesystem::path& projectRoot,
                                                                       const std::filesystem::path& assetRoot,
                                                                       const std::atomic<bool>& cancel)
{
    if (cancel.load())
        return {.Error = "Stopped locally. Tripo Studio may continue generating online."};
    const auto now = std::chrono::steady_clock::now();
    if (pending.Deadline != std::chrono::steady_clock::time_point{} && now >= pending.Deadline)
        return {.Error = "Timed out waiting for Tripo Studio task " + pending.TaskId + "."};

    std::string toolsError;
    const nlohmann::json tools = ListToolsRaw(m_Connection, toolsError);
    if (!toolsError.empty())
        return {.Error = toolsError};

    // If a previous export returned an exportId immediately with no task id, import now.
    if (pending.TaskId.empty() && !pending.ExportId.empty())
        return ImportFinishedModel(m_Connection, tools, std::move(pending), projectRoot, assetRoot, cancel);

    const nlohmann::json* taskTool = FindTool(tools, "tripo_get_model_task", "get_model_task");
    if (!taskTool)
        taskTool = FindTool(tools, "tripo_get_task", "get_task");
    if (!taskTool)
        return {.Error = "Tripo Studio did not advertise a task status tool."};

    nlohmann::json args = nlohmann::json::object();
    AssignSchemaKey(args, *taskTool, {"task_id", "id"}, pending.TaskId);
    const McpAnswer answer =
        m_Connection.Call("tools/call", {{"name", taskTool->value("name", std::string())}, {"arguments", args}});
    if (cancel.load())
        return {.Error = "Stopped locally. Tripo Studio may continue generating online."};
    if (!answer.Ok())
        return {.Error = answer.Error};
    if (answer.Result.value("isError", false))
        return {.Error = "Tripo Studio could not read task " + pending.TaskId + "."};

    const nlohmann::json payload = TripoModelImport::ToolPayload(answer.Result);
    const std::string state = ToLowerAscii(FindId(payload, {"status", "state"}));
    if (state == "submit" || state == "submitted" || state == "queued" || state == "running" ||
        state == "in_progress" || state == "pending" || state == "processing" || state == "admitting" ||
        state.empty())
    {
        const int progress = FindProgress(payload);
        pending.StatusDetail = StageLabel(pending.Stage) +
                               (progress >= 0 ? " (" + std::to_string(progress) + "%)…" : "…");
        pending.NextQuery = now + kPollInterval;
        return {.Pending = std::move(pending)};
    }
    if (state == "fail" || state == "failed" || state == "cancel" || state == "cancelled" || state == "canceled" ||
        state == "banned" || state == "expire" || state == "expired" || state == "error")
    {
        const std::string reason = FindId(payload, {"error_message", "message", "error"});
        return {.Error = "Tripo Studio task " + state + (reason.empty() ? "." : ": " + reason)};
    }

    // Completed task: pick up output model / animation task / export id and advance pipeline.
    if (pending.Stage == "Animate")
    {
        if (!pending.TaskId.empty() &&
            std::find(pending.AnimationTaskIds.begin(), pending.AnimationTaskIds.end(), pending.TaskId) ==
                pending.AnimationTaskIds.end())
            pending.AnimationTaskIds.push_back(pending.TaskId);
    }
    else if (pending.Stage == "Generate" || pending.Stage == "LowPoly" || pending.Stage == "Rig")
    {
        std::string modelId = FindFirstStringInArray(payload, "model_ids");
        if (modelId.empty())
            modelId = FindId(payload, {"output_model_id", "model_id", "asset_id"});
        if (!modelId.empty())
            pending.ModelId = modelId;
    }
    if (const std::string exportId = FindId(payload, {"export_id"}); !exportId.empty())
        pending.ExportId = exportId;

    if (pending.Stage == "Generate" && pending.Topology == "Low-Poly" && !pending.ModelId.empty())
    {
        const auto next = SubmitStage(m_Connection, tools, "tripo_smart_low_poly_model", "low_poly",
                                      "LowPoly", pending.ModelId, pending.Format, pending, cancel);
        if (!next.Error.empty() || !next.Pending.TaskId.empty())
            return next;
    }
    if ((pending.Stage == "Generate" || pending.Stage == "LowPoly") && pending.Rigging == "Auto-Rig" &&
        !pending.ModelId.empty())
    {
        const auto next = SubmitStage(m_Connection, tools, "tripo_rig_model", "rig_model",
                                      "Rig", pending.ModelId, pending.Format, pending, cancel);
        if (!next.Error.empty() || !next.Pending.TaskId.empty())
            return next;
    }
    if ((pending.Stage == "Generate" || pending.Stage == "LowPoly" || pending.Stage == "Rig") &&
        pending.Animation != "None" && !pending.Animation.empty() && !pending.ModelId.empty())
    {
        auto next = SubmitStage(m_Connection, tools, "tripo_retarget_model", "retarget",
                                "Animate", pending.ModelId, pending.Animation, pending, cancel);
        if (next.Error.empty() && next.Pending.TaskId.empty())
            next = SubmitStage(m_Connection, tools, "tripo_animate_model", "animate",
                               "Animate", pending.ModelId, pending.Animation, pending, cancel);
        if (!next.Error.empty() || !next.Pending.TaskId.empty())
            return next;
    }
    if (pending.Stage != "Export" && !pending.ModelId.empty())
    {
        const std::string exportFormat = pending.Format.empty() ? "glb" : ToLowerAscii(pending.Format);
        const auto next = SubmitStage(m_Connection, tools, "tripo_export_model", "export_model",
                                      "Export", pending.ModelId, exportFormat, pending, cancel);
        if (!next.Error.empty() || !next.Pending.TaskId.empty() || !next.Pending.ExportId.empty())
            return next;
    }

    return ImportFinishedModel(m_Connection, tools, std::move(pending), projectRoot, assetRoot, cancel);
}

void TripoCanvasModelProvider::RegisterImportedAsset(const std::filesystem::path& absolutePath)
{
    if (m_RegisterAsset)
        m_RegisterAsset(absolutePath);
}
} // namespace GameEngine::TripoStudio
