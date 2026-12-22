#pragma once

#include <filesystem>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::TripoStudio
{
class TripoConnection;

/// The Tripo Studio debug-server methods (TripoStudioPlugin starts them on the connection's job
/// channel; mcp/src/tools/tripo.ts exposes them). Each blocks on the network and returns its
/// result, or a refusal built by RefuseRequest whose reason names the fix.
class TripoToolRequests
{
public:
    /// tripo_list_tools: Tripo's tools with their input schemas and whether Tripo marks them
    /// read-only, and the server's instructions.
    static nlohmann::json ListTools(TripoConnection& connection);
    /// tripo_query_tool: runs `name` with `arguments` when Tripo marks the tool read-only.
    static nlohmann::json QueryTool(TripoConnection& connection, const nlohmann::json& params);
    /// tripo_run_tool: runs `name` with `arguments`; the tool can spend the account's credits.
    static nlohmann::json RunTool(TripoConnection& connection, const nlohmann::json& params);
    /// tripo_import_model: TripoModelImport into `assetRoot`.
    static nlohmann::json ImportModel(TripoConnection& connection, const nlohmann::json& params,
                                      const std::filesystem::path& assetRoot);
    /// tripo_upload_image: TripoImageUpload from a project-relative path under `assetRoot`.
    static nlohmann::json UploadImage(TripoConnection& connection, const nlohmann::json& params,
                                      const std::filesystem::path& assetRoot);
};
} // namespace GameEngine::TripoStudio
