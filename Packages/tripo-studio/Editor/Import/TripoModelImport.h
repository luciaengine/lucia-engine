#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::TripoStudio
{
class TripoConnection;

/// The result of an import: the file's path relative to the asset root, or the error.
struct ModelImportResult
{
    std::string Path;
    std::string Format;
    std::string Error;
};

/// Brings a Tripo model into the project: reads the model asset (or a finished export) for its
/// signed download link, downloads the file and writes it to `<asset root>/Tripo/`. The link
/// never leaves the editor. Blocks on the network: run it on a blocking job.
class TripoModelImport
{
public:
    /// `request` holds `modelId` or `exportId`, and an optional `name` for the file.
    static ModelImportResult Run(TripoConnection& connection, const nlohmann::json& request,
                                 const std::filesystem::path& assetRoot);

    /// The first string under the key `key` anywhere in `value`, depth first; empty when none.
    static std::string FindString(const nlohmann::json& value, std::string_view key);

    /// The JSON an MCP tool result carries: its structured content, else its first text block
    /// parsed as JSON; null when it has neither.
    static nlohmann::json ToolPayload(const nlohmann::json& toolResult);

    /// The model format of `bytes` named by its file `extension` ("glb", "fbx", "obj"),
    /// checked against the file's own signature; empty when the bytes are not that format.
    static std::string CheckedFormat(std::string_view extension, std::string_view bytes);

    /// `name` when it is a valid file stem (letters, digits, spaces, '_' and '-', at most 80
    /// characters), else empty.
    static std::string ValidStem(std::string_view name);
};
} // namespace GameEngine::TripoStudio
